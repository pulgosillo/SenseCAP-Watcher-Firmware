#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE = 0,
    APP_COMPANION_PRESENCE_REACTION_STILL_PRESENT,
    APP_COMPANION_PRESENCE_REACTION_SUPPRESSED_BY_INTERVAL,
} app_companion_presence_reaction_t;

void app_companion_presence_policy_init(void);
void app_companion_presence_policy_start(void);
void app_companion_presence_policy_stop(void);
void app_companion_presence_policy_on_detection(void);
void app_companion_presence_dump_state(const char *reason);
bool app_companion_presence_policy_should_allow_alert(void);
bool app_companion_presence_policy_should_suppress_repeated_alarm(void);
bool app_companion_presence_policy_is_person_present(void);
bool app_companion_presence_should_allow_alarm_event(void);
bool app_companion_presence_should_suppress_detected_visual(void);
app_companion_presence_reaction_t app_companion_presence_policy_last_reaction(void);

#ifdef __cplusplus
}
#endif
