"""Exercise the native read-only server across real stdio pipes."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
from queue import Queue
import subprocess
import tempfile
from threading import Thread

from check_stdio import message


def check(probe):
    payload = bytes(range(256))
    digest = hashlib.sha256(payload).hexdigest()
    with tempfile.TemporaryDirectory(prefix='FileExchangeMcpRead-') as tmp:
        root = Path(tmp)
        (root / 'Exchange').mkdir()
        logs = root / 'Logs'
        logs.mkdir()
        (root / 'Exchange' / 'fixture.bin').write_bytes(payload)
        for unlocked in (False, True):
            read = root / 'read.grants.json'
            write = root / 'write.grants.json'
            read.write_text('["*"]', encoding='utf-8')
            write.write_text('["*"]', encoding='utf-8')
            env = os.environ.copy()
            env.pop('FILEEXCHANGE_LOCAL_UNLOCK', None)
            if unlocked:
                env['FILEEXCHANGE_LOCAL_UNLOCK'] = '1'
            env.pop('CONTROL_PLANE_API_KEY', None)
            with subprocess.Popen([str(probe), '--tunnel-diagnostic', '--read-fixture', str(root)],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env) as process:
                replies = Queue()
                reader = Thread(target=lambda: [replies.put(line) for line in process.stdout], daemon=True)
                reader.start()

                def request(method, request_id, **params):
                    process.stdin.write(message(method, request_id, **params))
                    process.stdin.flush()
                    response = json.loads(replies.get(timeout=10))
                    assert response['id'] == request_id, response
                    return response

                def call(name, request_id, **arguments):
                    return request('tools/call', request_id, name=name, arguments=arguments)

                try:
                    names = request('tools/list', 1)['result']['tools']
                    assert [item['name'] for item in names] == [
                        'server_info', 'echo', 'list_files', 'file_info', 'read_file',
                    ]
                    assert not read.exists() and not write.exists()
                    assert call('list_files', 2)['result']['structuredContent']['status'] == 'ACCESS_DENIED'
                    read.write_text('["*"]', encoding='utf-8')
                    listing = call('list_files', 3)['result']['structuredContent']
                    if unlocked:
                        assert listing == {'success': True, 'status': 'OK', 'files': ['fixture.bin'], 'count': 1}
                        metadata = call('file_info', 4, filename='fixture.bin')['result']['structuredContent']
                        assert metadata['size'] == len(payload) and metadata['sha256'] == digest
                        result = call('read_file', 5, filename='fixture.bin')['result']['structuredContent']
                        assert base64.b64decode(result['data_base64'], validate=True) == payload
                        assert call('read_file', 6, filename='../outside')['result']['structuredContent']['status'] == 'INVALID_FILENAME'
                        read.unlink()
                        assert call('read_file', 7, filename='fixture.bin')['result']['structuredContent']['status'] == 'ACCESS_DENIED'
                        assert call('create_file', 8)['error']['code'] == -32602
                        logs.rename(root / 'SavedLogs')
                        read.write_text('["*"]', encoding='utf-8')
                        failed = call('read_file', 9, filename='fixture.bin')['result']['structuredContent']
                        assert failed == {'success': False, 'status': 'LOG_ERROR'}
                    else:
                        assert listing['status'] == 'ACCESS_DENIED'
                    process.stdin.close()
                    assert process.wait(timeout=10) == 0
                finally:
                    if process.poll() is None:
                        process.kill()
        records = [json.loads(line) for line in
                   (root / 'SavedLogs' / 'transactions.jsonl').read_text().splitlines()]
        assert len(records) == 8, records
        assert [item['status'] for item in records].count('ACCESS_DENIED') == 4
        assert all('data_base64' not in item for item in records)
        assert any(item.get('sha256') == digest for item in records)
    print('Native MCP read fixture checks passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('probe', type=Path)
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('Windows is required.')
    check(args.probe.resolve(strict=True))


if __name__ == '__main__':
    main()
