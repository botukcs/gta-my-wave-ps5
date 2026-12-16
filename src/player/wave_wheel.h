/* GTA VI 01.002.001. Read-only wheel observations documented in VI-Patch #174.
 * Called only on a fresh R2 press, never in the audio or per-frame loop. */
static int wave_wheel_delegate(uint32_t handle) {
    uint64_t heaps[3];
    if (!(handle >> 31) || rd(g_base + 0xABC28B8, heaps, sizeof heaps)) return 0;
    for (unsigned i = 0; i < 3; i++) {
        uint32_t number;
        if (!heaps[i] || rd(heaps[i]+0x17E8, &number, 4) || number != ((handle >> 28) & 7)) continue;
        struct { uint64_t data; uint32_t count, size; } table;
        unsigned index = (handle >> 4) & 65535;
        uint64_t slot, delegate[4];
        if (rd(heaps[i]+0x15A8+64*(handle & 15), &table, sizeof table) ||
            !table.data || table.size != 8 || index >= table.count ||
            rd(table.data + 8*index, &slot, 8)) return 0;
        slot &= UINT64_MAX >> 8;
        return slot && !rd(slot, delegate, sizeof delegate) &&
            delegate[1] == g_base+0xA2AD150 && !delegate[2] &&
            (uint32_t)delegate[3] == 0x10A92E;
    }
    return 0;
}

static int wave_radio_open(void) {
    uint8_t flags[2];
    struct { uint32_t capacity, used; uint64_t data; } list;
    uint64_t entries[16];
    if (!g_obj || !g_clone || rd(g_base+0xADB71AC, flags, 2) ||
        !(flags[0] & 4) || flags[1] || rd(g_obj+0xD88, &list, sizeof list) ||
        !list.data || !list.used || list.used > 16 || list.used > list.capacity ||
        rd(list.data, entries, 8*list.used)) return 0;
    for (unsigned i = 0; i < list.used; i++) {
        struct { uint64_t type; uint32_t kind, thread, handle, id; } cb;
        if (entries[i] && !rd(entries[i], &cb, sizeof cb) &&
            cb.type == g_base+0xA2EE5A8 && cb.kind == 1 && cb.id &&
            wave_wheel_delegate(cb.handle)) return 1;
    }
    return 0;
}

struct wave_events { uint64_t key; uint32_t cap, used, head, tail; uint64_t data; };
struct wave_selection { uint32_t kind, index; uint64_t list, payload; };

static int wave_highlight(const struct wave_events *q) {
    struct wave_selection history[64];
    uint32_t count;
    if (!q->data || !q->cap || q->cap > 64 || q->head >= q->cap ||
        q->used > q->cap || (q->head+q->used)%q->cap != q->tail ||
        rd(q->data, history, q->cap*sizeof *history) ||
        rd(g_obj+O_WHEEL, &count, 4) || count < 2 || count > 64) return 0;
    /* A tab change invalidates any older selection. Never reuse a cached index. */
    for (unsigned n = 0; n < q->cap; n++) {
        struct wave_selection e = history[(q->tail+q->cap-1-n)%q->cap];
        if (e.kind != 0x984750E7u) continue;
        if ((uint32_t)e.list == 0x77D5B725u) return 0;
        if ((uint32_t)e.list == 0x25F3C684u) {
            uint64_t station;
            return e.index < count && !rd(g_obj+O_LIST+8*e.index, &station, 8) &&
                   station == g_clone;
        }
    }
    return 0;
}

static int wave_custom_highlighted(void) {
    uint64_t manager, buckets;
    uint32_t size;
    if (!wave_radio_open() || rd(g_base+0xE7688E0, &manager, 8) || !manager ||
        rd(manager+0x38, &buckets, 8) || !buckets || rd(manager+0x30, &size, 4)) return 0;
    size &= 0xfffffff;
    for (unsigned b = 0; b < size && b < 64; b++) {
        struct { uint8_t ctrl[16]; struct wave_events queues[16]; } bucket;
        if (rd(buckets + b*sizeof bucket, &bucket, sizeof bucket)) return 0;
        for (unsigned j = 0; j < 16; j++) {
            if (bucket.ctrl[j] < 128 && (uint32_t)bucket.queues[j].key == 0x2C790E9Cu)
                return wave_highlight(&bucket.queues[j]);
        }
    }
    return 0;
}

static uint64_t wheel_ready;
static int wheel_armed;
static int wave_wheel_press(uint32_t held, uint64_t now) {
    if (!(held & 3)) {
        if (!wheel_armed && now >= wheel_ready) wheel_armed = 1;
        return 0;
    }
    int armed = wheel_armed;
    wheel_armed = 0;
    wheel_ready = now + 150;
    return armed && (held == 2 || held == 0x8002) && wave_custom_highlighted();
}
