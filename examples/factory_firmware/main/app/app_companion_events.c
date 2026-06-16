#include "app_companion_events.h"

#include "sdkconfig.h"

#include <stdbool.h>
#include <stddef.h>

#include "esp_log.h"

#ifdef CONFIG_APP_COMPANION_EVENT_BUS
#include "app_companion_mood.h"
#endif

static const char *TAG = "app_companion_events";

static bool s_initialized;

static const char *event_name(app_companion_event_t event)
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

void app_companion_events_init(void)
{
    if (s_initialized)
    {
        return;
    }

    s_initialized = true;

#ifdef CONFIG_APP_COMPANION_EVENT_BUS
    ESP_LOGI(TAG, "Companion event bus initialized");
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

    ESP_LOGI(TAG, "publish event=%s reason=%s", event_name(event), reason ? reason : "none");

#ifdef CONFIG_APP_COMPANION_MOOD_ENGINE
    app_companion_mood_on_event(event);
#endif
#else
    (void)event;
    (void)reason;
#endif
}
