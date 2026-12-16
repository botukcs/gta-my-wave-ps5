#include "wave.h"
#include "wave_log.h"
#include "wave_assets.h"
#include "../third_party/cJSON.h"
#include <curl/curl.h>
#include <openssl/evp.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <stdatomic.h>
#include <errno.h>
#include <limits.h>

#define API "https://api.music.yandex.net"
#define CLIENT_ID "23cabbbdc6cd418abb4b39c32c41195d"
#define CLIENT_SECRET "53bc75238f0c4d08a118e51fe9203300"
#define TOKEN_FILE WAVE_DIR "/wave-token.json"
#define AUDIO_FILE WAVE_DIR "/wave-current.mp3"

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static char token[4096], refresh[4096];
static char device_code[512];
static time_t device_deadline, poll_after;
static int poll_interval = 5;
static char message[160] = "Войдите в Яндекс Музыку", current_title[256];
static int output_on, output_volume = 35;
static char prepared_title[256]; /* Worker hands this to the player through pthread_join. */
static atomic_int source_mode;
static char vi_title[256];
static unsigned vi_account;
static int vi_folder;
static const char *playing_message = "Воспроизведение «Моей волны»";
void wave_use_source(void) {
    pthread_mutex_lock(&mx);
    playing_message = "Передача трека радиопроигрывателю";
    source_mode = 1;
    pthread_mutex_unlock(&mx);
}
static char session[256], batch[256], track_id[80];
static cJSON *sequence, *history;
static int position, active, server_fd = -1;
static unsigned duration_ms;
unsigned wave_duration_ms(void) { return duration_ms; }
static atomic_int running;
static unsigned generation, session_generation;
static int refresh_needed, auth_invalid;
static pthread_t web_thread;
static double played;
static int progress_step;
static atomic_int fetch_cancel;
int wave_cancelled(void) { return atomic_load(&fetch_cancel); }
void wave_set_volume(int volume) {
    pthread_mutex_lock(&mx);
    output_volume = volume;
    pthread_mutex_unlock(&mx);
}
void wave_set_output(int on) {
    pthread_mutex_lock(&mx);
    output_on = on;
    pthread_mutex_unlock(&mx);
}
static atomic_ulong requests, request_errors, audio_errors;
static int curl_initialized;
static unsigned web_port;
unsigned wave_web_port(void) { return web_port; }
static int valid_token(const char *s) {
    size_t n = strlen(s);
    if (!n || n >= sizeof token) return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 33 || (unsigned char)s[i] > 126) return 0;
    return 1;
}
static int write_all(int fd, const void *data, size_t size) {
    const char *p = data;
    while (size) { ssize_t n = write(fd, p, size); if (n < 0 && errno == EINTR) continue; if (n <= 0) return 0; p += n; size -= n; }
    return 1;
}
static const char *operation(const char *url) {
    if (strstr(url, "/device/code")) return "device-code";
    if (strstr(url, "oauth.yandex.ru/token")) return "oauth-token";
    if (strstr(url, "/feedback")) return "feedback";
    if (strstr(url, "/download-info")) return "download-info";
    if (strstr(url, "/rotor/")) return "rotor";
    return "audio-link";
}
static int cancel_transfer(void *u, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)u; (void)a; (void)b; (void)c; (void)d;
    return atomic_load(&fetch_cancel) || !atomic_load(&running);
}
static int stop_transfer(void *u, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)u; (void)a; (void)b; (void)c; (void)d;
    return !atomic_load(&running);
}
static void cancellable(CURL *c) {
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, cancel_transfer);
}

static const char *str(cJSON *o, const char *k) {
    cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}
