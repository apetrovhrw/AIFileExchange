"""Check that recovery deletes only identity-matched stage files."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import tempfile


def check(executable):
    with tempfile.TemporaryDirectory(prefix='FileExchangeCleanup-') as temporary:
        root = Path(temporary)
        exchange = root / 'Exchange'
        log = root / 'Logs' / 'transactions.jsonl'
        exchange.mkdir()
        log.parent.mkdir()
        marker = root / 'read.grants.json'
        marker.write_text('["*"]', encoding='utf-8')
        target = exchange / 'fixture.bin'
        target.write_bytes(b'new')
        rows = []
        stages = []

        def run(mode, *args):
            return json.loads(subprocess.check_output(
                [str(executable), mode, str(root), *args], timeout=15
            ))

        for i in range(1, 5):
            tx = f'{i:032x}'
            stage = exchange / f'.fileexchange-{tx}.tmp'
            stage.write_bytes(b'partial')
            stages.append(stage)
            identity = run('--staging-identity', stage.name)['native_staging_identity']
            assert len(identity) == 40
            record = dict(utc='2026-12-05T14:00:00Z', operation='create_file',
                          filename='fixture.bin', transaction_id=tx, phase='prepare',
                          status='PENDING', staging_name=stage.name, size=3,
                          sha256=sha256(b'new').hexdigest())
            rows.append(record)
            staged = dict(record, phase='staged')
            if i != 3:
                mismatch = ('1' if identity[-1] == '0' else '0') if i == 2 else identity[-1]
                staged['native_staging_identity'] = identity[:-1] + mismatch
            rows.append(staged)
            if i == 1:
                rows.append(dict(record, phase='intent'))

        linked = exchange / 'linked.bin'
        os.link(stages[-1], linked)
        original = ''.join(json.dumps(row) + '\n' for row in rows).encode()
        log.write_bytes(original + b'{')
        assert run('--reconcile-fixture')['status'] == 'TORN_LOG'
        assert all(stage.exists() for stage in stages)
        assert log.read_bytes() == original + b'{'
        log.write_bytes(original)

        result = run('--reconcile-fixture')
        assert result['status'] == 'OK', result
        recovered, = result['recorded']
        assert recovered['cleanup'] == 'REMOVED'
        assert recovered['status'] == 'COMMIT_UNKNOWN' and recovered['committed'] is None
        assert recovered['observation'] == 'MATCHES_NEW'
        assert not stages[0].exists()
        assert all(stage.read_bytes() == b'partial' for stage in stages[1:])
        assert linked.read_bytes() == b'partial' and target.read_bytes() == b'new' and marker.exists()
        assert len(result['pending']) == 3
        assert all(record['cleanup'] == 'MANUAL_REVIEW' for record in result['pending'])
        after = log.read_bytes()
        assert after.startswith(original)
        repeated = run('--reconcile-fixture')
        assert repeated['recorded'] == [] and repeated['pending'] == result['pending']
        assert log.read_bytes() == after
    print('Native staging identity cleanup checks passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    check(parser.parse_args().executable.resolve(strict=True))


if __name__ == '__main__':
    main()
