"""Exercise conditional MCP replacement in an isolated Windows fixture."""
import argparse
import base64
from hashlib import sha256
import json
import os
from pathlib import Path
from queue import Queue
import shutil
import subprocess
import tempfile
from threading import Thread

from check_stdio import message


def check(executable):
    with tempfile.TemporaryDirectory(prefix='FileExchangeReplace-') as temporary:
        root = Path(temporary)
        exchange = root / 'Exchange'
        logs = root / 'Logs'
        exchange.mkdir()
        logs.mkdir()
        env = os.environ.copy()
        env['FILEEXCHANGE_LOCAL_UNLOCK'] = '1'
        env.pop('CONTROL_PLANE_API_KEY', None)
        command = [str(executable), '--tunnel-diagnostic', '--read-fixture', str(root),
                   '--recover-on-startup', '--enable-writes']
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env) as process:
            replies = Queue()

            def collect():
                for line in process.stdout:
                    replies.put(line)

            Thread(target=collect, daemon=True).start()
            request_id = 0

            def request(method, **params):
                nonlocal request_id
                request_id += 1
                process.stdin.write(message(method, request_id, **params))
                process.stdin.flush()
                response = json.loads(replies.get(timeout=20))
                assert response['id'] == request_id, response
                return response

            def tool(name, **arguments):
                return request('tools/call', name=name, arguments=arguments)['result']['structuredContent']

            def replace(name, old, data, *, expected=None):
                return tool('replace_file', filename=name,
                            data_base64=base64.b64encode(data).decode(),
                            sha256=sha256(data).hexdigest(),
                            expected_existing_sha256=sha256(old).hexdigest() if expected is None else expected)

            def expect(result, status, committed=False):
                assert (result['status'], result.get('committed', False)) == (status, committed), result

            try:
                names = [tool['name'] for tool in request('tools/list')['result']['tools']]
                assert 'create_file' in names and 'replace_file' in names
                target = exchange / 'fixture.bin'
                target.write_bytes(b'old')
                expect(replace('fixture.bin', b'old', b'new'), 'ACCESS_DENIED')
                (root / 'read.grants.json').write_text('["*"]', encoding='utf-8')
                expect(replace('fixture.bin', b'old', b'new'), 'WRITE_ACCESS_DENIED')
                (root / 'write.grants.json').write_text('["*"]', encoding='utf-8')
                expect(replace('missing.bin', b'old', b'new'), 'NOT_FOUND')
                expect(replace('fixture.bin', b'old', b'new', expected=''), 'INVALID_CHECKSUM')
                stale = replace('fixture.bin', b'other', b'new')
                expect(stale, 'FILE_CHANGED')
                assert stale['old_sha256'] == sha256(b'old').hexdigest()
                assert target.read_bytes() == b'old'

                binary = bytes(range(256))
                result = replace('fixture.bin', b'old', binary, expected=sha256(b'old').hexdigest().upper())
                expect(result, 'OK', True)
                assert result['old_size'] == 3
                assert result['expected_existing_sha256'] == sha256(b'old').hexdigest()
                assert base64.b64decode(tool('read_file', filename='fixture.bin')['data_base64']) == binary
                expect(replace('fixture.bin', binary, binary), 'OK', True)
                expect(replace('fixture.bin', binary, b''), 'OK', True)
                maximum = os.urandom(1024 * 1024)
                expect(replace('fixture.bin', b'', maximum), 'OK', True)
                assert target.read_bytes() == maximum
                assert not list(exchange.glob('.fileexchange-*.tmp'))

                (root / 'write.grants.json').unlink()
                expect(replace('fixture.bin', maximum, b'revoked'), 'WRITE_ACCESS_DENIED')
                # A sibling folder exercises the same path as a real project folder.
                project = Path(temporary + '-project')
                project.mkdir()
                try:
                    nested = project / 'nested' / 'deeper'
                    nested.mkdir(parents=True)
                    dummy = nested / 'dummy.cpp'
                    entry = '@' + dummy.as_posix()
                    alias = 'shared/' + sha256(entry.encode()).hexdigest()
                    policy_entry = '@' + (root / 'write.grants.json').as_posix()
                    policy_alias = 'shared/' + sha256(policy_entry.encode()).hexdigest()
                    write_grants = root / 'write.grants.json'
                    read_grants = root / 'read.grants.json'
                    read_grants.write_text(json.dumps([entry, '*']), encoding='utf-8')
                    write_grants.write_text(json.dumps([entry, policy_entry]), encoding='utf-8')
                    initial = b'// initial dummy'
                    create_args = dict(data_base64=base64.b64encode(initial).decode(),
                                       sha256=sha256(initial).hexdigest())
                    expect(tool('create_file', filename=policy_alias, **create_args), 'WRITE_ACCESS_DENIED')
                    expect(tool('create_file', filename=alias, **create_args), 'OK', True)
                    expect(tool('create_file', filename=alias, **create_args), 'FILE_ALREADY_EXISTS')
                    expect(replace(alias, b'wrong', b'// replacement'), 'FILE_CHANGED')
                    folder_entry = '+' + project.as_posix()
                    prefix = 'shared/' + sha256(folder_entry.encode()).hexdigest() + '/'
                    write_grants.write_text(json.dumps([folder_entry]), encoding='utf-8')
                    assert tool('server_info')['write_folders'] == [
                        {'prefix': prefix, 'display_name': project.name},
                    ]
                    expect(replace(alias, initial, b'// replacement'), 'WRITE_ACCESS_DENIED')
                    expect(tool('create_file', filename=prefix + '../outside.cpp', **create_args),
                           'WRITE_ACCESS_DENIED')
                    expect(tool('create_file', filename=prefix + 'nested//file.cpp', **create_args),
                           'WRITE_ACCESS_DENIED')
                    expect(tool('create_file', filename=prefix + 'nested/deeper/new.cpp', **create_args), 'OK', True)
                    assert (nested / 'new.cpp').read_bytes() == initial
                    replaced = replace(prefix + 'nested/deeper/dummy.cpp', initial, b'// replacement')
                    expect(replaced, 'OK', True)
                    assert dummy.read_bytes() == b'// replacement'
                    assert base64.b64decode(tool('read_file', filename=alias)['data_base64']) == b'// replacement'
                    write_grants.write_text('[]', encoding='utf-8')
                    expect(replace(prefix + 'nested/deeper/dummy.cpp', b'// replacement', initial), 'WRITE_ACCESS_DENIED')
                    assert not list(project.rglob('.fileexchange-*.tmp'))

                    journal = logs / 'transactions.jsonl'
                    rows = [json.loads(line) for line in journal.read_text(encoding='utf-8').splitlines()]
                    # Reconstruct the journal left by interruption immediately after commit.
                    journal.write_bytes(b''.join(
                        (json.dumps(row) + '\n').encode()
                        for row in rows
                        if not (row.get('transaction_id') == replaced['transaction_id']
                                and row.get('phase') == 'outcome')
                    ))
                    reconciled = subprocess.run([str(executable), '--reconcile-fixture', str(root)],
                                                capture_output=True, check=True, timeout=15)
                    recovery = json.loads(reconciled.stdout)
                    assert not recovery['pending'], recovery
                    [record] = recovery['recorded']
                    assert record['observation'] == 'MATCHES_NEW' and record['cleanup'] == 'ABSENT', record
                    assert record['destination_path'] == dummy.as_posix(), record
                finally:
                    shutil.rmtree(project)

                write_grants.write_text('["*"]', encoding='utf-8')
                logs.rename(root / 'SavedLogs')
                expect(replace('fixture.bin', maximum, b'audit'), 'LOG_ERROR')
                expect(replace('fixture.bin', maximum, b'blocked'), 'RECOVERY_REQUIRED')
                assert target.read_bytes() == maximum
                process.stdin.close()
                assert process.wait(timeout=15) == 0
            finally:
                if process.poll() is None:
                    process.kill()

        records = [json.loads(line) for line in
                   (root / 'SavedLogs' / 'transactions.jsonl').read_text().splitlines()]
        assert not any('data_base64' in row for row in records)
        successful = [row for row in records if row.get('committed') and not row.get('destination_path')]
        assert len(successful) == 4
        for committed in successful:
            transaction = [row for row in records if row.get('transaction_id') == committed['transaction_id']]
            assert [row['phase'] for row in transaction] == ['prepare', 'staged', 'intent', 'outcome']
            assert len(transaction[1]['native_staging_identity']) == 40
            assert all(row['old_sha256'] == row['expected_existing_sha256'] for row in transaction)
    print('Native MCP conditional replace fixture checks passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    check(parser.parse_args().executable.resolve(strict=True))


if __name__ == '__main__':
    main()
