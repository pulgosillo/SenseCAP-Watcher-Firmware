#include "app_companion_events.h"

#include "sdkconfig.h"

#include <stdbool.h>
#include <stddef.h>

#include "esp_log.h"

#ifdef CONFIG_APP_COMPANION_EVENT_BUS
#include "app_companion_mood.h"
#endif
#ifdef CONFIG_APP_COMPANION_EVENT_REPORTER
#include "app_companion_event_reporter.h"
#endif

static const char *TAG = "app_companion_events";

typedef enum {
    APP_COMPANION_PERSON_STATE_UNKNOWN = 0,
    APP_COMPANION_PERSON_STATE_ABSENT,
    APP_COMPANION_PERSON_STATE_PRESENT,
} app_companion_person_state_t;

typedef enum {
    APP_COMPANION_TASK_STATE_UNKNOWN = 0,
    APP_COMPANION_TASK_STATE_INACTIVE,
    APP_COMPANION_TASK_STATE_ACTIVE,
} app_companion_task_state_t;

typedef enum {
    APP_COMPANION_MENU_STATE_UNKNOWN = 0,
    APP_COMPANION_MENU_STATE_NOT_MENU,
    APP_COMPANION_MENU_STATE_MENU_ACTIVE,
    APP_COMPANION_MENU_STATE_MENU_IDLE,
} app_companion_menu_state_t;

#ifndef CONFIG_APP_COMPANION_EVENT_DEDUP
#define CONFIG_APP_COMPANION_EVENT_DEDUP 1
#endif

static bool s_initialized;
static bool s_person_still_present_published;
static app_companion_person_state_t s_person_state = APP_COMPANION_PERSON_STATE_UNKNOWN;
static app_companion_task_state_t s_task_state = APP_COMPANION_TASK_STATE_UNKNOWN;
static app_companion_menu_state_t s_menu_state = APP_COMPANION_MENU_STATE_UNKNOWN;

const char *app_companion_event_to_string(app_companion_event_t event)
{
    switch (event)
    {
        case APP_COMPANION_EVENT_PERSON_APPEARED:
            return "PERSON_APPEARED";
        case APP_COMPANION_EVENT_PERSON_STILL_PRESENT:
            return "PERSON_STILL_PRESENT";
        case APP_COMPANION_EVENT_PERSON_LEFT:
            return "PERSON_LEFT";
        case APP_COMPANION_EVENT_MENU_OPENED:
            return "MENU_OPENED";
        case APP_COMPANION_EVENT_MENU_IDLE:
            return "MENU_IDLE";
        case APP_COMPANION_EVENT_TASK_STARTED:
            return "TASK_STARTED";
        case APP_COMPANION_EVENT_TASK_STOPPED:
            return "TASK_STOPPED";
        case APP_COMPANION_EVENT_ALARM_SUPPRESSED:
            return "ALARM_SUPPRESSED";
        case APP_COMPANION_EVENT_ERROR:
            return "ERROR";
        default:
            return "UNKNOWN";
    }
}

