#!/usr/bin/env python3
"""Download pinned upstream headers and browser assets into this checkout."""
import io
import pathlib
import shutil
import tarfile
import tempfile
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parents[1]
DEPS = ROOT / '.deps'
DEPS.mkdir(exist_ok=True)
archives = {
    'crow': 'https://codeload.github.com/CrowCpp/Crow/tar.gz/refs/tags/v1.2.1',
    'asio': 'https://codeload.github.com/chriskohlhoff/asio/tar.gz/refs/tags/asio-1-30-2',
    'json': 'https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.11.3',
    'webview': 'https://codeload.github.com/webview/webview/tar.gz/refs/tags/0.12.0',
}
for name, url in archives.items():
    target = DEPS / name
    if target.exists():
        continue
    print(f'Downloading {name}…', flush=True)
    data = urllib.request.urlopen(url, timeout=90).read()
    # Extract regular files only, and publish the directory after a complete download.
    # This also works with the Python shipped by Ubuntu 22.04 and macOS CLT.
    with tempfile.TemporaryDirectory(prefix=f'{name}-', dir=DEPS) as staging:
        extracted = pathlib.Path(staging) / name
        extracted.mkdir()
        with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as archive:
            for member in archive.getmembers():
                parts = pathlib.PurePosixPath(member.name).parts[1:]
                if not parts or not (member.isfile() or member.isdir()):
                    continue
                if '..' in parts:
                    raise RuntimeError('Unsafe archive path')
                destination = extracted.joinpath(*parts)
                if member.isdir():
                    destination.mkdir(parents=True, exist_ok=True)
                else:
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    with archive.extractfile(member) as source, destination.open('wb') as output:
                        shutil.copyfileobj(source, output)
        extracted.rename(target)

assets = {
    'xterm.js': 'https://cdn.jsdelivr.net/npm/@xterm/xterm@5.5.0/lib/xterm.js',
    'xterm.css': 'https://cdn.jsdelivr.net/npm/@xterm/xterm@5.5.0/css/xterm.css',
    'addon-fit.js': 'https://cdn.jsdelivr.net/npm/@xterm/addon-fit@0.10.0/lib/addon-fit.js',
    'LICENSE-xterm': 'https://cdn.jsdelivr.net/npm/@xterm/xterm@5.5.0/LICENSE',
    'LICENSE-addon-fit': 'https://cdn.jsdelivr.net/npm/@xterm/addon-fit@0.10.0/LICENSE',
    'roboto-cyrillic.woff2': 'https://cdn.jsdelivr.net/npm/@fontsource/roboto@5.2.6/files/roboto-cyrillic-400-normal.woff2',
    'roboto-latin.woff2': 'https://cdn.jsdelivr.net/npm/@fontsource/roboto@5.2.6/files/roboto-latin-400-normal.woff2',
    'LICENSE-Roboto': 'https://cdn.jsdelivr.net/npm/@fontsource/roboto@5.2.6/LICENSE',
}
vendor = ROOT / 'ui' / 'vendor'
vendor.mkdir(exist_ok=True)
for name, url in assets.items():
    path = vendor / name
    if not path.exists():
        print(f'Downloading {name}…', flush=True)
        path.write_bytes(urllib.request.urlopen(url, timeout=90).read())
print('Dependencies ready.')
