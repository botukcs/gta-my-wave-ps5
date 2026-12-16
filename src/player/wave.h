#ifndef MY_WAVE_H
#define MY_WAVE_H
#include "wave_config.h"
int wave_init(void);
int wave_open_control(void);
unsigned wave_web_port(void);
int wave_vi_detect(void);
int wave_vi_run(void);
void wave_vi_status(const char *title);
int wave_source_run(void);
void wave_use_source(void);
int wave_source_valid(void);
const char *wave_source_audio(void);
int wave_next(char *title, unsigned size, int (*pump)(void), int *command);
unsigned wave_duration_ms(void);
void wave_started(void);
void wave_set_output(int on);
void wave_set_volume(int volume);
int wave_cancelled(void);
void wave_progress(double seconds);
void wave_finished(int skipped);
int wave_active(void);
void wave_shutdown(void);
#endif
