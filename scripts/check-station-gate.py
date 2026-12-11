"""Exercise the player's pause and command handlers without a PS5 process."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
radio = (root / 'src/player/radio.c').read_text(encoding='utf-8')


def handler(name):
    start = radio.index(name)
    return radio[start:radio.index('\n}', start) + 2]


with tempfile.TemporaryDirectory() as work:
    work = Path(work)
    test = work / 'gate.c'
    test.write_text('''
#include <assert.h>
#include <stdlib.h>
#include <string.h>
enum { C_NONE, C_NEXT, C_PREV, C_STOP };
static int g_user_pause, g_auto_pause, g_paused, g_custom_active, g_game_ok, g_inveh, g_volume;
static int selected, resumed;
static const char g_title[] = "test";
#define L(...) ((void)0)
#define write_nowplaying(x) ((void)0)
#define game_update_name(x) ((void)0)
#define set_volume(x) ((void)0)
#define save_settings() ((void)0)
static int game_poll_custom(void) { return selected; }
static void pkt(int code, void *p, int n) { (void)p; (void)n; resumed += code == 7; }
''' + '\n'.join(handler(sig) for sig in (
        'static void apply_pause(void) {', 'static void apply_mode(void) {',
        'static int do_cmd(const char *c) {')) + '''
int main(void) {
    apply_mode();
    assert(g_paused && !resumed);
    g_game_ok = 1;
    g_inveh = selected = 1;
    apply_mode();
    assert(!g_paused && resumed == 1);
    selected = 0;
    apply_mode();
    do_cmd("resume");
    assert(g_paused && resumed == 1);
    selected = -1;
    do_cmd("resume");
    assert(g_paused && resumed == 1);
    selected = 1;
    g_inveh = -1;
    do_cmd("resume");
    assert(g_paused && resumed == 1);
    g_inveh = 0;
    apply_mode();
    assert(g_paused && resumed == 1);
    do_cmd("pause");
    g_inveh = 1;
    apply_mode();
    assert(g_paused && resumed == 1);
    do_cmd("resume");
    assert(!g_paused && resumed == 2);
}
''', encoding='utf-8')
    exe = work / 'gate'
    subprocess.run(['cc', '-Wall', '-Werror', '-fsanitize=address,undefined',
                    str(test), '-o', str(exe)], check=True)
    subprocess.run([exe], check=True)
    print('PASS: startup, Custom, station change, unknown station/vehicle, vehicle exit, manual pause and resume')
