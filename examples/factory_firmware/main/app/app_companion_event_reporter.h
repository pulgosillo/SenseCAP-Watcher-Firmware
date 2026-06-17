#pragma once

#include <stdbool.h>

#include "app_companion_events.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_companion_event_reporter_init(void);
void app_companion_event_reporter_start(void);
void app_companion_event_reporter_stop(void);
bool app_companion_event_reporter_is_running(void);
void app_companion_event_reporter_on_event(app_companion_event_t event, const char *reason);

#ifdef __cplusplus
}
#endif
