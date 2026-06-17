#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_COMPANION_EVENT_PERSON_APPEARED = 0,
    APP_COMPANION_EVENT_PERSON_STILL_PRESENT,
    APP_COMPANION_EVENT_PERSON_LEFT,
    APP_COMPANION_EVENT_MENU_OPENED,
    APP_COMPANION_EVENT_MENU_IDLE,
    APP_COMPANION_EVENT_TASK_STARTED,
    APP_COMPANION_EVENT_TASK_STOPPED,
    APP_COMPANION_EVENT_ALARM_SUPPRESSED,
    APP_COMPANION_EVENT_ERROR,
} app_companion_event_t;

void app_companion_events_init(void);
void app_companion_events_publish(app_companion_event_t event);
void app_companion_events_publish_with_reason(app_companion_event_t event, const char *reason);
const char *app_companion_event_to_string(app_companion_event_t event);

#ifdef __cplusplus
}
#endif
