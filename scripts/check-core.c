/* Regression checks for account changes while a refresh request is in flight. */
#include "../src/player/wave.c"
#include <assert.h>
int main(void) {
    int control = wave_open_control();
    assert(control >= 0);
    assert(wave_open_control() == -1 && errno == EADDRINUSE);
    close(control);
    control = wave_open_control();
    assert(control >= 0);
    close(control);
    int occupied = socket(AF_INET, SOCK_STREAM, 0);
    assert(occupied >= 0);
    int reuse = 1; setsockopt(occupied, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
    struct sockaddr_in address = {0}; address.sin_family = AF_INET; address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); address.sin_port = htons(9120);
    assert(!bind(occupied, (void *)&address, sizeof address) && !listen(occupied, 1));
    struct memory buffer = {NULL, 0, 10000, 0};
    unsigned grows = 0;
    for (unsigned i=0;i<10000;i++) {
        size_t prior=buffer.capacity;
        assert(receive("x",1,1,&buffer)==1);
        grows += buffer.capacity != prior;
    }
    assert(grows <= 2 && buffer.n == 10000 && buffer.p[10000]==0);
    assert(receive("x",1,1,&buffer)==0 && receive("x",SIZE_MAX,2,&buffer)==0);
    free(buffer.p);
    FILE *audio = tmpfile();
    assert(audio);
    struct audio_sink sink = { .fd = fileno(audio) };
    assert(receive_audio("ab", 1, 2, &sink) == 2);
    assert(receive_audio("cd", 2, 1, &sink) == 2);
    atomic_store(&fetch_cancel, 1);
    assert(receive_audio("e", 1, 1, &sink) == 0 && sink.bytes == 4);
    atomic_store(&fetch_cancel, 0);
    char audio_bytes[4];
    assert(pread(sink.fd, audio_bytes, 4, 0) == 4 && !memcmp(audio_bytes, "abcd", 4));
    sink.bytes = AUDIO_LIMIT - 1;
    assert(receive_audio("e", 1, 1, &sink) == 1 && sink.bytes == AUDIO_LIMIT);
    assert(receive_audio("x", 1, 1, &sink) == 0 && sink.error == EFBIG);
    sink.bytes = 0;
    assert(receive_audio("x", 2, SIZE_MAX, &sink) == 0 && sink.error == EFBIG);
    sink.fd = -1;
    assert(receive_audio("x", 1, 1, &sink) == 0 && sink.error == EBADF);
    fclose(audio);
    assert(wave_init() == 0);
    assert(wave_web_port() == 9121);
    close(occupied);
    cJSON *old = cJSON_Parse("{\"access_token\":\"old-test-secret\",\"refresh_token\":\"refresh-test-secret\"}");
    cJSON *renewed = cJSON_Parse("{\"access_token\":\"stale-test-secret\"}");
    cJSON *new_account = cJSON_Parse("{\"access_token\":\"new-test-secret\"}");
    assert(accept_token(old, 0, 0));
    unsigned in_flight = generation;
    cJSON *result = web_api("/api/auth/logout", NULL); cJSON_Delete(result);
    assert(!accept_token(renewed, in_flight, 1));
    assert(!*token && access(TOKEN_FILE, F_OK) != 0);
    assert(accept_token(new_account, 0, 0));
    assert(!accept_token(renewed, in_flight, 1));
    assert(!strcmp(token, "new-test-secret"));
    active = 1;
    copy(prepared_title, sizeof prepared_title, "First track");
    session_generation = in_flight;
    wave_started();
    assert(!*current_title);
    session_generation = generation;
    wave_started();
    assert(!strcmp(current_title, "First track"));
    wave_finished(1);
    assert(!*current_title && !*prepared_title);
    unsigned long before = atomic_load(&requests);
    result = request(API "/rotor/session/new", "{}", 1, 0, in_flight);
    assert(!result && atomic_load(&requests) == before); /* stale account never reaches network */
    assert(!valid_token("header\r\ninjection") && !valid_token("tab\tvalue"));
    wave_log_debug(1);
    for (int i = 0; i < 16000; i++) wave_log(WL_DEBUG, "rotation check count=%d fixed message for bounded diagnostic file", i);
    struct stat current, previous;
    assert(!stat(WAVE_DIR "/wave.log", &current));
    assert(!stat(WAVE_DIR "/wave.log.1", &previous));
    assert(current.st_size <= 512*1024 + 320 && previous.st_size <= 512*1024 + 320);
    char *snapshot = wave_log_snapshot(); assert(snapshot && !strstr(snapshot, "test-secret")); free(snapshot);
    result = web_api("/api/auth/logout", NULL); cJSON_Delete(result);
    cJSON_Delete(old); cJSON_Delete(renewed); cJSON_Delete(new_account);
    wave_shutdown();
    puts("PASS: bounded file streaming, cancellation, write errors and playing title lifecycle");
    puts("PASS: occupied web port fallback, stale refresh after logout/account replacement, stale API request, bounded logs, clean shutdown");
    return 0;
}
