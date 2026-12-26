"""Verify the native helper against the existing verifier format."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile


def check(helper):
    password = 'Fixture9; Δ'.encode()
    salt = bytes(range(16))
    verifier = hashlib.pbkdf2_hmac('sha256', password, salt, 600_000, dklen=32)
    with tempfile.TemporaryDirectory(prefix='FileExchangeSession-') as temporary:
        fixture = Path(temporary)
        config = fixture / 'local_unlock.json'

        def verify(value, code):
            process = subprocess.run([str(helper), '--verify-only', str(fixture)],
                                     input=value, capture_output=True, timeout=20)
            assert process.returncode == code, (process.returncode, code, process.stderr)
            assert password not in process.stdout and password not in process.stderr

        verify(password, 4)
        config.write_text('{}', encoding='utf-8')
        verify(password, 5)
        config.write_text(json.dumps({
            'format': 1, 'salt': base64.b64encode(salt).decode(),
            'verifier': base64.b64encode(verifier).decode(),
        }), encoding='utf-8')
        verify(password, 0)
        verify(b'incorrect', 3)
        verify(b'', 3)
        config.unlink()

        def setup(value, code):
            process = subprocess.run([str(helper), '--setup', str(fixture)],
                                     input=value, capture_output=True, timeout=20)
            assert process.returncode == code, (process.returncode, code, process.stderr)
            assert password not in process.stdout and password not in process.stderr

        setup(b'', 3)
        assert not config.exists()
        setup(password, 0)
        original = config.read_bytes()
        settings = json.loads(original)
        salt = base64.b64decode(settings['salt'], validate=True)
        derived = hashlib.pbkdf2_hmac('sha256', password, salt, 600_000, dklen=32)
        assert settings['format'] == 1 and len(salt) == 16
        assert base64.b64decode(settings['verifier'], validate=True) == derived
        setup(b'replace attempt', 9)
        assert config.read_bytes() == original
        verify(password, 0)
        verify(b'incorrect', 3)
    print('Native session setup and verifier checks passed (10 cases).')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('helper', type=Path)
    check(parser.parse_args().helper.resolve(strict=True))


if __name__ == '__main__':
    main()
