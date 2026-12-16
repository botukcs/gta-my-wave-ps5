"""Exercise the actual C HTTP server on Linux, without contacting Yandex."""
import http.client
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
import sys

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    work = Path(work)
    harness = work / 'main.c'
    harness.write_text('#include "wave.h"\n#include <unistd.h>\nint main(void) { if(wave_init()) return 1; sleep(30); wave_shutdown(); }\n')
    flags = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-g'] if '--sanitize' in sys.argv else []
    subprocess.run(['cc', *flags, '-Wall', '-Wextra', '-Werror', '-DWAVE_DIR="' + str(work) + '"',
                    '-I' + str(root / 'src/player'), '-I' + os.environ.get('HOST_CURL_INCLUDE', str(root / '.deps/curl-8.24.0/include')),
                    str(harness),
                    str(root / 'src/player/wave.c'), str(root / 'src/player/wave_log.c'), str(root / 'src/third_party/cJSON.c'),
                    '-I' + os.environ.get('HOST_OPENSSL_INCLUDE', '/usr/include'), '-l:libcurl.so.4', '-l:libcrypto.so.3', '-lpthread', '-o', str(work / 'web')], check=True)
    (work / 'web-code.txt').write_text('legacy-test-code')
    p = subprocess.Popen([str(work / 'web')])
    try:
        for _ in range(100):
            if p.poll() is not None:
                raise RuntimeError('server failed to start')
            if (work / 'wave.log').exists():
                time.sleep(.1)
                break
            time.sleep(.05)
        assert not (work / 'web-code.txt').exists()
        def request(path, data=None, method=None):
            c = http.client.HTTPConnection('127.0.0.1', 9120, timeout=5)
            headers = {'Content-Type': 'application/json'}
            body = json.dumps(data) if data is not None else None
            c.request(method or ('POST' if data is not None else 'GET'), path, body, headers)
            r = c.getresponse()
            result = r.status, r.read()
            c.close()
            return result
        def raw(data):
            if data.startswith(b'POST ') and b'Content-Type:' not in data:
                data = data.replace(b'\r\n', b'\r\nContent-Type: application/json\r\n', 1)
            with socket.create_connection(('127.0.0.1', 9120), timeout=5) as s:
                s.sendall(data)
                s.shutdown(socket.SHUT_WR)
                return s.recv(4096)
        page = request('/')[1]
        assert b'id="pair"' not in page and b'X-Wave-Key' not in page
        assert b'refreshStatus();' in page
        assert b'415' in raw(b'POST /api/auth/logout HTTP/1.1\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n\r\n{}')
        assert request('/api/auth/logout', {}, method='OPTIONS')[0] == 405
        assert request('/')[0] == 200
        assert request('/api/status')[0] == 200
        assert json.loads(request('/api/status')[1])['authorized'] is False
        assert request('/api/diagnostics')[0] == 200
        assert b'modeSwitch' not in page
        assert request('/api/source', {'enabled': True})[0] != 200
        assert 'nextSource' not in json.loads(request('/api/status')[1])
        assert request('/api/debug', {'enabled': True})[0] == 200
        assert request('/api/debug', {'enabled': 'yes'})[0] == 400
        assert json.loads(request('/api/diagnostics')[1])['debug'] is True
        assert b'400' in raw(b'POST /api/auth/token HTTP/1.1\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\n{}')
        assert b'400' in raw(b'POST /api/auth/token HTTP/1.1\r\nContent-Length: -1\r\n\r\n')
        assert b'400' in raw(b'POST /api/auth/token HTTP/1.1\r\nContent-Length: \r\n\r\n')
        assert b'413' in raw(b'POST /api/auth/token HTTP/1.1\r\nContent-Length: 99999999999999999999\r\n\r\n')
        assert b'400' in raw(b'POST /api/auth/token HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n')
        assert b'400' in raw(b'POST /api/auth/token HTTP/1.1\r\nContent-Length: 3\r\n\r\n{\0}')
        assert b'400' in raw(('POST /api/auth/token HTTP/1.1\r\nContent-Length: 6\r\n\r\n{}junk').encode())
        # A browser that disconnects before receiving the body must not kill the process.
        with socket.create_connection(('127.0.0.1', 9120), timeout=5) as s:
            s.sendall(b'GET / HTTP/1.0\r\n\r\n')
        assert request('/api/status')[0] == 200
        if '--live-device' in sys.argv:
            code_status, code_body = request('/api/auth/start', {})
            code = json.loads(code_body)
            assert code_status == 200 and code.get('code') and code.get('url') == 'https://ya.ru/device', 'Yandex device flow unavailable'
            print('PASS: Yandex issued a device code over verified HTTPS (code not logged)')
        assert request('/api/auth/token', {'token': 'dummy-test-token'}, method='GET')[0] == 405
        assert request('/api/auth/token', {'token': 'bad\r\nheader'})[0] == 400
        assert request('/api/auth/token', {'token': 'bad\tvalue'})[0] == 400
        assert request('/api/auth/token', {'token': 'dummy-test-token'})[0] == 200
        assert json.loads(request('/api/status')[1])['authorized'] is True
        assert b'dummy-test-token' not in request('/api/status')[1]
        assert (work / 'wave-token.json').stat().st_mode & 0o777 == 0o600
        for removed in ('pause', 'resume'):
            assert request('/api/command', {'command': removed})[0] == 400
            assert ('data-cmd="' + removed + '"') not in request('/')[1].decode()
        assert request('/api/command', {'command': 'stop'})[0] == 400
        assert request('/api/command', {'command': 'vol 101'})[0] == 400
        assert request('/api/command', {'command': 'vol ' + '9'*2000})[0] == 400
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
            receiver.bind(('127.0.0.1', 9132))
            receiver.settimeout(2)
            assert request('/api/command', {'command': 'next'})[0] == 200
            assert receiver.recv(100) == b'next'
        assert request('/api/auth/logout', {})[0] == 200
        assert not (work / 'wave-token.json').exists()
        assert json.loads(request('/api/status')[1])['authorized'] is False
        diagnostics = request('/api/diagnostics')[1]
        for secret in [b'dummy-test-token', b'legacy-test-code', b'bad\tvalue']:
            assert secret not in diagnostics
            assert secret not in (work / 'wave.log').read_bytes()
        print('PASS: code-free web access, methods, token secrecy/persistence, command validation, UDP control, logout')
        print('PASS: malformed/duplicate headers, overflow/NUL/trailing JSON, disconnects, diagnostics and log secrecy')
    finally:
        p.terminate()
        p.wait(timeout=5)
