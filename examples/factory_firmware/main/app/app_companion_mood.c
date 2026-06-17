#include "app_companion_mood.h"

#include "sdkconfig.h"

#include <stdbool.h>

#include "app_avatar_controller.h"
#include "app_companion_screen_policy.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

#define APP_COMPANION_MOOD_LEFT_TO_IDLE_MS 3000

#ifndef CONFIG_APP_COMPANION_MOOD_SHADOW_MODE
#define CONFIG_APP_COMPANION_MOOD_SHADOW_MODE 0
#endif

#ifndef CONFIG_APP_COMPANION_MOOD_DRIVES_AVATAR
#define CONFIG_APP_COMPANION_MOOD_DRIVES_AVATAR 0
#endif

#ifndef CONFIG_APP_COMPANION_MOOD_AVATAR_MIN_UPDATE_INTERVAL_MS
#define CONFIG_APP_COMPANION_MOOD_AVATAR_MIN_UPDATE_INTERVAL_MS 1000
#endif

static const char *TAG = "app_companion_mood";

static app_companion_mood_t s_mood = APP_COMPANION_MOOD_IDLE;
static bool s_initialized;
static bool s_started;
static bool s_person_present;
static bool s_have_last_avatar_state;
static app_avatar_state_t s_last_avatar_state;
static int64_t s_last_avatar_update_us;
static esp_timer_handle_t s_left_idle_timer;

const char *app_companion_mood_to_string(app_companion_mood_t mood)
{
    switch (mood)
    {
        case APP_COMPANION_MOOD_IDLE:
            return "IDLE";
        case APP_COMPANION_MOOD_CURIOUS:
            return "CURIOUS";
        case APP_COMPANION_MOOD_HAPPY_TO_SEE_YOU:
            return "HAPPY_TO_SEE_YOU";
        case APP_COMPANION_MOOD_ATTENTIVE:
            return "ATTENTIVE";
        case APP_COMPANION_MOOD_SLEEPY:
            return "SLEEPY";
        case APP_COMPANION_MOOD_BUSY_MENU:
            return "BUSY_MENU";
        case APP_COMPANION_MOOD_ERROR:
            return "ERROR";
        default:
            return "UNKNOWN";
    }
}

static const char *avatar_state_name(app_avatar_state_t state)
{
    switch (state)
    {
        case APP_AVATAR_STATE_STANDBY:
            return "STANDBY";
        case APP_AVATAR_STATE_GREETING:
            return "GREETING";
        case APP_AVATAR_STATE_DETECTING:
            return "DETECTING";
        case APP_AVATAR_STATE_DETECTED:
            return "DETECTED";
        case APP_AVATAR_STATE_LISTENING:
            return "LISTENING";
        case APP_AVATAR_STATE_ANALYZING:
            return "ANALYZING";
        case APP_AVATAR_STATE_SPEAKING:
            return "SPEAKING";
        case APP_AVATAR_STATE_ERROR:
            return "ERROR";
        default:
            return "UNKNOWN";
    }
}

static bool mood_to_avatar_state(app_companion_mood_t mood, app_avatar_state_t *state)
{
    switch (mood)
    {
        case APP_COMPANION_MOOD_IDLE:
            *state = APP_AVATAR_STATE_STANDBY;
            return true;
        case APP_COMPANION_MOOD_CURIOUS:
            *state = APP_AVATAR_STATE_DETECTING;
            return true;
        case APP_COMPANION_MOOD_HAPPY_TO_SEE_YOU:
            *state = APP_AVATAR_STATE_DETECTED;
            return true;
        case APP_COMPANION_MOOD_ATTENTIVE:
            *state = APP_AVATAR_STATE_DETECTING;
            return true;
        case APP_COMPANION_MOOD_SLEEPY:
            *state = APP_AVATAR_STATE_STANDBY;
            return true;
        case APP_COMPANION_MOOD_ERROR:
            *state = APP_AVATAR_STATE_ERROR;
            return true;
        case APP_COMPANION_MOOD_BUSY_MENU:
        default:
            return false;
    }
}

static void maybe_drive_avatar(app_companion_mood_t mood)
{
    app_avatar_state_t avatar_state;
    int64_t now_us;

#if CONFIG_APP_COMPANION_MOOD_SHADOW_MODE
    ESP_LOGI(TAG, "mood avatar drive disabled: shadow mode");
    return;
#endif

#if !CONFIG_APP_COMPANION_MOOD_DRIVES_AVATAR
    ESP_LOGI(TAG, "mood avatar drive disabled: config off");
    return;
#endif

    if (!mood_to_avatar_state(mood, &avatar_state))
    {
        ESP_LOGI(TAG, "mood avatar skipped: busy menu");
        return;
    }

    ESP_LOGI(TAG,
             "mood avatar mapping: %s -> %s",
             app_companion_mood_to_string(mood),
             avatar_state_name(avatar_state));

    if (!app_companion_screen_policy_can_mood_drive_avatar())
    {
        ESP_LOGI(TAG, "mood avatar skipped: protected screen");
        return;
    }

    if (s_have_last_avatar_state && s_last_avatar_state == avatar_state)
    {
        ESP_LOGI(TAG, "mood avatar skipped: same state");
        return;
    }

    now_us = esp_timer_get_time();
    if (s_last_avatar_update_us > 0 &&
        now_us - s_last_avatar_update_us <
            ((int64_t)CONFIG_APP_COMPANION_MOOD_AVATAR_MIN_UPDATE_INTERVAL_MS * 1000))
    {
        ESP_LOGI(TAG, "mood avatar skipped: min update interval");
        return;
    }

    app_avatar_controller_set_state(avatar_state);
    s_last_avatar_state = avatar_state;
    s_have_last_avatar_state = true;
    s_last_avatar_update_us = now_us;
    ESP_LOGI(TAG, "mood avatar applied: %s", avatar_state_name(avatar_state));
}

