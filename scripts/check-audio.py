"""Exercise the service's real PCM queue and output backpressure with a mock sink."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
src = (root/'src/svc/radio_svc.c').read_text(encoding='utf-8')
queue = src[src.index('static uint32_t queued_locked'):src.index('static double mono_now')]
write = src[src.index('static int sui_write_grain'):src.index('// Pause the producer')]
with tempfile.TemporaryDirectory() as work:
    test = Path(work)/'audio.c'
    test.write_text('''
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include "shellui_inject.h"
#define GRAIN SUI_GRAIN
#define RING_FRAMES (GRAIN * 4)
static int16_t g_ring[RING_FRAMES*2];
static uint32_t g_wr, g_rd;
static atomic_int g_paused;
static atomic_uint g_flush_id;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_kmx = PTHREAD_MUTEX_INITIALIZER;
static struct sui_ring sink;
static intptr_t g_sui_ring_addr;
static int g_sui_pid, fail;
static int kernel_proc_copyout(int pid, intptr_t off, void *p, size_t n) {
    if (fail) return -1;
    memcpy(p, (char *)&sink + off, n);
    return 0;
}
static int kernel_proc_copyin(int pid, const void *p, intptr_t off, size_t n) {
    assert(off >= 0 && off+n <= sizeof sink);
    memcpy((char *)&sink + off, p, n);
    return 0;
}
''' + queue + write + '''
int main(void) {
    int16_t sample[GRAIN*2], out[GRAIN*2];
    unsigned id;
    for (int i=0; i<GRAIN*2; ++i) sample[i]=1000;
    for (int i=0; i<10; ++i) {
        ring_put(sample, GRAIN);
        assert(ring_take(out, 50, &id)==GRAIN && out[0]==500 && !ring_count());
    }
    ring_put(sample, GRAIN);
    g_paused=1;
    assert(!ring_take(out, 100, &id));
    ring_flush();
    assert(id!=g_flush_id && !ring_count());
    g_paused=0;
    assert(!ring_take(out, 100, &id));
    sink.wr=sink.rd=SUI_RING_SLOTS-2;
    for (int i=0; i<6; ++i) assert(!sui_write_grain(sample));
    assert(sui_write_grain(sample)==-1 && sink.wr==4);
    sink.rd=1;
    assert(!sui_write_grain(sample) && sink.wr==5);
    sink.wr=SUI_RING_SLOTS;
    assert(sui_write_grain(sample)==-2);
    fail=1;
    assert(sui_write_grain(sample)==-2);
}
''', encoding='utf-8')
    binary = Path(work)/'test'
    subprocess.run(['cc', '-Wall', '-Werror', '-fsanitize=address,undefined', '-pthread',
                    '-I'+str(root/'src/svc'), str(test), '-o', str(binary)], check=True)
    subprocess.run([binary], check=True, timeout=10)
    print('PASS: queue wrap, volume, mute, flush, bounded output and sink failures')
