"""Native preview: separate the player vehicle from nearby radios and SFX."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
game = (root / 'src/player/game.c').read_text()
adapter = (root / 'src/player/native_game.inc').read_text()
with tempfile.TemporaryDirectory() as work:
    src = Path(work)/'fixture.c'
    exe = Path(work)/'test'
    src.write_text(r'''
#include <stdint.h>
#include <string.h>
#include <assert.h>
static unsigned char m[16384];
enum { OBJ_RVA=32, ST_ASSET=24, NR_HASH=77, nr_asset=7000 };
static int nr_installed=1, compatible=1;
static int radio_compatible(void) { return compatible; }
enum { RVA_PED=8,O_COUNT=16,O_LIST=32,O_MAPN=128,O_MAPB=136,E_ST=8,E_ON=16,NR_STATE=8192 };
static uint64_t g_obj=128, g_clone=5000, g_base=0;
static int rd(uint64_t a, void *p, size_t n) {
    if (a>=sizeof m || n>sizeof m-a) return -1;
    memcpy(p,m+a,n); return 0;
}
static int wr(uint64_t a, void *p, size_t n) {
    assert(a+n<=sizeof m); memcpy(m+a,p,n); return 0;
}
static void put(uint64_t a,uint64_t v) { wr(a,&v,8); }
static uint64_t rq(uint64_t a){ uint64_t x=0; rd(a,&x,8); return x; }
static uint32_t rdw(uint64_t a){ return rq(a); }
#define wave_log(...) ((void)0)
''' + game[game.index('static uint64_t last_key'):game.index('int game_native_route')] +
    adapter[adapter.index('static uint32_t nr_target'):adapter.index('static int native_add')] + r'''
int main(void) {
    put(OBJ_RVA,g_obj); put(g_clone+ST_ASSET,nr_asset); put(nr_asset+8,NR_HASH);
    assert(game_native_compatible());
    compatible=0; assert(!game_native_compatible()); compatible=1;
    put(OBJ_RVA,1); assert(!game_native_compatible()); put(OBJ_RVA,g_obj);
    put(RVA_PED,1024); put(1024+32,2048); put(2048+96,7);
    put(g_obj+O_MAPN,1); put(g_obj+O_MAPB,3000);
    put(3000,0x0707); put(3016,135); put(3024,4000);
    put(4000+E_ST,g_clone); put(4000+E_ON,1);
    assert(!player_radio_matches(g_clone));
    put(3032,7); put(3040,4500); put(4500+E_ST,g_clone);
    assert(!player_radio_matches(g_clone));
    put(4500+E_ON,1); assert(player_radio_matches(g_clone));
    put(1024+32,0); assert(game_previous_radio());
    put(3040,4000); assert(!game_previous_radio());
    put(3040,4500); assert(!game_previous_radio());
    put(1024+32,2048); assert(player_radio_matches(g_clone));
    put(4500+E_ON,0); assert(!game_previous_radio());
    put(4500+E_ON,1); assert(!game_previous_radio());
    assert(player_radio_matches(g_clone));
    put(4500+E_ST,999); assert(!game_previous_radio()); assert(!player_radio_matches(g_clone));
    put(g_obj+O_COUNT,2); put(g_obj+O_LIST,g_clone); put(g_obj+O_LIST+8,6000);
    put(g_clone+8,52); put(6008,52);
    assert(!native_select(1) && !native_select(1));
    put(6008,23); assert(!native_select(0));
    assert(!native_select(1) && native_select(1)==1 && nr_target==52);
    put(g_clone+8,27);
    assert(!native_select(1) && nr_target==65535);
    assert(native_select(1)==1 && nr_target==27);
    put(g_clone+8,65535);
    assert(!native_select(1) && nr_target==65535);
    put(g_clone+8,0); assert(!native_select(1) && !native_select(1));
}
''')
    for test in (src,root/'scripts/check-native.c'):
        subprocess.run(['cc','-fsanitize=address,undefined','-no-pie',test,'-o',exe],check=True)
        subprocess.run([exe],check=True,timeout=5)
    print('PASS: player vehicle, nearby radio, disabled source, duplicate and changing sound IDs')
