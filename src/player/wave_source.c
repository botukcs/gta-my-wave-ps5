/* Local HTTP radio source. The client owns playback and station selection. */
#include "wave.h"
#include "wave_log.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include "game.h"
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { source_port = 9130, meta_interval = 4096 };
static char title[256];
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* Keep the one-second liveness check off the per-block hot path. */
static int source_stopped(void) {
    static double next_check;
    double t = now();
    if (t < next_check) return 0;
    next_check = t + 1;
    return !game_alive();
}

static int transmit(int fd, const void *buf, size_t size, int audio) {
    const char *p = buf;
    double deadline = now() + 10;
    while (size) {
        if (audio && (!wave_source_valid() || source_stopped())) return 0;
        ssize_t sent = send(fd, p, size, 0);
        if (sent < 0 && errno == EINTR) continue;
        /* When paused, the client can leave its TCP window closed. */
        if (audio && now() < deadline && sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (sent <= 0) return 0;
        p += sent;
        size -= (size_t)sent;
    }
    return 1;
}

static void reply(int fd, const char *status) {
    char header[160];
    int len = snprintf(header, sizeof header,
        "HTTP/1.0 %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status);
    transmit(fd, header, (size_t)len, 0);
}

static int send_track(int fd, FILE *file, int icy, int first, size_t *remaining) {
    char label[sizeof title];
    snprintf(label, sizeof label, "%s", *title ? title : "My Wave");
    for (char *p = label; *p; ++p) {
        if ((unsigned char)*p < 32 || *p == 127) *p = ' ';
        if (*p == '\'') *p = '`';
    }
    char header[512];
    int len = snprintf(header, sizeof header,
        "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nCache-Control: no-store\r\n"
        "icy-name: %s\r\n%sConnection: close\r\n\r\n",
        "My Wave", icy ? "icy-metaint: 4096\r\n" : "");
    if (first && !transmit(fd, header, (size_t)len, 1)) return 0;
    unsigned char metadata[289] = {0}; /* Length byte followed by 16-byte blocks. */
    len = snprintf((char *)metadata + 1, sizeof metadata - 1, "StreamTitle='%s';", label);
    metadata[0] = (unsigned char)((len + 15) / 16);
    int started = 0;
    unsigned char block[meta_interval];
    size_t n;
    while ((n = fread(block, 1, *remaining, file)) > 0) {
        if (!transmit(fd, block, n, 1)) return 0;
        if (!started) { wave_set_output(1); wave_started(); started = 1; }
        *remaining -= n;
        if (!*remaining) {
            *remaining = meta_interval;
            if (!icy) continue;
            if (!transmit(fd, metadata, 1u + 16u * metadata[0], 1)) return 0;
            metadata[0] = 0; /* Send the title once per song. */
        }
    }
    return started && !ferror(file);
}

static void serve(int fd) {
    struct timeval timeout = {1, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    char request[4096] = {0};
    size_t used = 0;
    double deadline = now() + 3;
    while (!strstr(request, "\r\n\r\n")) {
        if (used == sizeof request - 1 || now() >= deadline) { reply(fd, "400 Bad Request"); return; }
        ssize_t n = recv(fd, request + used, sizeof request - used - 1, 0);
        if (n <= 0) return;
        if (memchr(request + used, 0, (size_t)n)) { reply(fd, "400 Bad Request"); return; }
        used += (size_t)n;
        request[used] = 0;
    }
    char *end = strstr(request, "\r\n");
    *end = 0;
    if (strcmp(request, "GET /wave.mp3 HTTP/1.0") && strcmp(request, "GET /wave.mp3 HTTP/1.1")) {
        reply(fd, "404 Not Found");
        return;
    }
    int icy = 0;
    for (char *line = end + 2; (end = strstr(line, "\r\n")) && line != end; line = end + 2) {
        *end = 0;
        if (!strncasecmp(line, "Icy-MetaData:", 13)) {
            char *value = line + 13;
            while (*value == ' ' || *value == '\t') ++value;
            icy = !strcmp(value, "1");
        }
    }
    wave_log(WL_INFO, "stream connected icy=%d", icy);
    size_t remaining = meta_interval;
    int first = 1, command;
    while (wave_next(title, sizeof title, source_stopped, &command)) {
        FILE *file = wave_source_valid() ? fopen(wave_source_audio(), "rb") : NULL;
        int ok = file && send_track(fd, file, icy, first, &remaining);
        if (file) { fclose(file); first = 0; }
        wave_set_output(0);
        wave_finished(!ok);
        if (!ok) break;
    }
    if (first) reply(fd, "503 Service Unavailable");
    wave_log(WL_INFO, "stream disconnected");
}

int wave_source_run(void) {
    signal(SIGPIPE, SIG_IGN);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(source_port);
    int reuse = 1;
    if (listener < 0 || setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse) ||
        bind(listener, (struct sockaddr *)&address, sizeof address) || listen(listener, 4)) {
        wave_log(WL_ERROR, "stream bind failed errno=%d", errno);
        if (listener >= 0) close(listener);
        return 1;
    }
    wave_log(WL_INFO, "stream listening loopback port=%d", source_port);
    for (;;) {
        struct pollfd ready = { .fd = listener, .events = POLLIN };
        int n = poll(&ready, 1, 1000);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || (ready.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            close(listener);
            return 1;
        }
        if (!game_alive()) {
            close(listener);
            return 0;
        }
        if (!n) continue;
        int fd = accept(listener, NULL, NULL);
        if (fd < 0) { if (errno == EINTR) continue; usleep(100000); continue; }
        serve(fd);
        close(fd);
    }
}
