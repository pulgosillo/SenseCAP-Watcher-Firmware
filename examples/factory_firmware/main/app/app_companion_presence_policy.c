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
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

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
static bool s_absent_suppress_logged;
static app_companion_presence_reaction_t s_last_reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;
static int64_t s_last_seen_us;
static int64_t s_last_alert_us;
static esp_timer_handle_t s_presence_timer;
static portMUX_TYPE s_presence_lock = portMUX_INITIALIZER_UNLOCKED;

static const char *presence_state_name(bool present)
{
    return present ? "PRESENT" : "ABSENT";
}

static const char *presence_reaction_name(app_companion_presence_reaction_t reaction)
{
    switch (reaction)
    {
        case APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE:
            return "NEW_PRESENCE";
        case APP_COMPANION_PRESENCE_REACTION_STILL_PRESENT:
            return "STILL_PRESENT";
        case APP_COMPANION_PRESENCE_REACTION_SUPPRESSED_BY_INTERVAL:
            return "SUPPRESSED_BY_INTERVAL";
        default:
            return "UNKNOWN";
    }
}

static void update_absence_timeout(int64_t now_us)
{
    int64_t absence_timeout_us = (int64_t)CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS * 1000;
    int64_t last_seen_us = 0;
    int64_t elapsed_us = 0;
    bool was_present = false;
    bool publish_left = false;
    bool log_absent_suppressed = false;

    portENTER_CRITICAL(&s_presence_lock);
    was_present = s_person_present;
    last_seen_us = s_last_seen_us;
    if (last_seen_us > 0)
    {
        elapsed_us = now_us - last_seen_us;
    }

    if (!s_person_present || s_last_seen_us == 0 || absence_timeout_us <= 0)
    {
        if (!s_person_present && !s_absent_suppress_logged)
        {
            s_absent_suppress_logged = true;
            log_absent_suppressed = true;
        }
    }
    else if (elapsed_us > absence_timeout_us)
    {
        publish_left = true;
        s_person_present = false;
        s_last_detection_allowed_alert = false;
        s_absent_suppress_logged = false;
    }
    portEXIT_CRITICAL(&s_presence_lock);

    ESP_LOGD(TAG,
             "absence timer check: state=%s last_seen=%" PRId64 " elapsed=%" PRId64 " ms timeout=%d ms",
             presence_state_name(was_present),
             last_seen_us,
             elapsed_us / 1000,
             CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS);

    if (publish_left)
    {
        ESP_LOGI(TAG,
                 "transition PRESENT -> ABSENT, publishing PERSON_LEFT: elapsed=%" PRId64 " ms timeout=%d ms",
                 elapsed_us / 1000,
                 CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS);
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_PERSON_LEFT, "presence absence timeout");
    }
    else if (log_absent_suppressed)
    {
        ESP_LOGI(TAG, "already ABSENT, suppressing PERSON_LEFT");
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
    s_absent_suppress_logged = false;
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
    s_absent_suppress_logged = false;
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
    int64_t previous_last_seen_us = 0;
    int64_t last_alert_us = 0;
    bool was_present = false;
    bool publish_appeared = false;
    bool publish_still_present = false;
    bool min_interval_suppressed = false;
    app_companion_presence_reaction_t reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;

    if (!companion_presence_context_active())
    {
        ESP_LOGI(TAG, "presence policy bypassed outside companion autorun context; alert allowed");
        s_last_detection_allowed_alert = true;
        s_last_reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;
        return;
    }

    portENTER_CRITICAL(&s_presence_lock);
    was_present = s_person_present;
    previous_last_seen_us = s_last_seen_us;
    last_alert_us = s_last_alert_us;
    s_last_seen_us = now_us;
    s_absent_suppress_logged = false;

    if (!s_person_present)
    {
        publish_appeared = true;
        s_person_present = true;
        s_last_alert_us = now_us;
        s_last_detection_allowed_alert = true;
        s_last_reaction = APP_COMPANION_PRESENCE_REACTION_NEW_PRESENCE;
        reaction = s_last_reaction;
    }
    else if (s_last_alert_us != 0 && min_alert_interval_us > 0 && now_us - s_last_alert_us < min_alert_interval_us)
    {
        publish_still_present = true;
        min_interval_suppressed = true;
        s_last_detection_allowed_alert = false;
        s_last_reaction = APP_COMPANION_PRESENCE_REACTION_SUPPRESSED_BY_INTERVAL;
        reaction = s_last_reaction;
    }
    else
    {
        publish_still_present = true;
        s_last_detection_allowed_alert = false;
        s_last_reaction = APP_COMPANION_PRESENCE_REACTION_STILL_PRESENT;
        reaction = s_last_reaction;
    }
    portEXIT_CRITICAL(&s_presence_lock);

    ESP_LOGI(TAG,
             "detection received: state_before=%s previous_last_seen=%" PRId64 " new_last_seen=%" PRId64 " reaction=%s",
             presence_state_name(was_present),
             previous_last_seen_us,
             now_us,
             presence_reaction_name(reaction));

    if (publish_appeared)
    {
        ESP_LOGI(TAG, "transition ABSENT -> PRESENT, publishing PERSON_APPEARED");
        ESP_LOGI(TAG, "new presence: detected gesture allowed");
        ESP_LOGI(TAG, "alert allowed");
        ESP_LOGI(TAG, "first alert allowed");
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_PERSON_APPEARED, "presence detected");
        return;
    }

    if (publish_still_present)
    {
        if (min_interval_suppressed)
        {
            ESP_LOGI(TAG,
                     "still PRESENT, no PERSON_APPEARED; alert suppressed by min interval: elapsed=%" PRId64 " ms min_interval=%d ms",
                     (now_us - last_alert_us) / 1000,
                     CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS);
            ESP_LOGI(TAG, "repeated presence: detected gesture suppressed");
            app_companion_events_publish_with_reason(APP_COMPANION_EVENT_PERSON_STILL_PRESENT, "presence min interval");
            app_companion_events_publish_with_reason(APP_COMPANION_EVENT_ALARM_SUPPRESSED, "presence min interval");
            return;
        }

        ESP_LOGI(TAG, "still PRESENT, no PERSON_APPEARED");
        ESP_LOGI(TAG, "person still present; repeated alert suppressed");
        ESP_LOGI(TAG, "person still present; keeping detecting loop, detected gesture suppressed");
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_PERSON_STILL_PRESENT, "presence repeated");
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_ALARM_SUPPRESSED, "presence repeated");
    }
}

