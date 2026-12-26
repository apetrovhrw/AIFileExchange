"""Verify recovery before the native server accepts its first tool call."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

from check_stdio import message


def check(executable):
    with tempfile.TemporaryDirectory(prefix='FileExchangeStartup-') as temporary:
        root = Path(temporary)
        exchange = root / 'Exchange'
        logs = root / 'Logs'
        exchange.mkdir()
        logs.mkdir()
        journal = logs / 'transactions.jsonl'
        marker = root / 'read.grants.json'
        write_marker = root / 'write.grants.json'
        env = os.environ.copy()
        env['FILEEXCHANGE_LOCAL_UNLOCK'] = '1'
        env.pop('CONTROL_PLANE_API_KEY', None)
        command = [str(executable), '--tunnel-diagnostic', '--read-fixture',
                   str(root), '--recover-on-startup']
        requests = (message('tools/call', 1, name='server_info')
                    + message('tools/call', 2, name='list_files'))

        def run(fault=None, pending=0):
            marker.write_text('["*"]', encoding='utf-8')
            write_marker.write_text('["*"]', encoding='utf-8')
            completed = subprocess.run(command, input=requests, capture_output=True,
                                       env=env, check=True, timeout=15)
            info, listing = [json.loads(line)['result']['structuredContent']
                             for line in completed.stdout.splitlines()]
            assert info['startup_recovery'] is True
            assert info['recovery_fault'] == fault, info
            assert info['pending_recovery_count'] == pending, info
            assert info['file_access'] is info['write_access'] is False
            assert listing['status'] == ('RECOVERY_REQUIRED' if fault else 'ACCESS_DENIED'), listing
            assert not marker.exists() and not write_marker.exists()

        run()
        transaction = '1' * 32
        stage_name = f'.fileexchange-{transaction}.tmp'
        prepare = dict(utc='2026-12-05T14:00:00Z', operation='create_file',
                       filename='fixture.bin', status='PENDING', transaction_id=transaction,
                       phase='prepare', size=3, sha256=hashlib.sha256(b'new').hexdigest(),
                       staging_name=stage_name)
        intent = dict(prepare, phase='intent')
        staged = dict(prepare, phase='staged')
        original = ''.join(json.dumps(record) + '\n' for record in (prepare, staged, intent)).encode()
        journal.write_bytes(original)
        run()
        run()
        rows = [json.loads(line) for line in journal.read_bytes().splitlines()]
        recovery = [row for row in rows if row.get('phase') == 'recovery']
        assert len(recovery) == 1
        assert recovery[0]['status'] == 'COMMIT_UNKNOWN'
        assert recovery[0]['observation'] == 'MISSING'
        assert not (exchange / 'fixture.bin').exists()

        journal.write_bytes(original + b'{')
        run('TORN_LOG')
        assert journal.read_bytes() == original + b'{'

        stage = exchange / stage_name
        journal.write_bytes(original)
        stage.write_bytes(b'partial')
        run('MANUAL_REVIEW_REQUIRED', 1)
        assert journal.read_bytes() == original and stage.read_bytes() == b'partial'

        journal.unlink()
        run('MANUAL_REVIEW_REQUIRED')
        assert not journal.exists() and stage.read_bytes() == b'partial'
    print('Native startup recovery checks passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    check(parser.parse_args().executable.resolve(strict=True))


if __name__ == '__main__':
    main()
