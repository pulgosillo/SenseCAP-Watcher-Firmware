#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void app_companion_action_poller_init(void);
void app_companion_action_poller_start(void);
void app_companion_action_poller_stop(void);
bool app_companion_action_poller_is_running(void);

#ifdef __cplusplus
}
#endif
