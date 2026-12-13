"""Run the production player against a two-level fixture and scripted station changes."""
from pathlib import Path
import tempfile
import wave
import subprocess

root = Path(__file__).resolve().parents[1]
src = root / 'src/player'
radio = (src / 'radio.c').read_text(encoding='utf-8')
start = radio.index('static float g_lvl, g_lim')
play = radio[start:radio.index('\n}', start) + 2]
with tempfile.TemporaryDirectory() as work:
    work = Path(work)
    code = work / 'play.c'
    code.write_text(r'''
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <assert.h>
#include "decoders.h"
#include "resample.h"
#define CHUNK 2048
#define PKT 512
#define wave_log(...) ((void)0)
#define L(...) ((void)0)
#define title_of(...) ((void)0)
#define track_gain(i) 1.0f
#define wave_active() 1
#define wave_duration_ms() 1000
#define wave_started() (++starts)
#define write_nowplaying(t) (++announcements)
#define wave_progress(t) ((void)(t))
#define poll_cmd() 0
#define ov_set_now_playing_time(t,d) ((void)(t))
enum { C_NONE, C_NEXT, C_STOP, C_RETUNE };
static int g_decode_errors, g_tracks_played, starts, announcements, packets, scenario, waits;
static double away_seconds;
static int wait_room(void) {
    ++waits;
    if (waits == 1) return scenario == 3 ? C_STOP : C_RETUNE;
    if (waits == 2) {
        away_seconds = scenario == 2 ? 2 : 0.6;
        return C_RETUNE;
    }
    return C_NONE;
}
static void pkt(int type, int16_t *pcm, int size) {
    assert(type == 2 && size > 0 && size <= PKT * 4);
    if (!packets) assert(*pcm > 0);
    else assert(*pcm < 0);
    ++packets;
}
''' + play + r'''
int main(int argc, char **argv) {
    assert(argc == 2);
    for (scenario=1; scenario<=3; ++scenario) {
        starts = announcements = packets = waits = 0;
        int result = play(argv[1]);
        assert(result == (scenario == 3 ? C_STOP : C_NONE));
        assert(starts == (scenario != 3));
        assert(announcements == 3 - scenario);
        if (scenario == 1) assert(packets >= 37 && packets <= 39);
        else assert(packets == (scenario == 2));
    }
}
''', encoding='utf-8')
    binary = work / 'play'
    subprocess.run(['cc', '-fsanitize=address,undefined', '-I'+str(src), str(code),
                    str(src/'decoders.c'), '-lm', '-o', str(binary)], check=True)
    for rate in (44100, 48000):
        fixture = work / 'test.wav'
        with wave.open(str(fixture), 'wb') as f:
            f.setparams((1, 2, rate, 0, 'NONE', ''))
            f.writeframes(b'\x00\x10' * (rate//2) + b'\x00\xf0' * (rate//2))
        subprocess.run([binary, fixture], check=True, timeout=10)
    print('PASS: 44.1/48 kHz playback, first tune, re-entry seek, elapsed track, stop, overlay count')
