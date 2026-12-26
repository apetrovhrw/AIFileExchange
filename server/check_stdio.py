"""Verify the native MCP probe over a real subprocess pipe."""
import argparse
import json
from pathlib import Path
import subprocess


def message(method, request_id=None, **params):
    request = {'jsonrpc': '2.0', 'method': method}
    if request_id is not None:
        request['id'] = request_id
    if params:
        request['params'] = params
    return json.dumps(request, ensure_ascii=False).encode('utf-8') + b'\n'


def check(executable):
    sample = 'line one\nline two — sample'
    requests = [
        message('initialize', 1, protocolVersion='2025-11-25', capabilities={},
                clientInfo={'name': 'fixture', 'version': '1'}),
        message('tools/list', 2),
        message('notifications/initialized'),
        message('ping', 'ping'),
        message('tools/list', 3),
        message('tools/call', 4, name='server_info'),
        message('tools/call', 5, name='echo', arguments={'text': sample}),
        message('tools/call', 6, name='echo', arguments={'text': 5}),
        message('tools/call', 7, name='read_file', arguments={'filename': 'fixture.bin'}),
        message('unknown', 8),
        b'not json\n',
        b'x' * 65537 + b'\n',
        message('ping', 9),
    ]
    run = subprocess.run([str(executable)], input=b''.join(requests),
                         capture_output=True, check=True, timeout=15)
    replies = [json.loads(line) for line in run.stdout.splitlines()]
    assert len(replies) == 12 and all(r['jsonrpc'] == '2.0' for r in replies), replies
    assert [r['id'] for r in replies] == [1, 2, 'ping', 3, 4, 5, 6, 7, 8, None, None, 9]
    assert replies[0]['result']['protocolVersion'] == '2025-11-25'
    assert 'tools' in replies[0]['result']['capabilities']
    assert replies[1]['error']['code'] == -32000
    assert replies[2]['result'] == {}
    assert [t['name'] for t in replies[3]['result']['tools']] == ['server_info', 'echo']
    info = replies[4]['result']['structuredContent']
    assert info['implementation'] == 'Qt/C++' and info['file_access'] is info['write_access'] is False
    echo = replies[5]['result']
    assert echo['structuredContent'] == {'text': sample}
    assert json.loads(echo['content'][0]['text']) == {'text': sample}
    assert [r['error']['code'] for r in replies[6:11]] == [-32602, -32602, -32601, -32700, -32600]
    assert replies[11]['result'] == {}
    print('Native MCP stdio checks passed (12 responses).')


def check_diagnostic(executable):
    requests = b''.join([
        message('tools/call', 1, name='server_info'),
        message('initialize', 2, protocolVersion='2025-11-25', capabilities={},
                clientInfo={'name': 'fixture', 'version': '1'}),
        message('tools/call', 3, name='server_info'),
        message('notifications/initialized'),
        message('tools/call', 4, name='server_info'),
        message('tools/call', 5, name='read_file', arguments={'filename': 'fixture.bin'}),
    ])
    run = subprocess.run([str(executable), '--tunnel-diagnostic'], input=requests,
                         capture_output=True, check=True, timeout=15)
    replies = [json.loads(line) for line in run.stdout.splitlines()]
    assert [r['id'] for r in replies] == [1, 2, 3, 4, 5]
    info = [replies[i]['result']['structuredContent'] for i in (0, 2, 3)]
    assert [value['stdio_session'] for value in info] == [
        'no_initialize', 'initialize_only', 'initialized',
    ]
    assert all(value['file_access'] is False and value['write_access'] is False for value in info)
    assert replies[-1]['error']['code'] == -32602
    print('Tunnel handshake diagnostics passed (5 responses).')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    executable = parser.parse_args().executable.resolve(strict=True)
    check(executable)
    check_diagnostic(executable)


if __name__ == '__main__':
    main()
