#include "wave_log.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>

#define LINES 64
#define WIDTH 320
#define LIMIT (512 * 1024)
static pthread_mutex_t log_mx = PTHREAD_MUTEX_INITIALIZER;
static FILE *file;
static char log_path[512], previous[512], ring[LINES][WIDTH];
static unsigned head, count;
static int debug;
static double start;
static double monotonic(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void open_log(void) {
    int fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) { fchmod(fd, 0600); file = fdopen(fd, "a"); if (!file) close(fd); }
}
void wave_log_init(const char *directory) {
    pthread_mutex_lock(&log_mx);
    snprintf(log_path, sizeof log_path, "%s/wave.log", directory);
    snprintf(previous, sizeof previous, "%s/wave.log.1", directory);
    start = monotonic(); count = head = 0; open_log();
    int available = file != NULL, error = errno;
    pthread_mutex_unlock(&log_mx);
    wave_log(WL_INFO, "startup epoch=%lld diagnostics=info", (long long)time(NULL));
    if (!available) wave_log(WL_WARN, "log file unavailable errno=%d; memory ring only", error);
}
/* Call sites pass only fixed messages, IDs, numeric statuses and local errno values.
   Never pass tokens, device codes, headers, response bodies or signed URLs. */
void wave_log(int level, const char *format, ...) {
    static const char *names[] = {"DEBUG", "INFO", "WARN", "ERROR"};
    pthread_mutex_lock(&log_mx);
    if (level < 0 || level > WL_ERROR || (level == WL_DEBUG && !debug)) { pthread_mutex_unlock(&log_mx); return; }
    char text[240], line[WIDTH]; va_list args;
    va_start(args, format); vsnprintf(text, sizeof text, format, args); va_end(args);
    for (char *p = text; *p; p++) if ((unsigned char)*p < 32) *p = ' ';
    snprintf(line, sizeof line, "[%9.3f] %-5s %s\n", monotonic() - start, names[level], text);
    snprintf(ring[head], WIDTH, "%s", line); head = (head + 1) % LINES; if (count < LINES) count++;
    if (file) {
        struct stat st;
        if (!fstat(fileno(file), &st) && st.st_size >= LIMIT) {
            fclose(file); file = NULL; rename(log_path, previous); open_log();
        }
        if (file) { fputs(line, file); fflush(file); }
    }
    pthread_mutex_unlock(&log_mx);
}
void wave_log_debug(int enabled) { pthread_mutex_lock(&log_mx); debug = !!enabled; pthread_mutex_unlock(&log_mx); wave_log(WL_INFO, "debug enabled=%d", !!enabled); }
int wave_log_is_debug(void) { pthread_mutex_lock(&log_mx); int value = debug; pthread_mutex_unlock(&log_mx); return value; }
char *wave_log_snapshot(void) {
    pthread_mutex_lock(&log_mx);
    char *result = calloc(count * WIDTH + 1, 1);
    if (result) { size_t offset = 0; for (unsigned i = 0; i < count; i++) { const char *line = ring[(head + LINES - count + i) % LINES]; size_t n = strlen(line); memcpy(result + offset, line, n); offset += n; } }
    pthread_mutex_unlock(&log_mx); return result;
}
void wave_log_close(void) { wave_log(WL_INFO, "shutdown complete"); pthread_mutex_lock(&log_mx); if (file) fclose(file); file = NULL; pthread_mutex_unlock(&log_mx); }
