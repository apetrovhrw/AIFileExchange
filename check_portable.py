"""Verify the portable package and run Windows checks without Qt on PATH."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys


def verify_manifest(folder):
    manifest = folder / 'SHA256SUMS.txt'
    expected = set()
    for row in manifest.read_text(encoding='utf-8-sig').splitlines():
        digest, separator, relative = row.partition('  ')
        path = folder / relative
        if (not separator or Path(relative).is_absolute() or '..' in Path(relative).parts
                or relative in expected or path.resolve() != path or not path.is_file()
                or hashlib.sha256(path.read_bytes()).hexdigest() != digest):
            raise SystemExit(f'Manifest check failed for {relative!r}.')
        expected.add(relative)
    actual = {p.relative_to(folder).as_posix() for p in folder.rglob('*')
              if p.is_file() and p != manifest}
    if actual != expected:
        raise SystemExit('Portable files differ from the manifest.')
    print(f'Verified {len(expected)} portable files.', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('portable_directory', type=Path)
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('The portable package requires Windows.')
    folder = args.portable_directory.resolve(strict=True)
    verify_manifest(folder)
    environment = os.environ.copy()
    system_root = os.environ.get('SystemRoot') or os.environ.get('WINDIR')
    if not system_root:
        parser.error('Windows system directory was not found in the environment.')
    windows = Path(system_root)
    environment['PATH'] = os.pathsep.join((str(windows / 'System32'), str(windows)))
    for variable in ('QT_PLUGIN_PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH', 'QML_IMPORT_PATH',
                     'QML2_IMPORT_PATH', 'CONTROL_PLANE_API_KEY', 'FILEEXCHANGE_LOCAL_UNLOCK'):
        environment.pop(variable, None)
    suite = Path(__file__).with_name('check_suite.py').resolve()
    return subprocess.run([sys.executable, '-E', str(suite), str(folder)],
                          cwd=folder, env=environment).returncode


if __name__ == '__main__':
    raise SystemExit(main())