static bool should_accept_event(app_companion_event_t event)
{
#if CONFIG_APP_COMPANION_EVENT_DEDUP
    switch (event)
    {
        case APP_COMPANION_EVENT_PERSON_APPEARED:
            if (s_person_state == APP_COMPANION_PERSON_STATE_PRESENT)
            {
                ESP_LOGI(TAG, "event dedup suppressed: PERSON_APPEARED already present");
                return false;
            }
            s_person_state = APP_COMPANION_PERSON_STATE_PRESENT;
            s_person_still_present_published = false;
            return true;

        case APP_COMPANION_EVENT_PERSON_STILL_PRESENT:
            s_person_state = APP_COMPANION_PERSON_STATE_PRESENT;
            if (s_person_still_present_published)
            {
                ESP_LOGI(TAG, "event dedup suppressed: PERSON_STILL_PRESENT already present");
                return false;
            }
            s_person_still_present_published = true;
            return true;

        case APP_COMPANION_EVENT_PERSON_LEFT:
            if (s_person_state == APP_COMPANION_PERSON_STATE_ABSENT)
            {
                ESP_LOGI(TAG, "event dedup suppressed: PERSON_LEFT already absent");
                return false;
            }
            s_person_state = APP_COMPANION_PERSON_STATE_ABSENT;
            s_person_still_present_published = false;
            return true;

        case APP_COMPANION_EVENT_TASK_STARTED:
            if (s_task_state == APP_COMPANION_TASK_STATE_ACTIVE)
            {
                ESP_LOGI(TAG, "event dedup suppressed: TASK_STARTED already active");
                return false;
            }
            s_task_state = APP_COMPANION_TASK_STATE_ACTIVE;
            return true;

        case APP_COMPANION_EVENT_TASK_STOPPED:
            if (s_task_state == APP_COMPANION_TASK_STATE_INACTIVE)
            {
                ESP_LOGI(TAG, "event dedup suppressed: TASK_STOPPED already inactive");
                return false;
            }
            s_task_state = APP_COMPANION_TASK_STATE_INACTIVE;
            return true;

        case APP_COMPANION_EVENT_MENU_OPENED:
            if (s_menu_state == APP_COMPANION_MENU_STATE_MENU_ACTIVE)
            {
                ESP_LOGI(TAG, "event dedup suppressed: MENU_OPENED already active");
                return false;
            }
            s_menu_state = APP_COMPANION_MENU_STATE_MENU_ACTIVE;
            return true;

        case APP_COMPANION_EVENT_MENU_IDLE:
            if (s_menu_state == APP_COMPANION_MENU_STATE_MENU_IDLE)
            {
                ESP_LOGI(TAG, "event dedup suppressed: MENU_IDLE already idle");
                return false;
            }
            s_menu_state = APP_COMPANION_MENU_STATE_MENU_IDLE;
            return true;

        case APP_COMPANION_EVENT_ERROR:
            s_task_state = APP_COMPANION_TASK_STATE_INACTIVE;
            return true;

        case APP_COMPANION_EVENT_ALARM_SUPPRESSED:
        default:
            return true;
    }
#else
    (void)event;
    return true;
#endif
}

void app_companion_events_init(void)
{
    if (s_initialized)
    {
        return;
    }

    s_initialized = true;
    s_person_still_present_published = false;
    s_person_state = APP_COMPANION_PERSON_STATE_UNKNOWN;
    s_task_state = APP_COMPANION_TASK_STATE_UNKNOWN;
    s_menu_state = APP_COMPANION_MENU_STATE_UNKNOWN;

#ifdef CONFIG_APP_COMPANION_EVENT_BUS
    ESP_LOGI(TAG, "Companion event bus initialized dedup=%d", CONFIG_APP_COMPANION_EVENT_DEDUP);
#ifdef CONFIG_APP_COMPANION_MOOD_ENGINE
    app_companion_mood_init();
    app_companion_mood_start();
#endif
#else
    ESP_LOGD(TAG, "Companion event bus disabled");
#endif
}

void app_companion_events_publish(app_companion_event_t event)
{
    app_companion_events_publish_with_reason(event, NULL);
}

void app_companion_events_publish_with_reason(app_companion_event_t event, const char *reason)
{
#ifdef CONFIG_APP_COMPANION_EVENT_BUS
    if (!s_initialized)
    {
        app_companion_events_init();
    }

    if (!should_accept_event(event))
    {
        return;
    }

    ESP_LOGI(TAG, "event accepted: %s reason=%s", app_companion_event_to_string(event), reason ? reason : "none");

#ifdef CONFIG_APP_COMPANION_MOOD_ENGINE
    app_companion_mood_on_event(event);
#endif
#ifdef CONFIG_APP_COMPANION_EVENT_REPORTER
    app_companion_event_reporter_on_event(event, reason);
#endif
#else
    (void)event;
    (void)reason;
#endif
}