static void copy(char *out, size_t n, const char *s) { snprintf(out, n, "%s", s); }
static void note(const char *s) {
    pthread_mutex_lock(&mx);
    if (strcmp(message, playing_message)) copy(message, sizeof message, s);
    pthread_mutex_unlock(&mx);
}
struct memory { char *p; size_t n, limit, capacity; };
static size_t receive(void *p, size_t s, size_t n, void *u) {
    struct memory *m = u;
    if (s && n > SIZE_MAX / s) return 0;
    size_t bytes = s * n;
    if (bytes > m->limit - m->n) return 0;
    size_t needed = m->n + bytes + 1;
    if (needed > m->capacity) {
        size_t capacity = m->capacity ? m->capacity : 8192;
        while (capacity < needed) { if (capacity > (m->limit + 1) / 2) { capacity = m->limit + 1; break; } capacity *= 2; }
        char *next = realloc(m->p, capacity);
        if (!next) return 0;
        m->p = next; m->capacity = capacity;
    }
    memcpy(m->p + m->n, p, bytes); m->n += bytes; m->p[m->n] = 0;
    return bytes;
}
static CURL *setup(const char *url) {
    CURL *c = curl_easy_init();
    if (!c) return NULL;
    struct curl_blob ca = {(void *)wave_ca, sizeof wave_ca - 1, CURL_BLOB_COPY};
    curl_easy_setopt(c, CURLOPT_CAINFO_BLOB, &ca);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_PROXY, "");
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Yandex-Music-API/3.2.3");
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, stop_transfer);
    return c;
}
/* Authorization is attached only to the API host, never to audio or redirects. */
static cJSON *request(const char *url, const char *body, int auth, int form, unsigned expected) {
    CURL *c = setup(url);
    if (!c) return NULL;
    if (expected) {
        pthread_mutex_lock(&mx); int stale = generation != expected; pthread_mutex_unlock(&mx);
        if (stale) { curl_easy_cleanup(c); return NULL; }
    }
    struct memory m = {NULL, 0, 2 * 1024 * 1024, 0};
    struct curl_slist *headers = NULL;
    if ((auth && strcmp(operation(url), "feedback")) || !strcmp(operation(url), "audio-link")) cancellable(c);
    if (auth) {
        char h[4200];
        pthread_mutex_lock(&mx);
        if (generation != expected || !*token) { pthread_mutex_unlock(&mx); curl_easy_cleanup(c); wave_log(WL_DEBUG, "request discarded: account changed"); return NULL; }
        snprintf(h, sizeof h, "Authorization: OAuth %s", token); pthread_mutex_unlock(&mx);
        headers = curl_slist_append(headers, h);
    }
    if (body) {
        headers = curl_slist_append(headers, form ? "Content-Type: application/x-www-form-urlencoded" : "Content-Type: application/json");
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
    }
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &m);
    if (!strcmp(operation(url), "feedback")) curl_easy_setopt(c, CURLOPT_TIMEOUT, 5L);
    CURLcode rc = curl_easy_perform(c);
    long status = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    double seconds = 0; long verify = 0;
    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &seconds); curl_easy_getinfo(c, CURLINFO_SSL_VERIFYRESULT, &verify);
    cJSON *j = rc == CURLE_OK && m.p ? cJSON_Parse(m.p) : NULL;
    int pending = form && status == 400 && (!strcmp(str(j, "error"), "authorization_pending") || !strcmp(str(j, "error"), "slow_down"));
    atomic_fetch_add(&requests, 1);
    int ok = rc == CURLE_OK && status >= 200 && status < 300;
    if (!ok && !pending && rc != CURLE_ABORTED_BY_CALLBACK) atomic_fetch_add(&request_errors, 1);
    wave_log(ok || pending || rc == CURLE_ABORTED_BY_CALLBACK ? WL_DEBUG : WL_WARN, "http op=%s status=%ld curl=%d tls=%ld elapsed_ms=%.0f bytes=%zu", operation(url), status, (int)rc, verify, seconds * 1000, m.n);
    if (auth || expected) {
        pthread_mutex_lock(&mx); int stale = generation != expected; pthread_mutex_unlock(&mx);
        if (stale) { wave_log(WL_DEBUG, "response discarded: account changed"); cJSON_Delete(j); free(m.p); curl_slist_free_all(headers); curl_easy_cleanup(c); return NULL; }
    }
    if (rc == CURLE_ABORTED_BY_CALLBACK) wave_log(WL_DEBUG, "transfer cancelled");
    else if (rc != CURLE_OK) note("Ошибка сети или TLS. Проверьте интернет и часы PS5.");
    else if (status == 401 || status == 403) {
        note("Нет доступа: проверьте вход и подписку Яндекс Музыки.");
        if (auth && status == 401) { pthread_mutex_lock(&mx); if (generation == expected) { refresh_needed = 1; auth_invalid = 1; } pthread_mutex_unlock(&mx); }
    }
    else if (status >= 400 && !(j && *str(j, "error"))) { cJSON_Delete(j); j = NULL; note("Яндекс Музыка вернула ошибку запроса."); }
    if (!ok && !(form && status == 400 && rc == CURLE_OK)) { cJSON_Delete(j); j = NULL; }
    if (ok && !j) { note("Некорректный ответ Яндекс Музыки."); wave_log(WL_WARN, "http invalid_json op=%s", operation(url)); atomic_fetch_add(&request_errors, 1); }
    free(m.p); curl_slist_free_all(headers); curl_easy_cleanup(c);
    return j;
}
static cJSON *api(const char *path, cJSON *body) {
    char url[2048]; snprintf(url, sizeof url, API "%s", path);
    char *data = body ? cJSON_PrintUnformatted(body) : NULL;
    cJSON *root = request(url, data, 1, 0, session_generation);
    free(data);
    if (!root) return NULL;
    cJSON *result = cJSON_DetachItemFromObjectCaseSensitive(root, "result");
    if (!result) { note("Неожиданный ответ API Яндекс Музыки."); wave_log(WL_WARN, "api missing_result op=%s", operation(url)); atomic_fetch_add(&request_errors, 1); }
    cJSON_Delete(root); return result;
}
static int persist(void) { /* mx held */
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "token", token); cJSON_AddStringToObject(j, "refresh", refresh);
    char *data = cJSON_PrintUnformatted(j); cJSON_Delete(j);
    int fd = open(TOKEN_FILE ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int ok = 0;
    if (fd >= 0 && data) {
        size_t n = strlen(data); ok = fchmod(fd, 0600) == 0 && write_all(fd, data, n) && fsync(fd) == 0;
    }
    if (fd >= 0 && close(fd)) ok = 0;
    if (ok) ok = rename(TOKEN_FILE ".tmp", TOKEN_FILE) == 0;
    if (!ok) { wave_log(WL_ERROR, "token persist failed errno=%d", errno); unlink(TOKEN_FILE ".tmp"); }
    free(data); return ok;
}
static int accept_token(cJSON *j, unsigned expected, int conditional) {
    const char *t = str(j, "access_token");
    if (!valid_token(t) || (*str(j, "refresh_token") && !valid_token(str(j, "refresh_token")))) return 0;
    pthread_mutex_lock(&mx);
    if (conditional && generation != expected) { pthread_mutex_unlock(&mx); wave_log(WL_INFO, "refresh discarded: account changed"); return 0; }
    copy(token, sizeof token, t); copy(refresh, sizeof refresh, str(j, "refresh_token")); generation++;
    refresh_needed = auth_invalid = 0;
    current_title[0] = 0;
    int ok = persist();
    copy(message, sizeof message, ok ? "Вход выполнен. Выберите Custom в игровом радио." : "Вход выполнен, но токен не сохранён на диск.");
    pthread_mutex_unlock(&mx);
    if (!conditional) atomic_store(&fetch_cancel, 1);
    wave_log(WL_INFO, "auth accepted persisted=%d refresh=%d", ok, *str(j, "refresh_token") != 0); return 1;
}
struct feedback_job { char path[1024]; char *body; unsigned generation; };
static pthread_mutex_t feedback_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t feedback_ready = PTHREAD_COND_INITIALIZER;
static struct feedback_job feedback_queue[16];
static unsigned feedback_head, feedback_count;
static int feedback_running, feedback_created;
static pthread_t feedback_thread;
static void *feedback_main(void *unused) {
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&feedback_mx);
        while (!feedback_count && feedback_running) pthread_cond_wait(&feedback_ready, &feedback_mx);
        if (!feedback_running) { pthread_mutex_unlock(&feedback_mx); break; }
        struct feedback_job job = feedback_queue[feedback_head];
        feedback_queue[feedback_head].body = NULL;
        feedback_head = (feedback_head + 1) % 16; feedback_count--;
        pthread_mutex_unlock(&feedback_mx);
        cJSON *result = request(job.path, job.body, 1, 0, job.generation);
        cJSON_Delete(result); free(job.body);
    }
    return NULL;
}
static void feedback(const char *type) {
    if (!*session) return;
    char path[512], timestamp[40]; time_t t = time(NULL); struct tm tm;
    gmtime_r(&t, &tm); strftime(timestamp, sizeof timestamp, "%Y-%m-%dT%H:%M:%S.000Z", &tm);
    snprintf(path, sizeof path, "/rotor/session/%s/feedback", session);
    cJSON *j = cJSON_CreateObject(), *event = cJSON_AddObjectToObject(j, "event");
    cJSON_AddStringToObject(event, "type", type); cJSON_AddStringToObject(event, "timestamp", timestamp);
    if (strcmp(type, "radioStarted")) cJSON_AddStringToObject(event, "trackId", track_id);
    if (!strcmp(type, "skip") || !strcmp(type, "trackFinished")) cJSON_AddNumberToObject(event, "totalPlayedSeconds", played);
    cJSON_AddStringToObject(j, "batchId", batch);
    char *data = cJSON_PrintUnformatted(j); cJSON_Delete(j);
    if (!data) return;
    pthread_mutex_lock(&feedback_mx);
    if (feedback_count == 16 || !feedback_running) { pthread_mutex_unlock(&feedback_mx); free(data); wave_log(WL_WARN, "feedback dropped queue_unavailable"); return; }
    struct feedback_job *job = &feedback_queue[(feedback_head + feedback_count) % 16];
    snprintf(job->path, sizeof job->path, API "%s", path);
    job->body = data; job->generation = session_generation; feedback_count++;
    pthread_cond_signal(&feedback_ready); pthread_mutex_unlock(&feedback_mx);
    wave_log(WL_DEBUG, "feedback queued type=%s played=%.2f", type, played);
}
static int load_batch(void) {
    cJSON *body = cJSON_CreateObject();
    char path[512];
    int fresh = !*session;
    if (fresh) {
        copy(path, sizeof path, "/rotor/session/new");
        cJSON *seeds = cJSON_AddArrayToObject(body, "seeds"); cJSON_AddItemToArray(seeds, cJSON_CreateString("user:onyourwave"));
        cJSON_AddBoolToObject(body, "includeTracksInResponse", 1);
    } else snprintf(path, sizeof path, "/rotor/session/%s/tracks", session);
    if (history) cJSON_AddItemToObject(body, "queue", cJSON_Duplicate(history, 1));
    cJSON *r = api(path, body); cJSON_Delete(body);
    if (!r) return 0;
    if (cJSON_IsTrue(cJSON_GetObjectItem(r, "unknownSession")) || cJSON_IsTrue(cJSON_GetObjectItem(r, "terminated"))) {
        wave_log(WL_INFO, "rotor session expired; recreating");
        session[0] = 0; cJSON_Delete(r); return 0;
    }
    if (fresh) copy(session, sizeof session, str(r, "radioSessionId"));
    copy(batch, sizeof batch, str(r, "batchId"));
    cJSON_Delete(sequence); sequence = cJSON_DetachItemFromObjectCaseSensitive(r, "sequence"); position = 0;
    cJSON_Delete(r);
    if (!*session || !cJSON_IsArray(sequence) || !cJSON_GetArraySize(sequence)) { note("Волна не вернула треки. Повторяем запрос."); wave_log(WL_WARN, "rotor empty_or_invalid_batch"); return 0; }
    wave_log(WL_INFO, "rotor batch fresh=%d tracks=%d", fresh, cJSON_GetArraySize(sequence));
    if (fresh) feedback("radioStarted");
    return 1;
}
enum { AUDIO_LIMIT = 32 * 1024 * 1024 };
struct audio_sink {
    int fd;
    size_t bytes;
    int error;
};
static size_t receive_audio(char *data, size_t size, size_t count, void *user) {
    struct audio_sink *sink = user;
    if (atomic_load(&fetch_cancel)) return 0;
    if (size && count > (AUDIO_LIMIT - sink->bytes) / size) {
        sink->error = EFBIG;
        return 0;
    }
    size_t bytes = size * count;
    if (!write_all(sink->fd, data, bytes)) {
        sink->error = errno ? errno : EIO;
        return 0;
    }
    sink->bytes += bytes;
    return bytes;
}
#define NEXT_FILE WAVE_DIR "/wave-next.mp3"
/* Exactly one audio writer. The next foreground fetch joins it before using the temp file. */
static int download_track(const char *id, const char *target) {
    char path[256]; snprintf(path, sizeof path, "/tracks/%s/download-info", id);
    cJSON *r = api(path, NULL), *item, *best = NULL;
    if (!r) return 0;
    cJSON_ArrayForEach(item, r) {
        if (!strcmp(str(item, "codec"), "mp3") && !cJSON_IsTrue(cJSON_GetObjectItem(item, "preview"))) {
            if (!best || cJSON_GetNumberValue(cJSON_GetObjectItem(item, "bitrateInKbps")) > cJSON_GetNumberValue(cJSON_GetObjectItem(best, "bitrateInKbps"))) best = item;
        }
    }
    if (!best) { cJSON_Delete(r); note("Полный MP3 недоступен. Проверьте подписку и регион."); return 0; }
    char url[4096]; const char *info = str(best, "downloadInfoUrl");
    snprintf(url, sizeof url, "%s%sformat=json", info, strchr(info, '?') ? "&" : "?");
    cJSON *link = request(url, NULL, 0, 0, 0); cJSON_Delete(r);
    if (!link) return 0;
    const char *host = str(link, "host"), *p = str(link, "path"), *ts = str(link, "ts"), *salt = str(link, "s");
    if (!*host || *p != '/' || !*ts || !*salt || strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != strlen(host)) { cJSON_Delete(link); note("Некорректная ссылка на аудио."); wave_log(WL_WARN, "audio link invalid"); return 0; }
    char signing[8192], hex[33]; unsigned char digest[EVP_MAX_MD_SIZE]; unsigned len = 0;
    snprintf(signing, sizeof signing, "XGRlBW9FXlekgbPrRHuSiA%s%s", p + 1, salt);
    if (!EVP_Digest(signing, strlen(signing), digest, &len, EVP_md5(), NULL) || len != 16) { cJSON_Delete(link); return 0; }
    for (int i = 0; i < 16; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    snprintf(url, sizeof url, "https://%s/get-mp3/%s/%s%s", host, hex, ts, p); cJSON_Delete(link);
    CURL *c = setup(url); if (!c) return 0;
    cancellable(c);
    struct audio_sink sink = { .fd = open(AUDIO_FILE ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0600) };
    if (sink.fd < 0 || fchmod(sink.fd, 0600) < 0) {
        wave_log(WL_ERROR, "audio temporary file unavailable errno=%d", errno);
        if (sink.fd >= 0) { close(sink.fd); unlink(AUDIO_FILE ".tmp"); }
        curl_easy_cleanup(c);
        atomic_fetch_add(&audio_errors, 1);
        note("Не удалось открыть файл трека для записи.");
        return 0;
    }
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L); curl_easy_setopt(c, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 120L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, receive_audio); curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    CURLcode rc = curl_easy_perform(c); long status = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    double elapsed = 0; curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &elapsed); curl_easy_cleanup(c);
    if (close(sink.fd) < 0) sink.error = errno;
    int cancelled = atomic_load(&fetch_cancel);
    int ok = !cancelled && !sink.error && rc == CURLE_OK && status == 200 && sink.bytes > 1024;
    if (ok && rename(AUDIO_FILE ".tmp", target) < 0) {
        sink.error = errno;
        ok = 0;
    }
    wave_log(ok || cancelled ? WL_INFO : WL_WARN, "audio download track=%s http=%ld curl=%d bytes=%zu saved=%d cancelled=%d file_errno=%d elapsed_ms=%.0f", id, status, (int)rc, sink.bytes, ok, cancelled, sink.error, elapsed * 1000);
    if (!ok) {
        unlink(AUDIO_FILE ".tmp");
        if (!cancelled) {
            atomic_fetch_add(&audio_errors, 1);
            note("Не удалось получить аудио трека.");
        }
    }
    return ok;
}
static struct {
    pthread_t thread;
    int started, ready;
    unsigned generation;
    char id[80];
} ahead;
static int get_track_id(cJSON *track, char *out, size_t size) {
    const char *id = str(track, "id");
    char numeric[40];
    if (!*id) {
        snprintf(numeric, sizeof numeric, "%.0f", cJSON_GetNumberValue(cJSON_GetObjectItem(track, "id")));
        id = numeric;
    }
    if (!*id || strlen(id) >= size || !strcmp(id, "0") || strspn(id, "0123456789:") != strlen(id)) return 0;
    copy(out, size, id);
    return 1;
}
static void *prepare_audio(void *unused) {
    (void)unused;
    ahead.ready = download_track(ahead.id, NEXT_FILE);
    wave_log(WL_INFO, "prefetch complete track=%s saved=%d", ahead.id, ahead.ready);
    return NULL;
}
static void prefetch(void) {
    if (ahead.started || atomic_load(&fetch_cancel)) return;
    cJSON *item = cJSON_GetArrayItem(sequence, position);
    if (!get_track_id(cJSON_GetObjectItem(item, "track"), ahead.id, sizeof ahead.id)) return;
    ahead.generation = session_generation;
    ahead.ready = 0;
    ahead.started = pthread_create(&ahead.thread, NULL, prepare_audio, NULL) == 0;
    if (!ahead.started) wave_log(WL_WARN, "prefetch thread unavailable");
}
static void join_prepare(void) {
    if (ahead.started) pthread_join(ahead.thread, NULL);
    ahead.started = 0;
}
static int take_prepared(const char *id, unsigned gen) {
    int hit = ahead.ready && ahead.generation == gen && !strcmp(id, ahead.id)
        && !atomic_load(&fetch_cancel) && !rename(NEXT_FILE, AUDIO_FILE);
    ahead.ready = 0;
    if (!hit) unlink(NEXT_FILE);
    return hit;
}
static int fetch_next(char *title, unsigned size) {
    int was_preparing = ahead.started;
    join_prepare();
    if (wave_cancelled()) {
        // A second skip while the first skip waits for prefetch must consume
        // the pending item, just as cancellation of a foreground download does.
        pthread_mutex_lock(&mx);
        if (was_preparing && generation == ahead.generation &&
            session_generation == generation && position < cJSON_GetArraySize(sequence))
            ++position;
        pthread_mutex_unlock(&mx);
        ahead.ready = 0;
        unlink(NEXT_FILE);
        return 0;
    }
    char refresh_copy[4096];
    pthread_mutex_lock(&mx); int renew = refresh_needed && *refresh; unsigned refresh_generation = generation; copy(refresh_copy, sizeof refresh_copy, refresh); refresh_needed = 0; pthread_mutex_unlock(&mx);
    if (renew) {
        CURL *encoder = curl_easy_init();
        char *escaped = encoder ? curl_easy_escape(encoder, refresh_copy, 0) : NULL;
        if (escaped) {
            char form[14000]; snprintf(form, sizeof form, "grant_type=refresh_token&refresh_token=%s&client_id=" CLIENT_ID "&client_secret=" CLIENT_SECRET, escaped);
            wave_log(WL_INFO, "auth refresh started");
            cJSON *j = request("https://oauth.yandex.ru/token", form, 0, 1, refresh_generation);
            if (j && !*str(j, "refresh_token")) { cJSON_DeleteItemFromObjectCaseSensitive(j, "refresh_token"); cJSON_AddStringToObject(j, "refresh_token", refresh_copy); }
            if (!accept_token(j, refresh_generation, 1)) {
                wave_log(WL_WARN, "auth refresh failed_or_superseded");
                pthread_mutex_lock(&mx);
                if (generation == refresh_generation) {
                    if (!j) refresh_needed = 1;
                    else copy(message, sizeof message, "Сессия истекла. Выполните вход заново через веб-страницу.");
                }
                pthread_mutex_unlock(&mx);
            }
            cJSON_Delete(j); curl_free(escaped);
        }
        curl_easy_cleanup(encoder);
    }
    pthread_mutex_lock(&mx); int authorized = *token != 0 && !auth_invalid; unsigned gen = generation; pthread_mutex_unlock(&mx);
    if (!authorized) { ahead.ready = 0; unlink(NEXT_FILE); return 0; }
    if (gen != session_generation) {
        ahead.ready = 0; unlink(NEXT_FILE);
        wave_log(WL_DEBUG, "rotor reset for account generation=%u", gen);
        session[0] = 0; cJSON_Delete(sequence); sequence = NULL; cJSON_Delete(history); history = cJSON_CreateArray(); session_generation = gen;
    }
    if (position >= cJSON_GetArraySize(sequence) && !load_batch()) return 0;
    cJSON *track = cJSON_GetObjectItem(cJSON_GetArrayItem(sequence, position++), "track");
    if (!get_track_id(track, track_id, sizeof track_id)) return 0;
    double duration = cJSON_GetNumberValue(cJSON_GetObjectItem(track, "durationMs"));
    duration_ms = duration > 0 && duration < 86400000 ? (unsigned)duration : 0;
    const char *id = track_id;
    wave_log(WL_INFO, "track selected id=%s position=%d", track_id, position);
    cJSON_AddItemToArray(history, cJSON_CreateString(id));
    if (cJSON_GetArraySize(history) > 200) cJSON_DeleteItemFromArray(history, 0);
    char name[256];
    const char *artist = str(cJSON_GetArrayItem(cJSON_GetObjectItem(track, "artists"), 0), "name");
    const char *song = str(track, "title");
    int n = snprintf(name, sizeof name, "%s%s%s", artist, *artist && *song ? " — " : "", song);
    if (n <= 0) copy(name, sizeof name, "Моя волна");
    else if ((size_t)n >= sizeof name) {
        size_t end = sizeof name - 1;
        do { --end; } while (end && ((unsigned char)name[end] & 0xc0) == 0x80);
        name[end] = 0;
    }
    pthread_mutex_lock(&mx);
    if (generation == gen && *token) {
        copy(current_title, sizeof current_title, name);
        copy(message, sizeof message, "Подготовка трека…");
    }
    pthread_mutex_unlock(&mx);
    if (take_prepared(id, gen)) wave_log(WL_INFO, "prefetch hit track=%s", id);
    else if (!download_track(id, AUDIO_FILE)) return 0;
    wave_log(WL_INFO, "fetch audio saved");
    pthread_mutex_lock(&mx);
    int valid = gen == generation && *token;
    if (valid && !atomic_load(&fetch_cancel)) copy(message, sizeof message, "Трек готов. Выберите Custom в машине.");
    pthread_mutex_unlock(&mx);
    if (!valid || atomic_load(&fetch_cancel)) { unlink(AUDIO_FILE); wave_log(WL_INFO, "track discarded: account changed or cancelled"); return 0; }
    copy(prepared_title, sizeof prepared_title, name);
    copy(title, size, name); active = 1; played = 0; return 1;
}
struct fetch_job { char title[256]; int ok; atomic_int done; };
static void *fetch_main(void *arg) {
    struct fetch_job *job = arg;
    job->ok = fetch_next(job->title, sizeof job->title);
    atomic_store(&job->done, 1);
    wave_log(WL_INFO, "fetch worker complete ok=%d", job->ok);
    return NULL;
}
int wave_next(char *title, unsigned size, int (*pump)(void), int *command) {
    struct fetch_job job = {0}; pthread_t thread;
    if (!ahead.started) atomic_store(&fetch_cancel, 0);
    *command = 0;
    int error = pthread_create(&thread, NULL, fetch_main, &job);
    if (error) { wave_log(WL_ERROR, "fetch thread create failed code=%d", error); return 0; }
    while (!atomic_load(&job.done)) {
        if (!*command && pump) {
            *command = pump();
            if (*command) atomic_store(&fetch_cancel, 1);
        }
        usleep(20000);
    }
    wave_log(WL_INFO, "fetch completion observed; joining worker");
    int joined = pthread_join(thread, NULL);
    wave_log(WL_INFO, "fetch joined code=%d ok=%d command=%d", joined, job.ok, *command);
    if (!job.ok || *command || wave_cancelled()) {
        pthread_mutex_lock(&mx);
        current_title[0] = 0;
        pthread_mutex_unlock(&mx);
    }
    if (*command || atomic_load(&fetch_cancel)) { active = 0; unlink(AUDIO_FILE); return 0; }
    if (job.ok) copy(title, size, job.title);
    return job.ok;
}
static int same_account(void) { pthread_mutex_lock(&mx); int same = generation == session_generation && *token; pthread_mutex_unlock(&mx); return same; }
int wave_source_valid(void) { return active && !atomic_load(&fetch_cancel) && same_account(); }
const char *wave_source_audio(void) { return AUDIO_FILE; }
void wave_vi_status(const char *title) {
    pthread_mutex_lock(&mx);
    vi_folder = 1;
    vi_account = session_generation;
    copy(vi_title, sizeof vi_title, title ? title : "");
    pthread_mutex_unlock(&mx);
}
void wave_started(void) {
    progress_step = 0;
    pthread_mutex_lock(&mx);
    int publish = active && generation == session_generation && *token;
    if (publish) {
        copy(current_title, sizeof current_title, prepared_title);
        copy(message, sizeof message, playing_message);
    }
    pthread_mutex_unlock(&mx);
    if (publish) {
        wave_log(WL_INFO, "playback started track=%s", track_id);
        if (!source_mode) feedback("trackStarted");
        prefetch();
    }
}
void wave_progress(double seconds) { played = seconds; int step = (int)seconds / 10; if (step != progress_step) { progress_step = step; wave_log(WL_DEBUG, "playback progress track=%s played=%.2f", track_id, seconds); } }
void wave_finished(int skipped) {
    if (active && played > 0) {
        wave_log(WL_INFO, "playback ended track=%s skipped=%d played=%.2f", track_id, skipped, played);
        if (!source_mode && same_account()) feedback(skipped ? "skip" : "trackFinished");
    }
    pthread_mutex_lock(&mx);
    if (*current_title && generation == session_generation && *token)
        copy(message, sizeof message, "Ожидание музыки");
    current_title[0] = 0;
    pthread_mutex_unlock(&mx);
    prepared_title[0] = 0;
    active = 0;
    unlink(AUDIO_FILE);
}
int wave_active(void) { return active; }

