#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void app_companion_screen_policy_init(void);
void app_companion_screen_policy_start(void);
void app_companion_screen_policy_stop(void);
bool app_companion_screen_policy_is_running(void);
bool app_companion_screen_policy_should_suppress_camera_preview(void);
bool app_companion_screen_policy_can_mood_drive_avatar(void);

#ifdef __cplusplus
}
#endif
