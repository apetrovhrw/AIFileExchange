"""Exercise create-only MCP calls in an isolated Windows fixture."""
import argparse
import base64
from hashlib import sha256
import json
import os
from pathlib import Path
from queue import Queue
import subprocess
import tempfile
from threading import Thread

from check_stdio import message


def check(executable):
    with tempfile.TemporaryDirectory(prefix='FileExchangeCreate-') as temporary:
        root = Path(temporary)
        exchange = root / 'Exchange'
        logs = root / 'Logs'
        exchange.mkdir()
        logs.mkdir()
        env = os.environ.copy()
        env['FILEEXCHANGE_LOCAL_UNLOCK'] = '1'
        env.pop('CONTROL_PLANE_API_KEY', None)
        command = [str(executable), '--tunnel-diagnostic', '--read-fixture', str(root),
                   '--recover-on-startup', '--enable-create']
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

            def create(name, data=b'', *, encoded=None, checksum=None):
                return tool('create_file', filename=name,
                            data_base64=base64.b64encode(data).decode() if encoded is None else encoded,
                            sha256=sha256(data).hexdigest() if checksum is None else checksum)

            def expect(result, status, committed=False):
                assert (result['status'], result.get('committed', False)) == (status, committed), result

            try:
                names = [tool['name'] for tool in request('tools/list')['result']['tools']]
                assert 'create_file' in names and 'replace_file' not in names
                assert not tool('server_info')['write_access']
                expect(create('empty.bin'), 'ACCESS_DENIED')
                (root / 'read.grants.json').write_text('["*"]', encoding='utf-8')
                expect(create('empty.bin'), 'WRITE_ACCESS_DENIED')
                (root / 'write.grants.json').write_text('["*"]', encoding='utf-8')
                assert tool('server_info')['write_access']

                expect(create('empty.bin'), 'OK', True)
                expect(create('empty.bin', b'overwrite'), 'FILE_ALREADY_EXISTS')
                assert (exchange / 'empty.bin').read_bytes() == b''
                binary = bytes(range(256))
                expect(create('binary.bin', binary), 'OK', True)
                assert base64.b64decode(tool('read_file', filename='binary.bin')['data_base64']) == binary
                maximum = os.urandom(1024 * 1024)
                expect(create('maximum.bin', maximum), 'OK', True)
                assert (exchange / 'maximum.bin').read_bytes() == maximum
                expect(create('over.bin', maximum + b'x'), 'FILE_TOO_LARGE')
                expect(create('bad.bin', encoded='a='), 'INVALID_BASE64')
                expect(create('../bad.bin'), 'INVALID_FILENAME')
                expect(create('mismatch.bin', b'x', checksum='0' * 64), 'CHECKSUM_MISMATCH')
                assert not list(exchange.glob('.fileexchange-*.tmp'))

                (root / 'write.grants.json').unlink()
                expect(create('revoked.bin'), 'WRITE_ACCESS_DENIED')
                read_grants = root / 'read.grants.json'
                write_grants = root / 'write.grants.json'
                read_grants.unlink()
                write_grants.write_text('["scoped.bin"]', encoding='utf-8')
                assert tool('server_info')['write_access']
                assert not tool('server_info')['file_access']
                expect(create('outside.bin'), 'WRITE_ACCESS_DENIED')
                expect(create('scoped.bin', b'scoped'), 'OK', True)
                expect(tool('read_file', filename='scoped.bin'), 'ACCESS_DENIED')

                read_grants.write_text('["scoped.bin"]', encoding='utf-8')
                assert tool('list_files')['files'] == ['scoped.bin']
                expect(tool('read_file', filename='scoped.bin'), 'OK')
                expect(tool('file_info', filename='empty.bin'), 'ACCESS_DENIED')
                read_grants.write_text('[]', encoding='utf-8')
                expect(tool('read_file', filename='scoped.bin'), 'ACCESS_DENIED')
                write_grants.write_text('', encoding='utf-8')
                assert not tool('server_info')['write_access']
                expect(create('outside.bin'), 'ACCESS_DENIED')
                (exchange / 'scoped.bin').unlink()

                project = root / 'Project logs'
                project.mkdir()
                external = project / 'latest log.txt'
                external.write_bytes(b'latest results')
                (project / 'private.txt').write_bytes(b'not shared')
                entry = '@' + external.as_posix()
                alias = 'shared/' + sha256(entry.encode('utf-8')).hexdigest()
                read_grants.write_text(json.dumps([entry]), encoding='utf-8')
                listing = tool('list_files')
                assert listing['files'] == [alias], listing
                assert listing['shared_files'] == [{'filename': alias, 'display_name': external.name}], listing
                result = tool('read_file', filename=alias)
                assert base64.b64decode(result['data_base64']) == b'latest results', result
                expect(tool('file_info', filename=alias), 'OK')
                private_alias = 'shared/' + sha256(('@' + (project / 'private.txt').as_posix()).encode()).hexdigest()
                expect(tool('read_file', filename=private_alias), 'ACCESS_DENIED')
                write_grants.write_text(json.dumps(['+' + (project / '..').as_posix()]), encoding='utf-8')
                assert not tool('server_info')['write_access']
                read_grants.write_text('[]', encoding='utf-8')
                expect(tool('read_file', filename=alias), 'ACCESS_DENIED')

                nest = project / 'nested'
                nest.mkdir()
                (nest / 'nested.txt').write_bytes(b'nested log')
                folder_entry = '+' + project.as_posix()
                folder_alias = 'shared/' + sha256(folder_entry.encode('utf-8')).hexdigest()
                read_grants.write_text(json.dumps([folder_entry]), encoding='utf-8')
                first_list = tool('list_files')
                assert set(first_list['files']) == {
                    folder_alias + '/latest log.txt', folder_alias + '/private.txt',
                    folder_alias + '/nested/nested.txt',
                }, first_list
                (project / 'new-log.txt').write_bytes(b'new log')
                log_alias = folder_alias + '/new-log.txt'
                assert log_alias in tool('list_files')['files']
                result = tool('read_file', filename=log_alias)
                assert base64.b64decode(result['data_base64']) == b'new log', result
                nested_alias = folder_alias + '/nested/nested.txt'
                nested = tool('read_file', filename=nested_alias)
                assert base64.b64decode(nested['data_base64']) == b'nested log', nested
                expect(tool('read_file', filename=folder_alias + '/../outside.txt'), 'ACCESS_DENIED')
                read_grants.write_text(json.dumps([entry]), encoding='utf-8')
                expect(tool('read_file', filename=log_alias), 'ACCESS_DENIED')
                expect(tool('read_file', filename=nested_alias), 'ACCESS_DENIED')
                expect(tool('read_file', filename=alias), 'OK')

                read_grants.write_text('["*"]', encoding='utf-8')
                write_grants.write_text('["*"]', encoding='utf-8')
                logs.rename(root / 'SavedLogs')
                expect(create('audit.bin'), 'LOG_ERROR')
                expect(create('blocked.bin'), 'RECOVERY_REQUIRED')
                assert set(path.name for path in exchange.iterdir()) == {
                    'empty.bin', 'binary.bin', 'maximum.bin',
                }
                process.stdin.close()
                assert process.wait(timeout=15) == 0
            finally:
                if process.poll() is None:
                    process.kill()

        records = [json.loads(line) for line in
                   (root / 'SavedLogs' / 'transactions.jsonl').read_text().splitlines()]
        assert not any('data_base64' in row for row in records)
        for name in ('empty.bin', 'binary.bin', 'maximum.bin'):
            committed = next(row for row in records if row.get('committed') and row['filename'] == name)
            transaction = [row for row in records if row.get('transaction_id') == committed['transaction_id']]
            assert [row['phase'] for row in transaction] == ['prepare', 'staged', 'intent', 'outcome']
            assert len(transaction[1]['native_staging_identity']) == 40
    print('Native MCP create fixture checks passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    check(parser.parse_args().executable.resolve(strict=True))


if __name__ == '__main__':
    main()
