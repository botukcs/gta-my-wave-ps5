// GTA6-FM speaker service — injected into SceShellUI (which has the audio-out budget payloads lack).
//
//   player  -> 127.0.0.1:9130  "MW01" packets (below)
//   service -> 127.0.0.1:9137  log lines (ShellUI can't write files; the player saves them)
//
// Packet: "MW01" + u8 type + u8 flags + u16 reserved + u32 seq + payload
//   1 BEGIN   open the TV output
//   2 PCM     payload = int16 stereo interleaved, 48 kHz
//   3 END     play what is buffered, then close
//   4 PING    reply "PONG <frames buffered> <state> <volume> <born_ms>"   state: 0 idle, 1 playing, 2 paused
//   5 VOLUME  payload u32 0..100 (applied here)
//   6 PAUSE   7 RESUME   8 FLUSH (drop the buffer: skip track)
//   9 QUIT    seq = sender's birth time; a newer copy takes over (injected code can't be unloaded)
#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ps5/kernel.h>
#include "shellui_inject.h"
#include "shellui_overlay.h"

#define VR_PORT     9130
#define VR_LOG_PORT 9137
#define GRAIN       256                    // frames per sceAudioOutOutput (5.3 ms)
#define RING_FRAMES (48000 * 4)            // 4 s stereo

struct vr_hdr {
    char magic[4];
    uint8_t type, flags;
    uint16_t reserved;
    uint32_t seq;
};

static int g_log_sock = -1;
static struct sockaddr_in g_log_addr;
static void L(const char *fmt, ...) {
    if (g_log_sock < 0) return;
    char buf[512];
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int n = snprintf(buf, sizeof buf, "[vr-svc %ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
    va_list a;
    va_start(a, fmt);
    n += vsnprintf(buf + n, sizeof buf - n - 1, fmt, a);
    va_end(a);
    if (n > (int)sizeof buf - 1) n = sizeof buf - 1;
    buf[n++] = '\n';
    sendto(g_log_sock, buf, n, 0, (struct sockaddr *)&g_log_addr, sizeof g_log_addr);
}

static void *sprx_sym(const char *lib, const char *fn) {
    void *h = dlopen(lib, RTLD_LAZY | RTLD_NOLOAD);
    if (!h) h = dlopen(lib, RTLD_LAZY);
    if (!h) { L("dlopen %s failed", lib); return NULL; }
    void *p = dlsym(h, fn);
    if (!p) L("missing %s::%s", lib, fn);
    return p;
}

static int (*ao_open)(int, int, int, uint32_t, uint32_t, uint32_t);
static int (*ao_output)(int, const void *);
static int (*ao_close)(int);
static int (*ao_set_volume)(int, int, int *);
static int (*ao_attach)(int, pid_t);
static int (*usr_get_initial)(int *);
static int (*usr_init)(const void *);

static int16_t *g_ring;                        // RING_FRAMES * 2 samples
static uint32_t g_wr, g_rd;           // frame counters (mod RING_FRAMES)
static atomic_int g_playing, g_end, g_paused, g_quit;
static int g_out_errs;
static atomic_uint g_flush_id;
static volatile uint32_t g_data, g_silence;
static volatile pid_t g_game_pid;

static int      g_sui_mode;        // 1 = ShellUI injection active
static pid_t    g_sui_pid;         // SceShellUI PID
static intptr_t g_sui_ring_addr;   // ring buffer address in ShellUI
static intptr_t g_sui_overlay_addr;
static uint32_t g_overlay_hb;      // heartbeat counter for overlay timeout
static atomic_int g_volume = 70;
static uint32_t g_born;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_kmx = PTHREAD_MUTEX_INITIALIZER;  /* serializes kernel_proc_copy* */

static uint32_t queued_locked(void) { return (g_wr + RING_FRAMES - g_rd) % RING_FRAMES; }
static uint32_t ring_count(void) {
    pthread_mutex_lock(&g_mx);
    uint32_t frames = queued_locked();
    pthread_mutex_unlock(&g_mx);
    return frames;
}
static void ring_flush(void) {
    pthread_mutex_lock(&g_mx);
    g_rd = g_wr;
    atomic_fetch_add(&g_flush_id, 1);
    pthread_mutex_unlock(&g_mx);
}
static uint32_t ring_take(int16_t *out, int vol, unsigned *id) {
    pthread_mutex_lock(&g_mx);
    uint32_t have = g_paused ? 0 : queued_locked();
    *id = atomic_load(&g_flush_id);
    if (have >= GRAIN) {
        for (int i = 0; i < GRAIN; i++) {
            out[2 * i] = (int16_t)(g_ring[2 * g_rd] * vol / 100);
            out[2 * i + 1] = (int16_t)(g_ring[2 * g_rd + 1] * vol / 100);
            g_rd = (g_rd + 1) % RING_FRAMES;
        }
    }
    pthread_mutex_unlock(&g_mx);
    return have;
}
static void ring_put(const int16_t *s, int frames) {
    pthread_mutex_lock(&g_mx);
    for (int i = 0; i < frames; i++) {
        uint32_t next = (g_wr + 1) % RING_FRAMES;
        if (next == g_rd) break;               // full: drop (the player paces itself on PONG)
        g_ring[2 * g_wr] = s[2 * i];
        g_ring[2 * g_wr + 1] = s[2 * i + 1];
        g_wr = next;
    }
    pthread_mutex_unlock(&g_mx);
}
static double mono_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}


