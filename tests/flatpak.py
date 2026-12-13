"""Check packaging metadata and script orchestration without installing software.

Run with python3 tests/flatpak.py. The compiler/runtime build still needs Linux.
"""
import json
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parents[1]
APP_ID = 'com.openus.Openus'

MOCK = '''#!/usr/bin/env python3
import json, os, pathlib, sys
name = pathlib.Path(sys.argv[0]).name
args = sys.argv[1:]
if name == 'uname':
    print(os.environ.get('TEST_PLATFORM', 'Linux'))
elif name == 'id':
    print(os.environ.get('TEST_UID', '1000'))
else:
    with open(os.environ['TEST_LOG'], 'a') as output:
        output.write(json.dumps([name, *args]) + '\\n')
    if name == 'flatpak-builder' and os.environ.get('TEST_BUILD_FAIL'):
        sys.exit(17)
    if name == 'flatpak' and args[0] == 'build' and os.environ.get('TEST_RUNTIME_FAIL'):
        sys.exit(19)
    if name == 'flatpak' and args == ['--default-arch']:
        print(os.environ.get('TEST_ARCH', 'x86_64'))
    if name == 'flatpak' and args[0] == 'build-bundle':
        pathlib.Path(args[-3]).write_bytes(b'test bundle')
        if os.environ.get('TEST_EXPORT_FAIL'):
            sys.exit(20)
'''


class FlatpakScript(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='openus-flatpak-')
        self.addCleanup(self.temporary.cleanup)
        self.directory = pathlib.Path(self.temporary.name).resolve()
        # Spaces catch accidental shell splitting in paths passed to Flatpak.
        self.project = self.directory / 'checkout with spaces'
        (self.project / 'scripts').mkdir(parents=True)
        shutil.copyfile(ROOT / 'scripts/build-flatpak.sh', self.project / 'scripts/build-flatpak.sh')
        for asset in ['assets/app-icon.png', 'ui/vendor/xterm.js', 'ui/vendor/xterm.css',
                      'ui/vendor/addon-fit.js', 'ui/vendor/roboto-cyrillic.woff2',
                      'ui/vendor/roboto-latin.woff2']:
            path = self.project / asset
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        self.bin = self.directory / 'bin'
        self.bin.mkdir()
        for name in ['uname', 'id', 'flatpak', 'flatpak-builder']:
            program = self.bin / name
            program.write_text(MOCK)
            program.chmod(0o755)
        self.log = self.directory / 'commands.jsonl'

    def run_script(self, *arguments, **environment):
        env = dict(os.environ, PATH=str(self.bin) + os.pathsep + os.environ['PATH'],
                   TEST_LOG=str(self.log), **environment)
        return subprocess.run(['sh', str(self.project / 'scripts/build-flatpak.sh'), *arguments],
                              cwd=self.directory, env=env, text=True, capture_output=True)

    def commands(self):
        return [json.loads(line) for line in self.log.read_text().splitlines()] if self.log.exists() else []

    def test_default_build_installs_and_exports(self):
        result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stderr)
        commands = self.commands()
        builder = next(command for command in commands if command[0] == 'flatpak-builder')
        self.assertNotIn('--install', builder)
        self.assertIn('--user', builder)
        self.assertEqual(builder[-2], str(self.project / 'build/flatpak/x86_64/app'))
        self.assertEqual(builder[-1], str(self.project / f'packaging/flatpak/{APP_ID}.json'))
        self.assertTrue((self.project / 'build/flatpak/x86_64/Openus-x86_64.flatpak').is_file())
        check = next(command for command in commands if command[1:3] == ['build', '--runtime'])
        install = next(command for command in commands if command[1:2] == ['install'])
        self.assertIn('--user', install)
        self.assertIn('--reinstall', install)
        self.assertLess(commands.index(check), commands.index(install))
        self.assertFalse((self.project / 'build/flatpak/x86_64/.build-lock').exists())
        self.assertFalse(any(command[1:2] == ['run'] for command in commands))

    def test_arm_build_only_never_installs(self):
        result = self.run_script('--build-only', TEST_ARCH='aarch64')
        self.assertEqual(result.returncode, 0, result.stderr)
        builder = next(command for command in self.commands() if command[0] == 'flatpak-builder')
        self.assertNotIn('--install', builder)
        self.assertFalse(any(command[1:2] == ['install'] for command in self.commands()))
        self.assertIn('--arch=aarch64', builder)
        self.assertTrue((self.project / 'build/flatpak/aarch64/Openus-aarch64.flatpak').is_file())

    def test_run_after_install(self):
        result = self.run_script('--run')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.commands()[-1], ['flatpak', 'run', '--user', APP_ID])

    def test_reject_invalid_requests_without_mutations(self):
        cases = [(['--build-only', '--run'], {}), (['--unknown'], {}),
                 ([], {'TEST_PLATFORM': 'Darwin'}), ([], {'TEST_UID': '0'})]
        for arguments, env in cases:
            with self.subTest(arguments=arguments, env=env):
                result = self.run_script(*arguments, **env)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(self.commands(), [])

    def test_failed_build_does_not_export_or_launch(self):
        result = self.run_script('--run', TEST_BUILD_FAIL='1')
        self.assertEqual(result.returncode, 17)
        self.assertFalse(any(command[1:2] in [['build-bundle'], ['run']] for command in self.commands()))
        self.assertFalse((self.project / 'build/flatpak/x86_64/.build-lock').exists())

    def test_concurrent_build_is_rejected(self):
        lock = self.project / 'build/flatpak/x86_64/.build-lock'
        lock.mkdir(parents=True)
        result = self.run_script()
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn('flatpak-builder', [command[0] for command in self.commands()])
        self.assertTrue(lock.is_dir())

    def test_failed_runtime_or_export_keeps_previous_bundle(self):
        output = self.project / 'build/flatpak/x86_64'
        output.mkdir(parents=True)
        bundle = output / 'Openus-x86_64.flatpak'
        bundle.write_bytes(b'previous valid bundle')
        for flag, code in [('TEST_RUNTIME_FAIL', 19), ('TEST_EXPORT_FAIL', 20)]:
            with self.subTest(flag=flag):
                self.log.unlink(missing_ok=True)
                result = self.run_script(**{flag: '1'})
                self.assertEqual(result.returncode, code)
                self.assertEqual(bundle.read_bytes(), b'previous valid bundle')
                self.assertFalse(any(command[1:2] == ['install'] for command in self.commands()))
                self.assertFalse((output / '.Openus-x86_64.pending.flatpak').exists())
                self.assertFalse((output / '.build-lock').exists())


