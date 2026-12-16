/* Native radio adapter for PPSA38500 01.002.001.
   Wave-player/ring layout follows VI-Patch radioinject (ZiZc3, lowbit).
   Included by game.c to share its serialized and physical memory access. */
#include "native_cave.h"
#include "wave_log.h"
#define NR_STATE 0xE7C6E00u
#define NR_CAVE 0x8F6B9A0u
#define NR_VTABLE 0xA395598u
#define NR_ORIGINAL 0x6049F0u
#define NR_HASH 0xFD094486u
#define NR_MAGIC 0x44415249u
#define NR_FRAMES 65536u
struct native_state {
    uint64_t mallocfn, ring;
    uint32_t write, read, target, clock;
    float gain;
    uint32_t have, lock, magic, calls, hits, under, allocs, flush, seen, frames, channels;
};
_Static_assert(sizeof(struct native_state) == 0x50, "native ABI");
static int nr_installed;
static uint64_t nr_ring, nr_asset;
static uint32_t nr_write, nr_flags, nr_order, nr_fx, nr_last_read;
static double nr_log_at;
static double now_native(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static float nr_gain = 1.0f / 32768;
static int nr_paused;
static int nr_station_owned;
static long nr_queued = -1;
static uint32_t nr_target=0xffff;
/* Only recheck the full station list on a route change. */
static int unique_station_sound(uint16_t sound) {
    uint64_t stations[256];
    uint32_t count=rdw(g_obj+O_COUNT);
    if (!count || count>256 || rd(g_obj+O_LIST,stations,count*sizeof *stations)) return 0;
    int found=0;
    for (unsigned i=0;i<count;i++) {
        if (!stations[i]) continue;
        if (stations[i]==g_clone) { found=1; continue; }
        uint16_t other;
        if (rd(stations[i]+8,&other,2) || other==sound) return 0;
    }
    return found;
}
static int native_select(int enabled) {
    uint16_t id=0xffff;
    if (enabled && rd(g_clone+8,&id,sizeof id)) id=0xffff;
    static uint16_t previous=0xffff, refused=0xffff;
    if (!id) id=0xffff;
    if (previous != id) {
        previous=id;
        refused=0xffff;
        id=0xffff;
    }
    if (id!=0xffff && nr_target!=id) {
        if (id==refused) return 0;
        if (!unique_station_sound(id)) {
            wave_log(WL_WARN,"native route refused: sound %u ambiguous or station table incomplete",id);
            refused=id;
            id=0xffff;
        }
    }
    if (nr_target!=id) {
        uint32_t desired=id;
        if (wr(g_base+NR_STATE+0x18,&desired,sizeof desired)) return -1;
        nr_target=desired;
        wave_log(WL_INFO,"native route active=%d sound=%u",id!=0xffff,id);
    }
    return id!=0xffff;
}
int game_native_compatible(void) {
    return nr_installed && radio_compatible() && rq(g_base + OBJ_RVA)==g_obj &&
           rq(g_clone + ST_ASSET)==nr_asset && rdw(nr_asset+8)==NR_HASH;
}
static int native_add(void) {
    uint64_t slot = 0;
    if (!radio_compatible()) return -2;
    if (!g_cr3 || !g_dmap) { L("native: memory access was not initialized"); return -2; }
    if (prw(g_base + NR_VTABLE, &slot, 8, 0)) {
        L("native: vtable READ FAILED address=%llx", (unsigned long long)(g_base + NR_VTABLE)); return -2;
    }
    if (slot != g_base + NR_ORIGINAL) {
        L("native: vtable mismatch actual=%llx expected=%llx; install refused", (unsigned long long)slot, (unsigned long long)(g_base + NR_ORIGINAL)); return -2;
    }
    L("native: original mixer vtable verified");
    g_obj = rq(g_base + OBJ_RVA);
    uint32_t count = g_obj ? rdw(g_obj + O_COUNT) : 0;
    uint32_t wheel = g_obj ? rdw(g_obj + O_WHEEL) : 0;
    if (count < 141 || count > 255 || (wheel != 22 && wheel != 23)) return -1;
    uint64_t list[256];
    if (rd(g_obj + O_LIST, list, count * 8)) return -1;
    uint64_t station = 0, asset = 0; uint32_t max_order = 0;
    for (unsigned i = 0; i < count; i++) {
        uint64_t a = list[i] ? rq(list[i] + ST_ASSET) : 0;
        if (!a) continue;
        uint32_t hash = rdw(a + 8), order = rdw(a + 12);
        if (hash == NR_HASH) { station = list[i]; asset = a; }
        else if (i < wheel && order < 1000000 && order > max_order) max_order = order;
    }
    if (!station) return -1;
    if (rd(asset + 1, &nr_flags, 4) || rd(asset + 12, &nr_order, 4) || rd(asset + 0x2c, &nr_fx, 4)) return -1;
    uint32_t flags = nr_flags & ~0x30u, order = max_order + 1000, nofx = 0xffffffff;
    nr_asset = asset; nr_station_owned = 1; g_clone = station;
    if (wr(asset + 1, &flags, 4) || wr(asset + 12, &order, 4)) return -2;
    if (nr_fx == 0x0020283c && wr(asset + 0x2c, &nofx, 4)) return -2;
    uint8_t changed = 1;
    if (wr(g_obj + O_CHANGE, &changed, 1)) return -2;
    wave_log(WL_INFO, "native hidden station unlocked sound_id=%u", rdw(station + 8));
    return 0;
}
static int native_install(void) {
    uint8_t current[sizeof native_cave];
    if (!radio_compatible() || !nr_station_owned || prw(g_base + NR_CAVE, current, sizeof current, 0)) { L("native: code area read failed"); return -1; }
    for (unsigned i = 0; i < sizeof current; i++) if (current[i]) { L("native: code area occupied offset=%u byte=%02x; refusing install", i, current[i]); return -1; }
    uint8_t state_bytes[0x60];
    if (prw(g_base + NR_STATE, state_bytes, sizeof state_bytes, 0)) { L("native: ring state read failed"); return -1; }
    for (unsigned i = 0; i < sizeof state_bytes; i++) if (state_bytes[i]) { L("native: state occupied offset=%u byte=%02x; clean game restart required", i, state_bytes[i]); return -1; }
    uint32_t handle = 0; intptr_t allocator = 0;
    const char *libs[] = {"libSceLibcInternal.sprx", "libc.prx", "libSceLibcInternal.prx"};
    for (unsigned i = 0; i < 3 && !allocator; i++)
        if (!kernel_dynlib_handle(g_pid, libs[i], &handle) && handle) allocator = kernel_dynlib_dlsym(g_pid, handle, "malloc");
    if (!allocator) { L("native: game malloc unavailable"); return -1; }
    struct native_state state = {0}; state.mallocfn = allocator; state.target = 0xffff; state.gain = 1.0f / 32768; state.magic = NR_MAGIC;
    if (prw(g_base + NR_CAVE, (void *)native_cave, sizeof native_cave, 1) ||
        prw(g_base + NR_CAVE, current, sizeof current, 0) || memcmp(current, native_cave, sizeof current) ||
        prw(g_base + NR_STATE, &state, sizeof state, 1)) return -1;
    uint64_t slot = 0, hook = g_base + NR_CAVE;
    if (prw(g_base + NR_VTABLE, &slot, 8, 0) || slot != g_base + NR_ORIGINAL) return -1;
    nr_installed = 1; /* cleanup also covers a failed verification of the write */
    if (prw(g_base + NR_VTABLE, &hook, 8, 1) || prw(g_base + NR_VTABLE, &slot, 8, 0) || slot != hook) return -1;
    /* No additional wheel text changes in the audio preview. */
    wave_log(WL_INFO, "native mixer installed target=%u; waiting for game ring", state.target);
    return 0;
}
static void native_cleanup(void) {
    if (nr_installed && game_alive()) {
        uint64_t slot = 0, original = g_base + NR_ORIGINAL;
        if (!prw(g_base + NR_VTABLE, &slot, 8, 0) && slot == g_base + NR_CAVE) prw(g_base + NR_VTABLE, &original, 8, 1);
        /* Code/state remain mapped until restart; an in-flight mixer call may still reference them. */
    }
    if (nr_station_owned && game_alive() && rq(g_clone+ST_ASSET)==nr_asset) {
        wr(nr_asset + 1, &nr_flags, 4); wr(nr_asset + 12, &nr_order, 4); wr(nr_asset + 0x2c, &nr_fx, 4);
        uint8_t changed = 1; wr(g_obj + O_CHANGE, &changed, 1);
    }
    nr_installed = nr_station_owned = 0;
}
long game_native_fill(void) {
    struct native_state s;
    if (!nr_installed || rd(g_base + NR_STATE, &s, sizeof s) || s.magic != NR_MAGIC) return -1;
    if (nr_target==0xffff) return -1;
    if (!s.ring) { if (now_native() - nr_log_at >= 10) { nr_log_at = now_native(); wave_log(WL_WARN, "native waiting for allocation calls=%u allocs=%u", s.calls, s.allocs); } return -1; }
    if (s.ring != nr_ring) { nr_ring = s.ring; nr_write = s.read; wr(g_base + NR_STATE + 0x10, &nr_write, 4); }
    uint32_t queued = nr_write - s.read;
    if (queued > NR_FRAMES) { nr_write = s.read; wr(g_base + NR_STATE + 0x10, &nr_write, 4); queued = 0; }
    if (now_native() - nr_log_at >= 10) {
        nr_log_at = now_native();
        wave_log(WL_INFO, "native ring queued=%u consumed=%u calls=%u hits=%u under=%u channels=%u", queued, s.read - nr_last_read, s.calls, s.hits, s.under, s.channels);
        nr_last_read = s.read;
    }
    nr_queued = queued;
    return queued;
}
void game_native_packet(unsigned type, const void *data, unsigned bytes) {
    if (!nr_installed) return;
    if (type == 5 && bytes == 4) { nr_gain = *(const uint32_t *)data / 100.0f / 32768; float gain = nr_paused ? 0 : nr_gain; wr(g_base + NR_STATE + 0x20, &gain, 4); }
    if (type == 6 || type == 7) { nr_paused = type == 6; float gain = nr_paused ? 0 : nr_gain; wr(g_base + NR_STATE + 0x20, &gain, 4); }
    if (type == 8) { uint32_t flush = rdw(g_base + NR_STATE + 0x40) + 1; wr(g_base + NR_STATE + 0x40, &flush, 4); }
    if (type != 2 || nr_target==0xffff || !nr_ring || bytes % 4) return;
    unsigned frames = bytes / 4;
    /* Single producer: the consumer only reduces occupancy since the last fill check. */
    if (nr_queued < 0 || (unsigned long)nr_queued + frames > NR_FRAMES) return;
    const uint8_t *p = data;
    while (frames) {
        unsigned at = nr_write & (NR_FRAMES - 1), n = NR_FRAMES - at; if (n > frames) n = frames;
        if (wr(nr_ring + 0xc00 + (uint64_t)at * 4, p, n * 4)) { wave_log(WL_ERROR, "native ring write failed"); return; }
        nr_write += n; p += n * 4; frames -= n;
    }
    if (!wr(g_base + NR_STATE + 0x10, &nr_write, 4)) nr_queued += bytes / 4;
}
