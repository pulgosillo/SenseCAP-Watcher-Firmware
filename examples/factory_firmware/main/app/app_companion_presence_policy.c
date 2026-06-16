#include "app_companion_presence_policy.h"

#include "sdkconfig.h"

#if defined(CONFIG_APP_COMPANION_SCREEN_POLICY) && defined(CONFIG_APP_COMPANION_PRESENCE_HYSTERESIS)

#include <inttypes.h>

#include "app_companion_autorun.h"
#include "app_companion_events.h"
#include "app_companion_screen_policy.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

#ifndef CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS
#define CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS 8000
#endif

#ifndef CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS
#define CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS 30000
#endif

#ifndef CONFIG_APP_COMPANION_SUPPRESS_REPEATED_ALARM
#define CONFIG_APP_COMPANION_SUPPRESS_REPEATED_ALARM 1
#endif

#define APP_COMPANION_PRESENCE_TIMER_MS 1000

static const char *TAG = "app_companion_presence";

static bool s_running;
static bool s_person_present;
static bool s_last_detection_allowed_alert;
static app_companion_presence_reaction_t s_last_reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;
static int64_t s_last_seen_us;
static int64_t s_last_alert_us;
static esp_timer_handle_t s_presence_timer;

static void update_absence_timeout(int64_t now_us)
{
    int64_t absence_timeout_us = (int64_t)CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS * 1000;

    if (!s_person_present || s_last_seen_us == 0 || absence_timeout_us <= 0)
    {
        return;
    }

    if (now_us - s_last_seen_us > absence_timeout_us)
    {
        s_person_present = false;
        ESP_LOGI(TAG,
                 "person absent after timeout: elapsed=%" PRId64 " ms timeout=%d ms",
                 (now_us - s_last_seen_us) / 1000,
                 CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS);
        ESP_LOGI(TAG, "person absent; next detection may trigger detected gesture");
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_PERSON_LEFT, "presence absence timeout");
    }
}

static bool companion_presence_context_active(void)
{
    return s_running &&
           app_companion_screen_policy_is_running() &&
           app_companion_autorun_is_running();
}

static void presence_timer_cb(void *arg)
{
    (void)arg;

    if (!s_running)
    {
        return;
    }

    update_absence_timeout(esp_timer_get_time());
}

void app_companion_presence_policy_init(void)
{
    if (s_presence_timer)
    {
        return;
    }

    const esp_timer_create_args_t timer_args = {
        .callback = presence_timer_cb,
        .name = "companion_presence",
    };

    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_create(&timer_args, &s_presence_timer));
}

void app_companion_presence_policy_start(void)
{
    app_companion_presence_policy_init();

    s_running = true;
    s_person_present = false;
    s_last_detection_allowed_alert = false;
    s_last_reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;
    s_last_seen_us = 0;
    s_last_alert_us = 0;

    if (s_presence_timer && esp_timer_is_active(s_presence_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_presence_timer));
    }

    ESP_LOGI(TAG,
             "Starting companion presence policy: absence_timeout=%d ms min_alert_interval=%d ms suppress_repeated=%d",
             CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS,
             CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS,
             CONFIG_APP_COMPANION_SUPPRESS_REPEATED_ALARM);

    if (s_presence_timer)
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_periodic(
            s_presence_timer,
            APP_COMPANION_PRESENCE_TIMER_MS * 1000ULL));
    }
}

void app_companion_presence_policy_stop(void)
{
    s_running = false;
    s_person_present = false;
    s_last_detection_allowed_alert = false;
    s_last_reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;
    s_last_seen_us = 0;
    s_last_alert_us = 0;

    if (s_presence_timer && esp_timer_is_active(s_presence_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_presence_timer));
    }

    ESP_LOGI(TAG, "Stopping companion presence policy");
}

