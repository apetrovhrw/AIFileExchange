"""Verify restart classification without changing a Windows fixture."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import tempfile


def check(executable):
    with tempfile.TemporaryDirectory(prefix='FileExchangeRecovery-') as temporary:
        root = Path(temporary)
        exchange = root / 'Exchange'
        log = root / 'Logs' / 'transactions.jsonl'
        exchange.mkdir()
        log.parent.mkdir()
        (root / 'read.grants.json').write_text('["*"]', encoding='utf-8')
        records = []

        def run(expected='OK'):
            before = {p.relative_to(root): p.read_bytes()
                      for p in root.rglob('*') if p.is_file()}
            output = subprocess.check_output(
                [str(executable), '--inspect-recovery', str(root)], timeout=15
            )
            actual = json.loads(output)
            assert actual['status'] == expected, actual
            after = {p.relative_to(root): p.read_bytes()
                     for p in root.rglob('*') if p.is_file()}
            assert before == after
            return actual

        def record(number, phase, old=b'old', new=b'new'):
            tx = f'{number:032x}'
            return dict(utc='2026-12-05T14:00:00Z', operation='replace_file',
                        filename=f'{number}.bin', transaction_id=tx, phase=phase,
                        status='PENDING', size=len(new), sha256=sha256(new).hexdigest(),
                        old_size=len(old), old_sha256=sha256(old).hexdigest(),
                        staging_name=f'.fileexchange-{tx}.tmp')

        assert run()['pending'] == []
        observations = [(None, 'MISSING'), (b'old', 'MATCHES_OLD'),
                        (b'new', 'MATCHES_NEW'), (b'other', 'DIFFERENT'),
                        (b'same', 'MATCHES_BOTH'), (None, 'UNREADABLE')]
        for i, (payload, _) in enumerate(observations, 1):
            if payload is not None:
                (exchange / f'{i}.bin').write_bytes(payload)
            records.append(record(i, 'intent', b'same', b'same') if i == 5
                           else record(i, 'intent'))
        (exchange / '6.bin').mkdir()
        records.extend((record(7, 'prepare'), record(7, 'staged'),
                        record(8, 'intent'), record(8, 'outcome'),
                        dict(record(9, 'outcome'), cleanup_failed=True)))
        stage = exchange / f'.fileexchange-{7:032x}.tmp'
        stage.write_bytes(b'partial')
        journal = ''.join(json.dumps(row) + '\n' for row in records).encode('utf-8')
        log.write_bytes(journal)
        result = run()
        assert result == run()
        rows = result['pending']
        assert [row['observation'] for row in rows[:6]] == [state for _, state in observations]
        assert all(row['status'] == 'COMMIT_UNKNOWN' and row['committed'] is None for row in rows[:6])
        assert rows[6]['status'] == 'INTERRUPTED_BEFORE_COMMIT'
        assert rows[6]['committed'] is False
        assert rows[7]['status'] == 'CLEANUP_REVIEW' and len(rows) == 8
        log.write_bytes(journal + b'{"phase":')
        run('TORN_LOG')
        log.write_bytes(journal + (json.dumps(record(8, 'intent')) + '\n').encode())
        run('INVALID_LOG')
    print('Native recovery inspection checks passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    check(parser.parse_args().executable.resolve(strict=True))


if __name__ == '__main__':
    main()
