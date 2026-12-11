"""Verify the real game's radio-state reader using a local memory fixture."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
game = (root / 'src/player/game.c').read_text(encoding='utf-8')
start = game.index('int game_poll_custom(void) {')
function = game[start:game.index('\n}', start) + 2]
with tempfile.TemporaryDirectory() as work:
    work = Path(work)
    test = work / 'state.c'
    test.write_text('''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <time.h>
enum { OBJ_RVA=0, O_VEH=8, O_CUR=16, O_RADIO_ON=24, E_ON=32, REQV=40, REQP=48 };
static int g_pid=1, g_offcave_installed;
static uint64_t g_obj=64, g_base, g_clone=256;
static uint64_t root=64, vehicle=512, current=256;
static uint8_t on=1;
static int fail_read;
static int rd(uint64_t a, void *b, size_t n) {
    if (fail_read) return -1;
    if (a == OBJ_RVA) memcpy(b, &root, n);
    else if (a == g_obj+O_VEH) memcpy(b, &vehicle, n);
    else if (a == g_obj+O_CUR) memcpy(b, &current, n);
    else if (a == g_obj+O_RADIO_ON) memcpy(b, &on, n);
    else return -1;
    return 0;
}
static uint64_t scan_emitters(uint64_t want) { (void)want; assert(0); return 0; }
static int prw(uint64_t a, void *b, size_t n, int w) {
    (void)a; (void)b; (void)n; (void)w; assert(0); return -1;
}
''' + function + '''
int main(void) {
    assert(game_poll_custom() == 1);
    on=0; assert(game_poll_custom() == 0);
    on=1; current=768; assert(game_poll_custom() == 0);
    current=g_clone; vehicle=0; assert(game_poll_custom() == 0);
    vehicle=512; fail_read=1; assert(game_poll_custom() == -1);
    fail_read=0; root=128; assert(game_poll_custom() == -1);
    root=g_obj; current=0; assert(game_poll_custom() == -1);
    current=g_clone; g_clone=0; assert(game_poll_custom() == -1);
}
''', encoding='utf-8')
    binary = work / 'state'
    subprocess.run(['cc', '-DWAVE_UNIFIED', '-Wall', '-Werror',
                    '-fsanitize=address,undefined', str(test), '-o', str(binary)], check=True)
    subprocess.run([binary], check=True)
    print('PASS: Custom, Radio Off, other station, missing vehicle, read failure and replaced radio object')
    start = game.index('static int hexb(')
    parse_hex = game[start:game.index('\n}', start) + 2]
    start = game.index('static int unified_hook_available(')
    preflight = game[start:game.index('\n}', start) + 2]
    test.write_text('''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint64_t g_base;
static uint8_t memory[128];
static int fail_read;
static int prw(uint64_t a, void *b, size_t n, int write) {
    assert(!write);
    if (fail_read || a + n > sizeof memory) return -1;
    memcpy(b, memory+a, n);
    return 0;
}
''' + parse_hex + '\n' + preflight + '''
int main(void) {
    uint8_t original[7] = {0x48, 1, 2, 3, 4, 5, 6};
    memcpy(memory, original, 7);
    assert(unified_hook_available(0, original, 7, 64, "abcd"));
    memory[64]=0xab; memory[65]=0xcd;
    assert(unified_hook_available(0, original, 7, 64, "abcd"));
    memory[65]=0xce;
    assert(!unified_hook_available(0, original, 7, 64, "abcd"));
    memory[65]=0xcd;
    memory[0]=0xe9; memory[1]=59; memset(memory+2, 0, 3); memory[5]=memory[6]=0x90;
    assert(unified_hook_available(0, original, 7, 64, "abcd"));
    memory[1]=60;
    assert(!unified_hook_available(0, original, 7, 64, "abcd"));
    fail_read=1;
    assert(!unified_hook_available(0, original, 7, 64, "abcd"));
}
''', encoding='utf-8')
    subprocess.run(['cc', '-Wall', '-Werror', '-fsanitize=address,undefined',
                    str(test), '-o', str(binary)], check=True)
    subprocess.run([binary], check=True)
    print('PASS: original/own hook accepted, foreign hook/cave and unreadable memory rejected')
