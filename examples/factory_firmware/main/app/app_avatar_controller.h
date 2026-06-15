#ifndef APP_AVATAR_CONTROLLER_H
#define APP_AVATAR_CONTROLLER_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_AVATAR_STATE_STANDBY = 0,
    APP_AVATAR_STATE_GREETING,
    APP_AVATAR_STATE_DETECTING,
    APP_AVATAR_STATE_DETECTED,
    APP_AVATAR_STATE_LISTENING,
    APP_AVATAR_STATE_ANALYZING,
    APP_AVATAR_STATE_SPEAKING,
    APP_AVATAR_STATE_ERROR,
} app_avatar_state_t;

void app_avatar_controller_init(void);
void app_avatar_controller_set_state(app_avatar_state_t state);
app_avatar_state_t app_avatar_controller_get_state(void);

#ifdef __cplusplus
}
#endif

#endif
