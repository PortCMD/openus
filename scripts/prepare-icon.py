#!/usr/bin/env python3
"""Package the optional application icon without third-party Python modules."""
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile


def prepare(platform, source, destination):
    if not source.is_file():
        destination.unlink(missing_ok=True)
        return
    with source.open('rb') as image:
        header = image.read(24)
    if (len(header) != 24 or header[:8] != b'\x89PNG\r\n\x1a\n' or
            header[12:16] != b'IHDR' or struct.unpack('>II', header[16:24]) != (1024, 1024)):
        raise ValueError(f'{source}: expected a 1024 × 1024 PNG')
    destination.parent.mkdir(parents=True, exist_ok=True)
    if platform == 'linux':
        shutil.copyfile(source, destination)
        return
    if platform != 'macos':
        raise ValueError(f'Unsupported platform: {platform}')
    with tempfile.TemporaryDirectory(prefix='openus-icon-') as temporary:
        iconset = pathlib.Path(temporary) / 'Openus.iconset'
        iconset.mkdir()
        for size in (16, 32, 128, 256, 512):
            for scale in (1, 2):
                suffix = '@2x' if scale == 2 else ''
                output = iconset / f'icon_{size}x{size}{suffix}.png'
                subprocess.run(['sips', '-z', str(size * scale), str(size * scale),
                                str(source), '--out', str(output)],
                               check=True, stdout=subprocess.DEVNULL)
        subprocess.run(['iconutil', '-c', 'icns', str(iconset), '-o', str(destination)], check=True)


if __name__ == '__main__':
    try:
        prepare(sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]))
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f'App icon: {error}')
