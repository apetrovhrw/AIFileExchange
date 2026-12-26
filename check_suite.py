"""Run the established offline Windows checks for all three build targets."""
import argparse
import os
from pathlib import Path
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bin_directory', type=Path)
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('The executable suite requires Windows.')
    folder = args.bin_directory.resolve()
    control, helper, server = (folder / name for name in (
        'FileExchangeControl.exe', 'FileExchangeSession.exe', 'FileExchangeServer.exe',
    ))
    missing = [str(path) for path in (control, helper, server) if not path.is_file()]
    if missing:
        parser.error('Missing build output: ' + ', '.join(missing))

    root = Path(__file__).resolve().parent
    checks = [(root / 'control' / 'check_session.py', helper)]
    checks.extend((script, server) for script in sorted((root / 'server').glob('check_*.py')))
    for script, executable in checks:
        print(f'Running {script.name}', flush=True)
        completed = subprocess.run([sys.executable, '-E', str(script), str(executable)])
        if completed.returncode:
            return completed.returncode
    print(f'All {len(checks)} offline scripts passed.')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