// Write one grain of PCM to the ShellUI ring buffer via kernel_proc_copyin
static int sui_write_grain(const int16_t *pcm) {
    uint32_t wr, rd;
    intptr_t base = g_sui_ring_addr;
    pthread_mutex_lock(&g_kmx);
    if (kernel_proc_copyout(g_sui_pid, base, &wr, 4) ||
        kernel_proc_copyout(g_sui_pid, base + 4, &rd, 4) ||
        wr >= SUI_RING_SLOTS || rd >= SUI_RING_SLOTS) {
        pthread_mutex_unlock(&g_kmx);
        return -2;
    }
    // Leave the large queue in the service where a station change can flush it.
    if ((wr + SUI_RING_SLOTS - rd) % SUI_RING_SLOTS >= 6) {
        pthread_mutex_unlock(&g_kmx);
        return -1;
    }
    uint32_t next = (wr + 1) % SUI_RING_SLOTS;
    intptr_t pcm_off = base + 32 + (intptr_t)wr * SUI_RING_SAMPLES * 2;
    int error = kernel_proc_copyin(g_sui_pid, pcm, pcm_off, SUI_GRAIN * 2 * sizeof(int16_t)) ||
                kernel_proc_copyin(g_sui_pid, &next, base, 4);
    pthread_mutex_unlock(&g_kmx);
    return error ? -2 : 0;
}

// Pause the producer only. ShellUI drains at most six grains, then sleeps.
static void *player(void *arg) {
    (void)arg;
    int tv = -1;
    static int16_t out[GRAIN * 2];
    for (;;) {
        if (g_quit) {
            if (g_sui_mode) {
                int one = 1;
                pthread_mutex_lock(&g_kmx);
                kernel_proc_copyin(g_sui_pid, &one, g_sui_ring_addr + 8, 4);
                pthread_mutex_unlock(&g_kmx);
            } else if (tv >= 0) ao_close(tv);
            return NULL;
        }
        if (!g_playing) {
            if (tv >= 0) { ao_close(tv); tv = -1; L("TV output closed"); }
            usleep(5000);
            continue;
        }
        if (!g_sui_mode && tv < 0) {
            tv = ao_open(0xFF, 0, 0, GRAIN, 48000, 1);
            L("open MAIN uid=0xFF -> %#x", tv);
            if (tv < 0) { L("ao_open failed, trying ShellUI mode"); g_playing = 0; continue; }
            if (ao_set_volume) {
                int vols[8] = {0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF};
                ao_set_volume(tv, 3, vols);
            }
        }
        unsigned id;
        int vol = g_volume;
        uint32_t have = ring_take(out, vol, &id);
        if (g_paused || have < GRAIN) {
            if (g_end) {
                pthread_mutex_lock(&g_mx);
                g_playing = 0;
                g_end = 0;
                pthread_mutex_unlock(&g_mx);
                if (!g_sui_mode && tv >= 0) ao_output(tv, NULL);
                continue;
            }
            if (!g_sui_mode) {
                memset(out, 0, sizeof out);
                ao_output(tv, out);
            } else {
                usleep(g_paused ? 10000 : 2000);
            }
            g_silence++;
            continue;
        }
        g_data++;
        if (g_data <= 3 || (g_data % 10000) == 0) {
            L("pcm out: grain %u, have %u, peak %d, vol %d, data_total %u, silence %u",
              GRAIN, have, (int)out[0], vol, g_data, g_silence);
            if (g_sui_mode) {
                uint32_t wr, rd, ok, err;
                intptr_t base = g_sui_ring_addr;
                pthread_mutex_lock(&g_kmx);
                kernel_proc_copyout(g_sui_pid, base + 0, &wr, 4);
                kernel_proc_copyout(g_sui_pid, base + 4, &rd, 4);
                kernel_proc_copyout(g_sui_pid, base + 24, &ok, 4);
                kernel_proc_copyout(g_sui_pid, base + 28, &err, 4);
                pthread_mutex_unlock(&g_kmx);
                L("ring: wr=%u rd=%u fill=%u out_ok=%u out_err=%u",
                  wr, rd, (wr - rd + SUI_RING_SLOTS) % SUI_RING_SLOTS, ok, err);
            }
        }
        if (g_sui_mode) {
            while (!g_quit && g_playing && !g_paused && id == atomic_load(&g_flush_id)) {
                int status = sui_write_grain(out);
                if (!status) break;
                if (status == -2) { L("ShellUI ring unavailable"); g_quit = 1; break; }
                usleep(2000);
            }
        } else if (!g_paused && id == atomic_load(&g_flush_id)) {
            int orc = ao_output(tv, out);
            if (g_out_errs < 5 && orc < 0) { L("ao_output ERR %#x", orc); g_out_errs++; }
        }
    }
    return NULL;
}

