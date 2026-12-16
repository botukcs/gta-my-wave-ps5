"""Verify the real game's radio-state reader using a local memory fixture."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
game = (root / 'src/player/game.c').read_text(encoding='utf-8')
start = game.index('static uint64_t confirmed_vehicle;')
end = game.index('int game_poll_custom(void) {')
function = game[start:game.index('\n}', end) + 2]
with tempfile.TemporaryDirectory() as work:
    work = Path(work)
    test = work / 'state.c'
    test.write_text('''
#include <assert.h>
#define L(...) ((void)0)
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <time.h>
enum { ST_ASSET=872, AS_OFF=1792, O_EMITTER=0xf90, OBJ_RVA=0, O_VEH=0xf98, O_CUR=0xf68, O_RADIO_ON=0x1008, E_ON=32, REQV=40, REQP=48 };
static int g_pid=1, g_offcave_installed;
static uint64_t g_obj=64, g_base, g_clone=256;
static uint64_t emitter=1024, root=64, vehicle=512, current=256;
static uint8_t on=1;
static uint64_t asset=256+AS_OFF;
static uint64_t rq(uint64_t a) { assert(a==g_clone+ST_ASSET); return asset; }
static int fail_read;
static int rd(uint64_t a, void *b, size_t n) {
    if (fail_read) return -1;
    if (a == OBJ_RVA) memcpy(b, &root, n);
    else if (a == g_obj+O_CUR) {
        assert(n == 161);
        unsigned char *data = b;
        memset(data, 0, n);
        memcpy(data, &current, 8);
        memcpy(data+40, &emitter, 8);
        memcpy(data+48, &vehicle, 8);
        data[160] = on;
    }
    else return -1;
    return 0;
}
static uint64_t scan_emitters(uint64_t want) { (void)want; assert(0); return 0; }
static int prw(uint64_t a, void *b, size_t n, int w) {
    (void)a; (void)b; (void)n; (void)w; assert(0); return -1;
}
''' + function + '''
int main(void) {
    emitter=0; assert(game_poll_custom()==0);
    emitter=1024; assert(game_poll_custom()==1);
    emitter=0; assert(game_poll_custom()==1);
    game_clear_vehicle(); assert(game_poll_custom()==0);
    emitter=1024; assert(game_poll_custom()==1); emitter=0;
    fail_read=1; assert(game_poll_custom()==-1); fail_read=0;
    assert(game_poll_custom()==0);
    emitter=1024; assert(game_poll_custom()==1); emitter=0;
    vehicle=768; assert(game_poll_custom()==0);
    vehicle=512; assert(game_poll_custom()==0);
    emitter=1024; assert(game_poll_custom() == 1);
    asset=0; assert(game_poll_custom() == -1); asset=g_clone+AS_OFF;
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
    assert(unified_hook_available(0, original, 7, 64, "abcd", 0));
    assert(!unified_hook_available(0, original, 7, 64, "abcd", 1));
    memory[64]=0xab; memory[65]=0xcd;
    assert(unified_hook_available(0, original, 7, 64, "abcd", 0));
    memory[65]=0xce;
    assert(!unified_hook_available(0, original, 7, 64, "abcd", 0));
    memory[65]=0xcd;
    memory[0]=0xe9; memory[1]=59; memset(memory+2, 0, 3); memory[5]=memory[6]=0x90;
    assert(unified_hook_available(0, original, 7, 64, "abcd", 0));
    assert(unified_hook_available(0, original, 7, 64, "abcd", 1));
    memory[64]=memory[65]=0;
    assert(!unified_hook_available(0, original, 7, 64, "abcd", 1));
    assert(!unified_hook_available(0, original, 7, 64, "abcd", 0));
    memory[64]=0xab; memory[65]=0xcd;
    memory[1]=60;
    assert(!unified_hook_available(0, original, 7, 64, "abcd", 0));
    fail_read=1;
    assert(!unified_hook_available(0, original, 7, 64, "abcd", 0));
}
''', encoding='utf-8')
    subprocess.run(['cc', '-Wall', '-Werror', '-fsanitize=address,undefined',
                    str(test), '-o', str(binary)], check=True)
    subprocess.run([binary], check=True)
    print('PASS: original/own hook accepted, foreign hook/cave and unreadable memory rejected')

    def extract(name):
        start = game.index(name)
        return game[start:game.index('\n}', start) + 2]

    test.write_text(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
static int vi, player;
static int port_state(int port) { return port == 47991 ? vi : player; }
static uint32_t g_pad_last;
''' + extract('static int external_radio(') + '\n' + extract('static int skip_edge(') + '\n' + extract('static int radio_disabled(') + r'''
static int off(const char *text) {
    FILE *f = tmpfile();
    assert(f && fputs(text, f) >= 0);
    rewind(f);
    int ok = radio_disabled(f);
    fclose(f);
    return ok;
}
int main(void) {
    for (vi=-1; vi<=1; ++vi)
        for (player=-1; player<=1; ++player)
            assert(external_radio() == (vi==1 && player==1));
    assert(!off("# Custom radio=0\n"));
    assert(off("Gyro aim=1\r\nCustom radio=0\r\n"));
    assert(off("  CUSTOM RADIO = 0 # off\n"));
    assert(!off("Custom radio=0\nCustom radio=1\n"));
    assert(!off("Custom radio=01\n"));
    assert(!off("Custom radio=1\n"));
    assert(!skip_edge(0x0200));
    assert(skip_edge(0x2200));
    assert(!skip_edge(0x2200));
    assert(!skip_edge(0));
    assert(!skip_edge(0x200c));
    assert(!skip_edge(0));
    assert(!skip_edge(0x2600));
    assert(!skip_edge(0x2200));
    assert(!skip_edge(0x0202));
    assert(skip_edge(0x2202));
}
''', encoding='utf-8')
    subprocess.run(['cc', '-Wall', '-Werror', '-fsanitize=address,undefined',
                    str(test), '-o', str(binary)], check=True)
    subprocess.run([binary], check=True)
    print('PASS: VI-Patch settings, single skip, held button, throttle, ViceTuner and LPZ combinations')

    # Run the actual startup control flow with simulated process and wheel readiness.
    radio = (root / 'src/player/radio.c').read_text(encoding='utf-8')
    start = radio.index('    // Wait for GTA VI before starting the service.')
    startup = radio[start:radio.index('    g_sock = socket(', start)]
    test.write_text(r'''
#include <assert.h>
#include <string.h>
#include <sys/socket.h>
#define WAVE_UNIFIED
#define wave_log(...) ((void)0)
#define L(...) ((void)0)
#define notify(...) ((void)0)
#define game_dump_stations() ((void)0)
#define game_coexist_info() 0
#define game_cleanup_caves() ((void)0)
#define wave_shutdown() ((void)0)
#define vr_stop_service() (++stopped)
#define vr_inject_service(log) (++services)
#define game_install_caves() (++installs, 0)
#define GAME_EXTERNAL_RADIO 1
static int source;
#define wave_use_source() (++source)
#define wave_source_run() 0
static int folder_mode, folder_runs;
#define wave_vi_detect() folder_mode
#define wave_vi_run() (++folder_runs,0)
static int waiting = -1;
#define game_init(log) (probes++ < delay ? waiting : process)
#define game_add_custom() (attempts++ < wheel_delay ? -1 : wheel)
#define usleep(n) (time_us += (n))
static int g_ctl=-1, g_game_ok;
static int stopped, services, probes, delay, process, attempts, wheel_delay, wheel, installs;
static long long time_us;
static int launch(void) {
    stopped=services=probes=attempts=installs=g_game_ok=0;
    time_us=0;
''' + startup + r'''
    return 0;
}
int main(void) {
    assert(!launch() && probes==1 && services==1 && attempts==1 && installs==1 && g_game_ok && !time_us);
    delay=2; wheel_delay=3;
    assert(!launch() && probes==3 && services==1 && attempts==4 && time_us==16000000);
    delay=0; wheel_delay=30;
    assert(launch()==1 && attempts==30 && stopped==1 && !installs && time_us==58000000);
    wheel_delay=0; wheel=-2;
    assert(launch()==1 && attempts==1 && stopped==1 && !installs);
    process=GAME_EXTERNAL_RADIO;
    assert(!launch() && source==1 && !services && !attempts && !installs);
    waiting=-3; delay=6;
    assert(!launch() && time_us==3000000 && source==2 && !services && !attempts && !installs);
    delay=0;
    folder_mode=2;
    assert(!launch() && !folder_runs && !services && !installs);
    folder_mode=1;
    assert(!launch() && folder_runs==1 && !services && !installs);
    for (process=-4; process<=-2; ++process)
        assert(launch()==1 && !services && !attempts && !installs);
}
''', encoding='utf-8')
    subprocess.run(['cc', '-Wall', '-Werror', '-fsanitize=address,undefined',
                    str(test), '-o', str(binary)], check=True)
    subprocess.run([binary], check=True, timeout=5)
    print('PASS: already running game, delayed startup, radio timeout and conflicts (mocked PS5)')