static void apply_mood(app_companion_mood_t mood, const char *reason)
{
    app_companion_mood_t previous = s_mood;

    s_mood = mood;

    if (previous == mood)
    {
        ESP_LOGI(TAG, "mood unchanged: %s reason=%s", app_companion_mood_to_string(mood), reason);
    }
    else
    {
        ESP_LOGI(TAG, "mood transition: %s -> %s reason=%s", app_companion_mood_to_string(previous), app_companion_mood_to_string(mood), reason);
    }

    maybe_drive_avatar(mood);
}

static void left_idle_timer_cb(void *arg)
{
    (void)arg;

    if (!s_started || s_person_present || s_mood != APP_COMPANION_MOOD_CURIOUS)
    {
        return;
    }

    apply_mood(APP_COMPANION_MOOD_IDLE, "person left timeout");
}

static void stop_left_idle_timer(void)
{
    if (s_left_idle_timer && esp_timer_is_active(s_left_idle_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_left_idle_timer));
    }
}

static void start_left_idle_timer(void)
{
    if (!s_left_idle_timer)
    {
        return;
    }

    stop_left_idle_timer();
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_once(
        s_left_idle_timer,
        APP_COMPANION_MOOD_LEFT_TO_IDLE_MS * 1000ULL));
}

void app_companion_mood_init(void)
{
#ifdef CONFIG_APP_COMPANION_MOOD_ENGINE
    if (s_initialized)
    {
        return;
    }

    const esp_timer_create_args_t timer_args = {
        .callback = left_idle_timer_cb,
        .name = "companion_mood",
    };

    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_create(&timer_args, &s_left_idle_timer));
    s_initialized = true;
    ESP_LOGI(TAG, "Companion mood engine initialized shadow_mode=%d", CONFIG_APP_COMPANION_MOOD_SHADOW_MODE);
#endif
}

void app_companion_mood_start(void)
{
#ifdef CONFIG_APP_COMPANION_MOOD_ENGINE
    app_companion_mood_init();
    s_started = true;
    s_person_present = false;
    s_have_last_avatar_state = false;
    s_last_avatar_update_us = 0;
    stop_left_idle_timer();
    apply_mood(APP_COMPANION_MOOD_IDLE, "start");
#endif
}

void app_companion_mood_on_event(app_companion_event_t event)
{
#ifdef CONFIG_APP_COMPANION_MOOD_ENGINE
    if (!s_started)
    {
        app_companion_mood_start();
    }

    switch (event)
    {
        case APP_COMPANION_EVENT_PERSON_APPEARED:
            s_person_present = true;
            stop_left_idle_timer();
            apply_mood(APP_COMPANION_MOOD_HAPPY_TO_SEE_YOU, "person appeared");
            break;
        case APP_COMPANION_EVENT_PERSON_STILL_PRESENT:
            s_person_present = true;
            stop_left_idle_timer();
            apply_mood(APP_COMPANION_MOOD_ATTENTIVE, "person still present");
            break;
        case APP_COMPANION_EVENT_PERSON_LEFT:
            s_person_present = false;
            apply_mood(APP_COMPANION_MOOD_CURIOUS, "person left");
            start_left_idle_timer();
            break;
        case APP_COMPANION_EVENT_MENU_OPENED:
            apply_mood(APP_COMPANION_MOOD_BUSY_MENU, "menu opened");
            break;
        case APP_COMPANION_EVENT_MENU_IDLE:
            apply_mood(s_person_present ? APP_COMPANION_MOOD_ATTENTIVE : APP_COMPANION_MOOD_IDLE, "menu idle");
            break;
        case APP_COMPANION_EVENT_TASK_STARTED:
            apply_mood(APP_COMPANION_MOOD_ATTENTIVE, "task started");
            break;
        case APP_COMPANION_EVENT_TASK_STOPPED:
            apply_mood(s_person_present ? APP_COMPANION_MOOD_ATTENTIVE : APP_COMPANION_MOOD_IDLE, "task stopped");
            break;
        case APP_COMPANION_EVENT_ALARM_SUPPRESSED:
            apply_mood(APP_COMPANION_MOOD_ATTENTIVE, "alarm suppressed");
            break;
        case APP_COMPANION_EVENT_ERROR:
            apply_mood(APP_COMPANION_MOOD_ERROR, "error");
            break;
        default:
            ESP_LOGW(TAG, "Unhandled companion event %d", event);
            break;
    }
#else
    (void)event;
#endif
}

app_companion_mood_t app_companion_mood_get(void)
{
    return s_mood;
}