int main(void) {
    g_log_sock = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&g_log_addr, 0, sizeof g_log_addr);
    g_log_addr.sin_family = AF_INET;
    g_log_addr.sin_port = htons(VR_LOG_PORT);
    g_log_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    L("GTA6-FM service starting (pid %d)", (int)getpid());
    { FILE *pf = fopen("/data/gta6-fm/svc.pid", "w");
      if (pf) { fprintf(pf, "%d\n", (int)getpid()); fclose(pf); } }

    usleep(500 * 1000);
    int (*ao_init)(void) = sprx_sym("libSceAudioOut.sprx", "sceAudioOutInit");
    ao_open = sprx_sym("libSceAudioOut.sprx", "sceAudioOutOpen");
    ao_output = sprx_sym("libSceAudioOut.sprx", "sceAudioOutOutput");
    ao_close = sprx_sym("libSceAudioOut.sprx", "sceAudioOutClose");
    ao_set_volume = sprx_sym("libSceAudioOut.sprx", "sceAudioOutSetVolume");
    ao_attach = sprx_sym("libSceAudioOut.sprx", "sceAudioOutAttachToApplicationByPid");
    usr_get_initial = sprx_sym("libSceUserService.sprx", "sceUserServiceGetInitialUser");
    usr_init = sprx_sym("libSceUserService.sprx", "sceUserServiceInitialize");
    if (!ao_open || !ao_output || !ao_close) { L("audio out symbols missing"); return 1; }

    // Reserve the port before starting any audio or overlay workers.
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in me = {0};
    me.sin_family = AF_INET;
    me.sin_port = htons(VR_PORT);
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s < 0 || bind(s, (struct sockaddr *)&me, sizeof me)) {
        L("speaker port unavailable");
        if (s >= 0) close(s);
        return 1;
    }
    g_born = (uint32_t)(mono_now() * 1000);
    g_ring = calloc(RING_FRAMES * 2, sizeof(int16_t));
    if (!g_ring) { L("audio buffer allocation failed"); close(s); return 1; }

    // Try ShellUI injection first (audio actually routes to speakers from ShellUI)
    int sir = sui_inject(&g_sui_pid, &g_sui_ring_addr, &g_sui_overlay_addr,
                         (void (*)(const char *, ...))L);
    if (sir > 0) {
        g_sui_mode = 1;
        L("ShellUI injection OK: pid %d, ring at %#lx", (int)g_sui_pid, (unsigned long)g_sui_ring_addr);
        usleep(500000); // let stub init audio
        int32_t handle = 0;
        uint32_t ok = 0, err = 0;
        kernel_proc_copyout(g_sui_pid, g_sui_ring_addr + 20, &handle, 4);
        kernel_proc_copyout(g_sui_pid, g_sui_ring_addr + 24, &ok, 4);
        kernel_proc_copyout(g_sui_pid, g_sui_ring_addr + 28, &err, 4);
        L("stub status: handle=%d out_ok=%u out_err=%u", handle, ok, err);
        // The overlay waits for the game scene independently of audio startup.
        L("overlay present=%d", g_sui_overlay_addr != 0);
    } else {
        L("ShellUI injection failed (%d), falling back to local audio", sir);
        if (usr_init) { int r = usr_init(NULL); L("sceUserServiceInitialize -> %d", r); }
        if (ao_init) { int r = ao_init(); L("sceAudioOutInit -> %d", r); }
    }
    L("mode: %s", g_sui_mode ? "ShellUI" : "local (audio may not route)");

    int big = 4 * 1024 * 1024;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    struct timeval tv = {.tv_sec = 1, .tv_usec = 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    pthread_t th;
    int started = !pthread_create(&th, NULL, player, NULL);
    if (!started) { L("audio thread unavailable"); g_quit = 1; }

    _Alignas(4) static uint8_t buf[65536];
    uint32_t rx_total = 0, rx_pcm = 0, rx_ping = 0, hb_tick = 0;
    for (;;) {
        if (g_quit) {
            close(s);
            L("socket closed, waiting for player thread");
            if (g_sui_mode && g_sui_overlay_addr) {
                int one = 1;
                pthread_mutex_lock(&g_kmx);
                kernel_proc_copyin(g_sui_pid, &one,
                    g_sui_overlay_addr + (intptr_t)__builtin_offsetof(struct overlay_args, quit), 4);
                pthread_mutex_unlock(&g_kmx);
                L("signaled overlay quit");
            }
            if (started) pthread_join(th, NULL);
            else if (g_sui_mode) {
                int one = 1;
                kernel_proc_copyin(g_sui_pid, &one, g_sui_ring_addr + 8, 4);
            }
            free(g_ring);
            L("service stopped");
            close(g_log_sock);
            return started ? 0 : 1;
        }
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        ssize_t n = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        hb_tick++;
        if ((hb_tick % 500) == 0)
            L("heartbeat: rx=%u pcm=%u ping=%u playing=%d paused=%d ring=%u",
              rx_total, rx_pcm, rx_ping, g_playing, g_paused, ring_count());
        if (n < (ssize_t)sizeof(struct vr_hdr)) continue;
        rx_total++;
        struct vr_hdr *h = (struct vr_hdr *)buf;
        if (memcmp(h->magic, "MW01", 4)) continue;
        switch (h->type) {
        case 1:  // BEGIN (seq = game pid if nonzero)
            if (h->seq) g_game_pid = (pid_t)h->seq;
            pthread_mutex_lock(&g_mx);
            if (!g_playing) g_rd = g_wr = 0;
            g_end = 0;
            g_paused = 0;
            g_playing = 1;
            pthread_mutex_unlock(&g_mx);
            L("BEGIN (game pid %d)", (int)g_game_pid);
            break;
        case 2:  // PCM stereo
            ring_put((const int16_t *)(buf + sizeof *h), (int)((n - (ssize_t)sizeof *h) / 4));
            rx_pcm++;
            break;
        case 3:  // END
            g_end = 1;
            L("END (buffered %.2f s)", ring_count() / 48000.0);
            break;
        case 4: {  // PING
            char r[64];
            int m = snprintf(r, sizeof r, "PONG %u %d %d %u", ring_count(), g_playing ? (g_paused ? 2 : 1) : 0, g_volume, g_born);
            sendto(s, r, m, 0, (struct sockaddr *)&from, fl);
            rx_ping++;
            break;
        }
        case 5:  // VOLUME
            if (n >= (ssize_t)sizeof *h + 4) {
                uint32_t v;
                memcpy(&v, buf + sizeof *h, 4);
                g_volume = v > 100 ? 100 : (int)v;
                L("volume %d", g_volume);
            }
            break;
        case 6: g_paused = 1; ring_flush(); L("PAUSE"); break;
        case 7: g_paused = 0; L("RESUME"); break;
        case 8:  // FLUSH
            ring_flush();
            L("FLUSH");
            break;
        case 9:  // QUIT
            L("QUIT received");
            g_quit = 1;
            break;
        case 10:
            if (g_sui_mode && g_sui_overlay_addr && n >= (ssize_t)sizeof *h + 64) {
                pthread_mutex_lock(&g_kmx);
                kernel_proc_copyin(g_sui_pid, buf + sizeof *h,
                    g_sui_overlay_addr + (intptr_t)__builtin_offsetof(struct overlay_args, text), 64);
                g_overlay_hb++;
                kernel_proc_copyin(g_sui_pid, &g_overlay_hb,
                    g_sui_overlay_addr + (intptr_t)__builtin_offsetof(struct overlay_args, heartbeat), 4);
                pthread_mutex_unlock(&g_kmx);
            }
            break;
        case 11:
            if (g_sui_mode && g_sui_overlay_addr && n >= (ssize_t)sizeof *h + 4) {
                int32_t vis; memcpy(&vis, buf + sizeof *h, 4);
                pthread_mutex_lock(&g_kmx);
                kernel_proc_copyin(g_sui_pid, &vis,
                    g_sui_overlay_addr + (intptr_t)__builtin_offsetof(struct overlay_args, menu_visible), 4);
                if (n > (ssize_t)sizeof *h + 4) {
                    size_t tlen = (size_t)(n - (ssize_t)sizeof *h - 4);
                    if (tlen > 511) tlen = 511;
                    char tmp[512]; memset(tmp, 0, sizeof tmp);
                    memcpy(tmp, buf + sizeof *h + 4, tlen);
                    kernel_proc_copyin(g_sui_pid, tmp,
                        g_sui_overlay_addr + (intptr_t)__builtin_offsetof(struct overlay_args, menu_text), 512);
                }
                g_overlay_hb++;
                kernel_proc_copyin(g_sui_pid, &g_overlay_hb,
                    g_sui_overlay_addr + (intptr_t)__builtin_offsetof(struct overlay_args, heartbeat), 4);
                pthread_mutex_unlock(&g_kmx);
            }
            break;
        }
    }
    return 0;
}
