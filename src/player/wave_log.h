#ifndef WAVE_LOG_H
#define WAVE_LOG_H
enum { WL_DEBUG, WL_INFO, WL_WARN, WL_ERROR };
void wave_log_init(const char *directory);
void wave_log(int level, const char *format, ...);
void wave_log_debug(int enabled);
int wave_log_is_debug(void);
char *wave_log_snapshot(void);
void wave_log_close(void);
#endif
