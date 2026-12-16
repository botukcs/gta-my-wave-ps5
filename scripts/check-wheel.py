"""Synthetic radio wheel state, no game process required."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    src = Path(work) / 'wheel.c'
    src.write_text(r"""
#include <stdint.h>
#include <string.h>
#include <assert.h>
enum { O_WHEEL=0x964, O_LIST=0x40 };
static uint64_t g_obj=128, g_base=0, g_clone=999;
static unsigned char data[65536];
static int rd(uint64_t a, void *b, size_t n) {
    if (a == 0xADB71AC) a=8;
    if (a == 0xABC28B8) a=16;
    if (a == 0xE7688E0) a=48;
    if (a > sizeof data || n > sizeof data-a) return -1;
    memcpy(b,data+a,n); return 0;
}
static void put(uint64_t at, uint64_t x) { memcpy(data+at,&x,8); }
#include "wave_wheel.h"
int main(void) {
    put(8,4); put(16,4096); put(48,16384);
    put(g_obj+O_WHEEL,23); put(g_obj+O_LIST+8*22,g_clone);
    put(g_obj+0xD88,0x100000001ull); put(g_obj+0xD90,12000);
    put(12000,12100); put(12100,0xA2EE5A8); put(12108,1);
    put(12116,0x180000000ull);
    put(4096+0x15A8,13000); put(4096+0x15B0,0x800000001ull);
    put(13000,14000); put(14008,0xA2AD150); put(14024,0x10A92E);
    put(16384+0x38,18000); put(16384+0x30,1);
    struct wave_events q={0x2C790E9C,4,0,0,0,20000};
    memcpy(data+18016,&q,sizeof q);
    struct wave_selection e={0x984750E7,22,0x25F3C684,0};
    memcpy(data+20072,&e,sizeof e);
    assert(wave_custom_highlighted());
    assert(!wave_wheel_press(2,0));
    assert(!wave_wheel_press(0,200));
    assert(wave_wheel_press(0x8002,240));
    assert(!wave_wheel_press(0x8002,300));
    assert(!wave_wheel_press(0,340));
    assert(!wave_wheel_press(2,370));
    put(8,0); assert(!wave_custom_highlighted());
    assert(!wave_wheel_press(0,600)); assert(!wave_wheel_press(2,640));
    put(8,4); assert(!wave_wheel_press(2,720));
    put(8,260); assert(!wave_custom_highlighted());
    put(8,4); put(14024,12); assert(!wave_custom_highlighted());
    put(14024,0x10A92E); put(20080,0x77D5B725); assert(!wave_custom_highlighted());
    put(20080,0x25F3C684); put(g_obj+O_LIST+8*22,321); assert(!wave_custom_highlighted());
    put(g_obj+O_LIST+8*22,g_clone); assert(wave_custom_highlighted());
    put(18024,65); assert(!wave_custom_highlighted());
}
""")
    exe = Path(work) / 'wheel'
    subprocess.run(['cc','-Wall','-Werror','-fsanitize=address,undefined',
                    '-I',root/'src/player',src,'-o',exe],check=True)
    subprocess.run([exe],check=True,timeout=5)
    print('PASS: wheel, trigger hold, throttle, pause, unrelated callbacks, tab and station changes')