static void send_all(int fd, const char *p, size_t n) {
    while (n) {
#ifdef MSG_NOSIGNAL
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
#else
        ssize_t k = send(fd, p, n, 0);
#endif
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        p += k; n -= k;
    }
}
static void response(int fd, int status, const char *type, const char *data) {
    char h[512]; snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nContent-Security-Policy: default-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; frame-ancestors 'none'\r\nConnection: close\r\n\r\n", status, status == 200 ? "OK" : "Error", type, strlen(data));
    send_all(fd, h, strlen(h)); send_all(fd, data, strlen(data));
}
static int header(const char *req, const char *name, char *out, size_t size) {
    const char *p = strstr(req, "\r\n"); size_t n = strlen(name);
    int found = 0;
    while (p && p[2] && p[2] != '\r') {
        p += 2; const char *end = strstr(p, "\r\n"); if (!end) break;
        if ((size_t)(end - p) > n && !strncasecmp(p, name, n) && p[n] == ':') {
            if (found) return -1;
            p += n + 1; while (*p == ' ') p++;
            while (end > p && (end[-1] == ' ' || end[-1] == '\t')) end--;
            size_t len = end - p; if (len >= size) return -1; memcpy(out, p, len); out[len] = 0; found = 1;
            p = strstr(p, "\r\n"); continue;
        }
        p = end;
    }
    return found;
}
static struct sockaddr_in control_address(void) {
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_port = htons(9132);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return address;
}
int wave_open_control(void) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in address = control_address();
    if (bind(fd, (struct sockaddr *)&address, sizeof address) == 0) return fd;
    int error = errno;
    close(fd);
    errno = error;
    return -1;
}
static int send_command(const char *cmd) {
    if (source_mode) return 0;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    struct sockaddr_in a = control_address();
    size_t size = strlen(cmd);
    int ok = sendto(s, cmd, size, 0, (void *)&a, sizeof a) == (ssize_t)size;
    close(s); wave_log(ok ? WL_INFO : WL_WARN, "control command=%s sent=%d", cmd, ok);
    return ok;
}
static cJSON *web_api(const char *path, cJSON *body) {
    cJSON *out = cJSON_CreateObject();
    if (!strcmp(path, "/api/status")) {
        cJSON_AddBoolToObject(out, "sourceOnly", source_mode);
        pthread_mutex_lock(&mx);
        cJSON_AddBoolToObject(out, "authorized", *token != 0 && !auth_invalid);
        cJSON_AddBoolToObject(out, "hasAccount", *token != 0);
        cJSON_AddNumberToObject(out, "volume", output_volume);
        int away = !output_on && !strcmp(message, playing_message);
        cJSON_AddBoolToObject(out, "viFolder", vi_folder);
        if (vi_folder && *token && !auth_invalid) {
            int playing = vi_account == generation && *vi_title;
            cJSON_AddStringToObject(out, "title", playing ? vi_title : "");
            cJSON_AddStringToObject(out, "message", playing ? "Трек открыт плеером VI-Patch" : "Выберите My Wave в радио VI-Patch.");
        } else {
            cJSON_AddStringToObject(out, "title", away ? "" : current_title);
            cJSON_AddStringToObject(out, "message", away ? "Выберите Custom в машине." : message);
        }
        pthread_mutex_unlock(&mx);
    } else if (!strcmp(path, "/api/diagnostics")) {
        char *logs = wave_log_snapshot();
        cJSON_AddStringToObject(out, "log", logs ? logs : ""); free(logs);
        cJSON_AddBoolToObject(out, "debug", wave_log_is_debug());
        cJSON_AddNumberToObject(out, "requests", atomic_load(&requests));
        cJSON_AddNumberToObject(out, "requestErrors", atomic_load(&request_errors));
        cJSON_AddNumberToObject(out, "audioErrors", atomic_load(&audio_errors));
    } else if (!strcmp(path, "/api/debug")) {
        cJSON *enabled = cJSON_GetObjectItemCaseSensitive(body, "enabled");
        if (!cJSON_IsBool(enabled)) cJSON_AddStringToObject(out, "error", "Нужно булево поле enabled.");
        else wave_log_debug(cJSON_IsTrue(enabled));
    } else if (!strcmp(path, "/api/auth/start")) {
        device_code[0] = 0;
        cJSON *j = request("https://oauth.yandex.ru/device/code", "client_id=" CLIENT_ID "&device_name=GTA-My-Wave&device_id=gta-my-wave-ps5", 0, 1, 0);
        if (!*str(j, "device_code")) cJSON_AddStringToObject(out, "error", "Яндекс не выдал код устройства.");
        else {
            copy(device_code, sizeof device_code, str(j, "device_code"));
            double interval = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "interval"));
            double lifetime = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "expires_in"));
            poll_interval = interval >= 5 && interval <= 3600 ? (int)interval : 5;
            device_deadline = time(NULL) + (lifetime >= 1 && lifetime <= 86400 ? (int)lifetime : 600);
            poll_after = 0;
            cJSON_AddStringToObject(out, "code", str(j, "user_code")); cJSON_AddStringToObject(out, "url", "https://ya.ru/device"); cJSON_AddNumberToObject(out, "interval", poll_interval);
            wave_log(WL_INFO, "device authorization started interval=%d", poll_interval);
        }
        cJSON_Delete(j);
    } else if (!strcmp(path, "/api/auth/poll")) {
        if (!*device_code || time(NULL) >= device_deadline) cJSON_AddStringToObject(out, "error", "Код истёк. Запросите новый.");
        else if (time(NULL) >= poll_after) {
            char form[1024]; snprintf(form, sizeof form, "grant_type=device_code&code=%s&client_id=" CLIENT_ID "&client_secret=" CLIENT_SECRET, device_code);
            poll_after = time(NULL) + poll_interval;
            cJSON *j = request("https://oauth.yandex.ru/token", form, 0, 1, 0);
            if (accept_token(j, 0, 0)) { cJSON_AddBoolToObject(out, "authorized", 1); device_code[0] = 0; send_command("next"); }
            else if (!strcmp(str(j, "error"), "slow_down")) poll_interval += 5;
            else if (!j || (strcmp(str(j, "error"), "authorization_pending") && *str(j, "error"))) cJSON_AddStringToObject(out, "error", "Вход не подтверждён или отклонён Яндексом.");
            cJSON_Delete(j);
            cJSON_AddNumberToObject(out, "interval", poll_interval);
        }
    } else if (!strcmp(path, "/api/auth/token")) {
        const char *t = str(body, "token"); cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "access_token", t);
        if (!accept_token(j, 0, 0)) cJSON_AddStringToObject(out, "error", "Некорректный токен.");
        else { device_code[0] = 0; send_command("next"); }
        cJSON_Delete(j);
    } else if (!strcmp(path, "/api/auth/logout")) {
        pthread_mutex_lock(&mx); token[0] = refresh[0] = current_title[0] = 0; generation++; refresh_needed = auth_invalid = 0;
        int removed = unlink(TOKEN_FILE) == 0 || errno == ENOENT;
        unlink(TOKEN_FILE ".tmp"); copy(message, sizeof message, "Выполнен выход из аккаунта"); pthread_mutex_unlock(&mx); device_code[0] = 0;
        atomic_store(&fetch_cancel, 1); send_command("next");
        wave_log(WL_INFO, "auth logout token_file_removed=%d", removed);
        if (!removed) cJSON_AddStringToObject(out, "error", "Выход выполнен, но файл токена не удалён. Проверьте права на диск.");
    } else if (!strcmp(path, "/api/command")) {
        const char *cmd = str(body, "command");
        int volume = !strncmp(cmd, "vol ", 4) && strlen(cmd) >= 5 && strlen(cmd) <= 7 && strspn(cmd + 4, "0123456789") == strlen(cmd + 4) && atoi(cmd + 4) <= 100;
        if (strcmp(cmd, "next") && !volume) cJSON_AddStringToObject(out, "error", "Неизвестная команда.");
        else if (!send_command(cmd)) cJSON_AddStringToObject(out, "error", "Не удалось передать команду проигрывателю.");
    } else cJSON_AddStringToObject(out, "error", "Неизвестный адрес.");
    return out;
}
static void serve(int fd) {
    char req[12288], content_type[64], length[32], transfer[64], method[12], path[128]; size_t n = 0, need = 0; char *body = NULL;
    struct timeval tv = {5, 0}; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct timespec began; clock_gettime(CLOCK_MONOTONIC, &began);
#ifdef SO_NOSIGPIPE
    int one = 1; setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    while (n < sizeof req - 1) {
        struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
        if (!atomic_load(&running) || now.tv_sec - began.tv_sec >= 10) return;
        ssize_t got = recv(fd, req + n, sizeof req - n - 1, 0); if (got <= 0) return;
        if (memchr(req + n, 0, got)) { response(fd, 400, "application/json", "{\"error\":\"NUL in request\"}"); return; }
        n += got; req[n] = 0;
        body = strstr(req, "\r\n\r\n"); if (!body) continue; body += 4;
        int has_length = header(req, "Content-Length", length, sizeof length);
        if (header(req, "Transfer-Encoding", transfer, sizeof transfer) || has_length < 0 || (has_length && (!*length || strspn(length, "0123456789") != strlen(length)))) { response(fd, 400, "application/json", "{\"error\":\"Invalid framing\"}"); return; }
        if (has_length) { errno = 0; unsigned long l = strtoul(length, NULL, 10); if (errno || l > 8192) { response(fd, 413, "application/json", "{\"error\":\"Body too large\"}"); return; } need = l; }
        if (n >= (size_t)(body - req) + need) break;
    }
    if (!body || n < (size_t)(body - req) + need) return;
    body[need] = 0;
    if (sscanf(req, "%11s %127s", method, path) != 2) return;
    if (!strcmp(path, "/") && !strcmp(method, "GET")) { response(fd, 200, "text/html; charset=utf-8", (const char *)wave_html); return; }
    int read_only = !strcmp(path, "/api/status") || !strcmp(path, "/api/diagnostics");
    if ((read_only && strcmp(method, "GET")) || (!read_only && strcmp(method, "POST"))) { response(fd, 405, "application/json", "{\"error\":\"Метод не поддерживается\"}"); return; }
    /* JSON requests prevent cross-origin HTML forms from issuing commands. */
    if (!read_only && (header(req, "Content-Type", content_type, sizeof content_type) != 1 ||
        strcasecmp(content_type, "application/json"))) {
        response(fd, 415, "application/json", "{\"error\":\"Content-Type must be application/json\"}");
        return;
    }
    cJSON *j = need ? cJSON_ParseWithOpts(body, NULL, 1) : NULL;
    if (need && !cJSON_IsObject(j)) { cJSON_Delete(j); response(fd, 400, "application/json", "{\"error\":\"Некорректный JSON\"}"); return; }
    cJSON *out = web_api(path, j); cJSON_Delete(j); char *data = cJSON_PrintUnformatted(out);
    response(fd, *str(out, "error") ? 400 : 200, "application/json; charset=utf-8", data ? data : "{}"); free(data); cJSON_Delete(out);
}
static void *web_main(void *unused) {
    (void)unused;
    while (running) {
        int fd = accept(server_fd, NULL, NULL);
        if (fd < 0) { if (!running) break; usleep(100000); continue; }
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0) fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
        serve(fd); close(fd);
    }
    return NULL;
}
int wave_init(void) {
    const char *stage = "curl_global_init";
    wave_log_init(WAVE_DIR);
    CURLcode curl_error = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (curl_error) { wave_log(WL_ERROR, "curl initialization failed code=%d", (int)curl_error); goto fail; }
    curl_initialized = 1;
    wave_log(WL_INFO, "init stage=curl ready");
    unlink(NEXT_FILE);
    if (unlink(WAVE_DIR "/web-code.txt") && errno != ENOENT)
        wave_log(WL_WARN, "legacy web code file cleanup failed errno=%d", errno);
    FILE *f = fopen(TOKEN_FILE, "r");
    if (f) {
        char buf[9000]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; int complete = !ferror(f) && feof(f); fclose(f);
        cJSON *j = complete ? cJSON_ParseWithOpts(buf, NULL, 1) : NULL;
        if (valid_token(str(j, "token")) && (!*str(j, "refresh") || valid_token(str(j, "refresh")))) { copy(token, sizeof token, str(j, "token")); copy(refresh, sizeof refresh, str(j, "refresh")); }
        else wave_log(WL_WARN, "saved token invalid; login required");
        cJSON_Delete(j); if (*token) { generation++; note("Аккаунт загружен. Ожидание запуска радио."); wave_log(WL_INFO, "saved account loaded"); }
    }
    stage = "socket";
    server_fd = socket(AF_INET, SOCK_STREAM, 0); if (server_fd < 0) goto fail;
    int one = 1; setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY);
    stage = "bind";
    for (web_port = 9120; web_port <= 9129; web_port++) {
        a.sin_port = htons((uint16_t)web_port);
        if (!bind(server_fd, (void *)&a, sizeof a)) break;
        int error = errno;
        wave_log(WL_WARN, "web bind failed port=%u errno=%d", web_port, error);
        if (error != EADDRINUSE) { errno = error; goto fail; }
    }
    if (web_port > 9129) { errno = EADDRINUSE; goto fail; }
    stage = "listen";
    if (listen(server_fd, 4)) goto fail;
    stage = "fcntl";
    int flags = fcntl(server_fd, F_GETFL, 0);
    if (flags < 0 || fcntl(server_fd, F_SETFL, flags | O_NONBLOCK)) goto fail;
    stage = "feedback_thread";
    feedback_running = 1;
    int error = pthread_create(&feedback_thread, NULL, feedback_main, NULL);
    if (error) { feedback_running = 0; wave_log(WL_ERROR, "feedback thread failed code=%d", error); goto fail; }
    feedback_created = 1;
    running = 1;
    stage = "web_thread";
    error = pthread_create(&web_thread, NULL, web_main, NULL);
    if (error) { running = 0; wave_log(WL_ERROR, "web thread failed code=%d", error); goto fail; }
    wave_log(WL_INFO, "web listening port=%u curl=%s", web_port, curl_version_info(CURLVERSION_NOW)->version);
    return 0;
fail:
    wave_log(WL_ERROR, "initialization failed stage=%s errno=%d", stage, errno);
    wave_shutdown(); return -1;
}
void wave_shutdown(void) {
    int join_web = atomic_exchange(&running, 0);
    join_prepare();
    unlink(NEXT_FILE);
    if (server_fd >= 0) shutdown(server_fd, SHUT_RDWR);
    if (join_web) pthread_join(web_thread, NULL);
    if (server_fd >= 0) { close(server_fd); server_fd = -1; }
    pthread_mutex_lock(&feedback_mx); feedback_running = 0; pthread_cond_broadcast(&feedback_ready); pthread_mutex_unlock(&feedback_mx);
    if (feedback_created) { pthread_join(feedback_thread, NULL); feedback_created = 0; }
    for (unsigned i = 0; i < 16; i++) { free(feedback_queue[i].body); feedback_queue[i].body = NULL; }
    feedback_head = feedback_count = 0;
    unlink(AUDIO_FILE); unlink(AUDIO_FILE ".tmp"); cJSON_Delete(sequence); sequence = NULL; cJSON_Delete(history); history = NULL;
    if (curl_initialized) { curl_global_cleanup(); curl_initialized = 0; }
    wave_log_close();
}
