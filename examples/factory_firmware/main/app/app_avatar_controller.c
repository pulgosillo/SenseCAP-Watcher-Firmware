#include "app_avatar_controller.h"

#include <stdint.h>
#include <stddef.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "sdkconfig.h"

#include "ui/ui.h"
#include "ui_manager/event.h"
#include "ui_manager/pm.h"

#ifndef APP_AVATAR_CONTROLLER_DEMO
#if CONFIG_APP_AVATAR_CONTROLLER_DEMO
#define APP_AVATAR_CONTROLLER_DEMO 1
#else
#define APP_AVATAR_CONTROLLER_DEMO 0
#endif
#endif

#define APP_AVATAR_DEMO_PERIOD_US (3 * 1000 * 1000)
#define APP_AVATAR_LVGL_LOCK_TIMEOUT_MS 1000

static const char *TAG = "app_avatar_controller";

extern uint8_t emoji_switch_scr;
extern lv_obj_t *ui_Page_Standby;
extern GroupInfo group_page_view;

static app_avatar_state_t s_current_state = APP_AVATAR_STATE_STANDBY;

#if APP_AVATAR_CONTROLLER_DEMO
static void demo_timer_callback(void *arg);
#endif

static uint8_t state_to_emoji(app_avatar_state_t state)
{
    switch (state)
    {
        case APP_AVATAR_STATE_STANDBY:
            return EMOJI_STANDBY;
        case APP_AVATAR_STATE_GREETING:
            return EMOJI_GREETING;
        case APP_AVATAR_STATE_DETECTING:
            return EMOJI_DETECTING;
        case APP_AVATAR_STATE_DETECTED:
            return EMOJI_DETECTED;
        case APP_AVATAR_STATE_LISTENING:
            return EMOJI_LISTENING;
        case APP_AVATAR_STATE_ANALYZING:
            return EMOJI_ANALYZING;
        case APP_AVATAR_STATE_SPEAKING:
            return EMOJI_SPEAKING;
        case APP_AVATAR_STATE_ERROR:
            return EMOJI_DETECTED;
        default:
            return EMOJI_STANDBY;
    }
}

static uint8_t get_active_screen_target(app_avatar_state_t state)
{
    lv_obj_t *active_screen = lv_scr_act();

    if (active_screen == ui_Page_Avatar || active_screen == ui_Page_ViewAva)
    {
        return SCREEN_AVATAR;
    }

    if (active_screen == ui_Page_Flag)
    {
        return SCREEN_GUIDE;
    }

    if (active_screen == ui_Page_Standby)
    {
        return SCREEN_STANDBY;
    }

    if (active_screen == ui_Page_Push2talk)
    {
        return (state == APP_AVATAR_STATE_SPEAKING) ? SCREEN_PUSH2TALK_SPEAK : SCREEN_PUSH2TALK;
    }

    return SCREEN_AVATAR;
}

static void ensure_avatar_screen(void)
{
    lv_obj_t *active_screen = lv_scr_act();

    if (active_screen == ui_Page_ViewAva || active_screen == ui_Page_Guideavatar || active_screen == ui_Page_Standby || active_screen == ui_Page_Push2talk)
    {
        return;
    }

    ESP_LOGI(TAG, "Opening avatar screen through page manager");
    lv_pm_open_page(g_main, &group_page_view, PM_ADD_OBJS_TO_GROUP, &ui_Page_ViewAva, LV_SCR_LOAD_ANIM_NONE, 0, 0, &ui_Page_ViewAva_screen_init);
}

static void apply_state(app_avatar_state_t state)
{
    ensure_avatar_screen();
    emoji_switch_scr = get_active_screen_target(state);
    emoji_timer(state_to_emoji(state));
}

void app_avatar_controller_init(void)
{
#if APP_AVATAR_CONTROLLER_DEMO
    static esp_timer_handle_t demo_timer;

    if (demo_timer == NULL)
    {
        const esp_timer_create_args_t timer_args = {
            .callback = demo_timer_callback,
            .name = "avatar_demo",
        };

        ESP_LOGI(TAG, "APP_AVATAR_CONTROLLER_DEMO enabled");
        ESP_ERROR_CHECK(esp_timer_create(&timer_args, &demo_timer));
        ESP_ERROR_CHECK(esp_timer_start_periodic(demo_timer, APP_AVATAR_DEMO_PERIOD_US));
    }
#endif
}

void app_avatar_controller_set_state(app_avatar_state_t state)
{
    if (state > APP_AVATAR_STATE_ERROR)
    {
        state = APP_AVATAR_STATE_ERROR;
    }

    if (!lvgl_port_lock(APP_AVATAR_LVGL_LOCK_TIMEOUT_MS))
    {
        ESP_LOGW(TAG, "Could not acquire LVGL lock to set avatar state %d", state);
        return;
    }

    apply_state(state);
    s_current_state = state;
    lvgl_port_unlock();
}

app_avatar_state_t app_avatar_controller_get_state(void)
{
    return s_current_state;
}

#if APP_AVATAR_CONTROLLER_DEMO
static void demo_timer_callback(void *arg)
{
    static size_t state_index = 0;
    static const app_avatar_state_t states[] = {
        APP_AVATAR_STATE_STANDBY,
        APP_AVATAR_STATE_GREETING,
        APP_AVATAR_STATE_DETECTING,
        APP_AVATAR_STATE_DETECTED,
        APP_AVATAR_STATE_LISTENING,
        APP_AVATAR_STATE_ANALYZING,
        APP_AVATAR_STATE_SPEAKING,
        APP_AVATAR_STATE_ERROR,
    };

    (void)arg;
    app_avatar_controller_set_state(states[state_index]);
    state_index = (state_index + 1) % (sizeof(states) / sizeof(states[0]));
}
#endif