void app_companion_presence_dump_state(const char *reason)
{
    bool present;
    bool alert_allowed;
    app_companion_presence_reaction_t reaction;
    int64_t last_seen_us;
    int64_t last_alert_us;

    portENTER_CRITICAL(&s_presence_lock);
    present = s_person_present;
    alert_allowed = s_last_detection_allowed_alert;
    reaction = s_last_reaction;
    last_seen_us = s_last_seen_us;
    last_alert_us = s_last_alert_us;
    portEXIT_CRITICAL(&s_presence_lock);

    ESP_LOGI(TAG,
             "presence state dump reason=%s running=%d state=%s last_seen=%" PRId64 " last_alert=%" PRId64 " alert_allowed=%d reaction=%s",
             reason ? reason : "none",
             s_running,
             presence_state_name(present),
             last_seen_us,
             last_alert_us,
             alert_allowed,
             presence_reaction_name(reaction));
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
    bool present;
    int64_t last_seen_us;
    int64_t now_us;
    int64_t absence_timeout_us = (int64_t)CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS * 1000;

    if (!companion_presence_context_active())
    {
        return false;
    }

    now_us = esp_timer_get_time();
    portENTER_CRITICAL(&s_presence_lock);
    present = s_person_present;
    last_seen_us = s_last_seen_us;
    portEXIT_CRITICAL(&s_presence_lock);

    if (present && last_seen_us > 0 && absence_timeout_us > 0 && now_us - last_seen_us > absence_timeout_us)
    {
        ESP_LOGD(TAG,
                 "presence query sees stale PRESENT state without publishing PERSON_LEFT: elapsed=%" PRId64 " ms timeout=%d ms",
                 (now_us - last_seen_us) / 1000,
                 CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS);
        return false;
    }

    return present;
}

#else

void app_companion_presence_policy_init(void) {}
void app_companion_presence_policy_start(void) {}
void app_companion_presence_policy_stop(void) {}
void app_companion_presence_policy_on_detection(void) {}
void app_companion_presence_dump_state(const char *reason)
{
    (void)reason;
}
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
