"""Exercise real HTTP parsing and ICY boundaries using two fake songs."""
import subprocess
import tempfile
from pathlib import Path

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / 'one').write_bytes(b'A' * 5000)
    (work / 'two').write_bytes(b'B' * 3500)
    (work / 'client.c').write_text(r"""
#include "wave_source.c"
#include <assert.h>
int game_alive(void) { return 1; }
static int song, valid = 1, started, ended;
void wave_log(int level, const char *fmt, ...) {}
int wave_next(char *name, unsigned size, int (*pump)(void), int *command) {
    if (++song > 2) return 0;
    snprintf(name, size, "%s", song == 1 ? "Первый" : "Второй");
    return 1;
}
const char *wave_source_audio(void) { return song == 1 ? "one" : "two"; }
int wave_source_valid(void) { return valid; }
void wave_started(void) { ++started; }
void wave_finished(int skipped) { ++ended; }
void wave_set_output(int on) {}
int main(int argc, char **argv) {
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    valid = argc == 1;
    char req[512];
    int n = read(0, req, sizeof req);
    assert(n > 0 && write(pair[0], req, n) == n);
    serve(pair[1]);
    close(pair[1]);
    char buf[16384];
    while ((n = read(pair[0], buf, sizeof buf)) > 0) fwrite(buf, 1, n, stdout);
    close(pair[0]);
    assert(!started || (started == 2 && ended == 2));
}
""", encoding='utf8')
    subprocess.run(['cc', '-I', str(Path(__file__).resolve().parents[1]/'src/player'),
                    '-fsanitize=address,undefined', '-no-pie', 'client.c', '-o', 'client'],
                   cwd=work, check=True)

    def request(path='wave.mp3', icy=0, args=()):
        msg = f'GET /{path} HTTP/1.1\r\nIcy-MetaData: {icy}\r\n\r\n'
        return subprocess.check_output(['./client', *args], input=msg.encode(),
                                       timeout=5, cwd=work).split(b'\r\n\r\n', 1)

    assert b'404' in request('other')[0]
    assert b'503' in request(args=('logout',))[0]
    audio = b'A' * 5000 + b'B' * 3500
    assert request()[1] == audio
    header, data = request(icy=1)
    assert b'icy-metaint: 4096' in header and b'audio/mpeg' in header
    for name in ('Первый', 'Второй'):
        assert data[:4096] == audio[:4096]
        end = 4097 + data[4096] * 16
        assert name.encode() in data[4097:end]
        data, audio = data[end:], audio[4096:]
    assert data == audio
    print('PASS: HTTP source, logout, continuous audio and ICY metadata')