void app_companion_presence_policy_on_detection(void)
{
    int64_t now_us = esp_timer_get_time();
    int64_t min_alert_interval_us = (int64_t)CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS * 1000;

    s_last_detection_allowed_alert = true;
    s_last_reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;

    if (!companion_presence_context_active())
    {
        ESP_LOGI(TAG, "presence policy bypassed outside companion autorun context; alert allowed");
        return;
    }

    update_absence_timeout(now_us);

    if (s_last_alert_us != 0 && min_alert_interval_us > 0 && now_us - s_last_alert_us < min_alert_interval_us)
    {
        s_last_detection_allowed_alert = false;
        s_last_reaction = APP_COMPANION_PRESENCE_REACTION_SUPPRESSED_BY_INTERVAL;
        s_last_seen_us = now_us;
        s_person_present = true;
        ESP_LOGI(TAG,
                 "alert suppressed by min interval: elapsed=%" PRId64 " ms min_interval=%d ms",
                 (now_us - s_last_alert_us) / 1000,
                 CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS);
        ESP_LOGI(TAG, "repeated presence: detected gesture suppressed");
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_PERSON_STILL_PRESENT, "presence min interval");
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_ALARM_SUPPRESSED, "presence min interval");
        return;
    }

    if (!s_person_present)
    {
        s_person_present = true;
        s_last_seen_us = now_us;
        s_last_alert_us = now_us;
        s_last_detection_allowed_alert = true;
        s_last_reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;
        ESP_LOGI(TAG, "person became present");
        ESP_LOGI(TAG, "new presence: detected gesture allowed");
        ESP_LOGI(TAG, "alert allowed");
        ESP_LOGI(TAG, "first alert allowed");
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_PERSON_APPEARED, "presence detected");
        return;
    }

    s_last_seen_us = now_us;
    s_last_detection_allowed_alert = false;
    s_last_reaction = APP_COMPANION_PRESENCE_REACTION_STILL_PRESENT;
    ESP_LOGI(TAG, "person still present; repeated alert suppressed");
    ESP_LOGI(TAG, "person still present; keeping detecting loop, detected gesture suppressed");
    app_companion_events_publish_with_reason(APP_COMPANION_EVENT_PERSON_STILL_PRESENT, "presence repeated");
    app_companion_events_publish_with_reason(APP_COMPANION_EVENT_ALARM_SUPPRESSED, "presence repeated");
}

bool app_companion_presence_policy_should_allow_alert(void)
{
    return s_last_detection_allowed_alert;
}

bool app_companion_presence_policy_should_suppress_repeated_alarm(void)
{
    if (!CONFIG_APP_COMPANION_SUPPRESS_REPEATED_ALARM)
    {
        return false;
    }

    if (!companion_presence_context_active())
    {
        return false;
    }

    return !s_last_detection_allowed_alert;
}

bool app_companion_presence_should_suppress_detected_visual(void)
{
    if (!companion_presence_context_active())
    {
        return false;
    }

    return s_last_reaction == APP_COMPANION_PRESENCE_REACTION_STILL_PRESENT ||
           s_last_reaction == APP_COMPANION_PRESENCE_REACTION_SUPPRESSED_BY_INTERVAL;
}

bool app_companion_presence_should_allow_alarm_event(void)
{
    return !app_companion_presence_should_suppress_detected_visual();
}

app_companion_presence_reaction_t app_companion_presence_policy_last_reaction(void)
{
    return s_last_reaction;
}

bool app_companion_presence_policy_is_person_present(void)
{
    if (!companion_presence_context_active())
    {
        return false;
    }

    update_absence_timeout(esp_timer_get_time());
    return s_person_present;
}

#else

void app_companion_presence_policy_init(void) {}
void app_companion_presence_policy_start(void) {}
void app_companion_presence_policy_stop(void) {}
void app_companion_presence_policy_on_detection(void) {}
bool app_companion_presence_policy_should_allow_alert(void)
{
    return true;
}

bool app_companion_presence_policy_should_suppress_repeated_alarm(void)
{
    return false;
}

bool app_companion_presence_should_suppress_detected_visual(void)
{
    return false;
}

bool app_companion_presence_should_allow_alarm_event(void)
{
    return true;
}

app_companion_presence_reaction_t app_companion_presence_policy_last_reaction(void)
{
    return APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;
}

bool app_companion_presence_policy_is_person_present(void)
{
    return false;
}

#endif