class PackagingMetadata(unittest.TestCase):
    def test_desktop_and_appstream_agree_with_manifest(self):
        packaging = ROOT / 'packaging/flatpak'
        manifest = json.loads((packaging / f'{APP_ID}.json').read_text())
        self.assertEqual(manifest['app-id'], APP_ID)
        self.assertEqual(manifest['command'], 'openus')
        desktop = (packaging / f'{APP_ID}.desktop').read_text()
        self.assertIn(f'Icon={APP_ID}\n', desktop)
        self.assertIn('Exec=openus\n', desktop)
        metadata = ET.parse(packaging / f'{APP_ID}.metainfo.xml').getroot()
        self.assertEqual(metadata.findtext('id'), APP_ID)
        self.assertEqual(metadata.findtext('launchable'), f'{APP_ID}.desktop')

    def test_sources_exist_and_exclude_local_state(self):
        path = ROOT / f'packaging/flatpak/{APP_ID}.json'
        manifest = json.loads(path.read_text())
        allowed = {'CMakeLists.txt', 'LICENSE', 'backend', 'desktop', 'ui', 'assets', 'scripts', 'packaging'}
        for module in manifest['modules']:
            for source in module['sources']:
                if 'path' in source:
                    resolved = (path.parent / source['path']).resolve()
                    self.assertTrue(resolved.exists(), source)
                    self.assertEqual(resolved.parent, ROOT)
                    self.assertIn(resolved.name, allowed)
                if source['type'] == 'archive':
                    self.assertRegex(source['sha256'], r'^[0-9a-f]{64}$')
        self.assertIn('--talk-name=org.freedesktop.secrets', manifest['finish-args'])
        self.assertIn('--share=network', manifest['finish-args'])


if __name__ == '__main__':
    unittest.main()
