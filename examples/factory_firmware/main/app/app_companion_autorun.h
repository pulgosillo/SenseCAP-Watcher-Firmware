#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void app_companion_autorun_init(void);
void app_companion_autorun_start(void);
void app_companion_autorun_stop(void);
bool app_companion_autorun_is_running(void);

#ifdef __cplusplus
}
#endif
