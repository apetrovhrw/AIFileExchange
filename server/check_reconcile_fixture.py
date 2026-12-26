"""Check append-only recovery reconciliation in an isolated fixture."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import tempfile


def check(executable):
    with tempfile.TemporaryDirectory(prefix='FileExchangeReconcile-') as temporary:
        root = Path(temporary)
        exchange = root / 'Exchange'
        journal = root / 'Logs' / 'transactions.jsonl'
        exchange.mkdir()
        journal.parent.mkdir()
        marker = root / 'read.grants.json'
        marker.write_text('["*"]', encoding='utf-8')
        target = exchange / '2.bin'
        target.write_bytes(b'new')
        stage = exchange / ('.fileexchange-' + f'{3:032x}' + '.tmp')
        stage.write_bytes(b'partial')

        def record(i, phase):
            tx = f'{i:032x}'
            return dict(utc='2026-12-05T14:00:00Z', operation='create_file',
                        filename=f'{i}.bin', transaction_id=tx, phase=phase,
                        status='PENDING', size=3, sha256=sha256(b'new').hexdigest(),
                        staging_name=f'.fileexchange-{tx}.tmp')

        rows = [record(1, 'prepare'), record(1, 'staged'),
                record(2, 'prepare'), record(2, 'staged'), record(2, 'intent'),
                record(3, 'prepare'), record(3, 'staged'),
                record(4, 'intent')]
        original = ''.join(json.dumps(row) + '\n' for row in rows).encode()
        command = [str(executable), '--reconcile-fixture', str(root)]

        def run():
            return json.loads(subprocess.check_output(command, timeout=15))

        journal.write_bytes(original + b'{')
        assert run()['status'] == 'TORN_LOG'
        assert journal.read_bytes() == original + b'{'
        journal.write_bytes(original)
        result = run()
        assert result['status'] == 'OK', result
        records = result['recorded']
        assert len(records) == 2
        assert records[0]['status'] == 'INTERRUPTED_BEFORE_COMMIT'
        assert records[0]['committed'] is False
        assert records[1]['status'] == 'COMMIT_UNKNOWN'
        assert records[1]['committed'] is None
        assert records[1]['observation'] == 'MATCHES_NEW'
        assert all(row['phase'] == 'recovery' and row['cleanup'] == 'ABSENT' for row in records)
        assert [row['cleanup'] for row in result['pending']] == ['MANUAL_REVIEW', 'UNTRACKED']
        updated = journal.read_bytes()
        assert updated.startswith(original)
        assert [json.loads(line) for line in updated[len(original):].splitlines()] == records
        repeated = run()
        assert repeated['recorded'] == [] and repeated['pending'] == result['pending']
        assert journal.read_bytes() == updated
        assert target.read_bytes() == b'new' and stage.read_bytes() == b'partial'
        assert marker.exists() and sorted(p.name for p in exchange.iterdir()) == sorted([target.name, stage.name])
    print('Native append-only recovery reconciliation checks passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    check(parser.parse_args().executable.resolve(strict=True))


if __name__ == '__main__':
    main()
