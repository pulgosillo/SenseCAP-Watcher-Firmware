#pragma once

#include "app_companion_events.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_COMPANION_MOOD_IDLE = 0,
    APP_COMPANION_MOOD_CURIOUS,
    APP_COMPANION_MOOD_HAPPY_TO_SEE_YOU,
    APP_COMPANION_MOOD_ATTENTIVE,
    APP_COMPANION_MOOD_SLEEPY,
    APP_COMPANION_MOOD_BUSY_MENU,
    APP_COMPANION_MOOD_ERROR,
} app_companion_mood_t;

void app_companion_mood_init(void);
void app_companion_mood_start(void);
void app_companion_mood_on_event(app_companion_event_t event);
app_companion_mood_t app_companion_mood_get(void);
const char *app_companion_mood_to_string(app_companion_mood_t mood);

#ifdef __cplusplus
}
#endif
