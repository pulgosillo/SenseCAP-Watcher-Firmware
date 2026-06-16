#include "app_companion_autorun.h"

#include "sdkconfig.h"

#ifdef CONFIG_APP_COMPANION_AUTORUN

#include "app_companion_events.h"
#include "data_defs.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "event_loops.h"
#include "tf.h"

static const char *TAG = "app_companion_autorun";

enum {
    APP_COMPANION_AUTORUN_TASK_GESTURE_ID = 0,
    APP_COMPANION_AUTORUN_TASK_PET_ID = 1,
    APP_COMPANION_AUTORUN_TASK_HUMAN_ID = 2,
};

static esp_timer_handle_t s_start_timer;
static bool s_enabled;
static bool s_running;

static uint32_t selected_local_task_id(void)
{
#ifdef CONFIG_APP_COMPANION_AUTORUN_TASK_GESTURE
    return APP_COMPANION_AUTORUN_TASK_GESTURE_ID;
#elif defined(CONFIG_APP_COMPANION_AUTORUN_TASK_PET)
    return APP_COMPANION_AUTORUN_TASK_PET_ID;
#else
    return APP_COMPANION_AUTORUN_TASK_HUMAN_ID;
#endif
}

static const char *selected_local_task_name(uint32_t task_id)
{
    switch (task_id)
    {
        case APP_COMPANION_AUTORUN_TASK_GESTURE_ID:
            return "gesture";
        case APP_COMPANION_AUTORUN_TASK_PET_ID:
            return "pet";
        case APP_COMPANION_AUTORUN_TASK_HUMAN_ID:
            return "human";
        default:
            return "unknown";
    }
}

static bool taskflow_is_busy(void)
{
    int status = TF_STATUS_IDLE;

    if (tf_engine_status_get(&status) != ESP_OK)
    {
        ESP_LOGW(TAG, "Could not read taskflow status; skip autorun");
        return true;
    }

    if (status == TF_STATUS_RUNNING || status == TF_STATUS_STARTING || status == TF_STATUS_PAUSE)
    {
        ESP_LOGI(TAG, "Taskflow already active with status %d; skip autorun", status);
        return true;
    }

    return false;
}

static void start_timer_cb(void *arg)
{
    (void)arg;

    if (!s_enabled)
    {
        ESP_LOGI(TAG, "Autorun disabled before timer fired");
        return;
    }

    if (taskflow_is_busy())
    {
        s_running = false;
        return;
    }

    uint32_t task_id = selected_local_task_id();
    ESP_LOGI(TAG, "Starting local %s task via VIEW_EVENT_TASK_FLOW_START_BY_LOCAL", selected_local_task_name(task_id));
    app_companion_events_publish_with_reason(APP_COMPANION_EVENT_TASK_STARTED, "autorun start");

    esp_err_t ret = esp_event_post_to(app_event_loop_handle,
                                      VIEW_EVENT_BASE,
                                      VIEW_EVENT_TASK_FLOW_START_BY_LOCAL,
                                      &task_id,
                                      sizeof(task_id),
                                      pdMS_TO_TICKS(10000));
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to post local task start event: %s", esp_err_to_name(ret));
        s_running = false;
        return;
    }

    s_running = true;
}

void app_companion_autorun_init(void)
{
    if (s_start_timer)
    {
        return;
    }

    const esp_timer_create_args_t timer_args = {
        .callback = start_timer_cb,
        .name = "companion_autorun",
    };

    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_create(&timer_args, &s_start_timer));
}

void app_companion_autorun_start(void)
{
    app_companion_autorun_init();

    if (!s_start_timer)
    {
        ESP_LOGE(TAG, "Autorun timer is not available");
        return;
    }

    s_enabled = true;
    s_running = false;

    if (esp_timer_is_active(s_start_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_start_timer));
    }

    ESP_LOGI(TAG, "Scheduling local %s task autorun in %d ms",
             selected_local_task_name(selected_local_task_id()),
             CONFIG_APP_COMPANION_AUTORUN_START_DELAY_MS);
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_once(
        s_start_timer,
        (uint64_t)CONFIG_APP_COMPANION_AUTORUN_START_DELAY_MS * 1000ULL));
}

void app_companion_autorun_stop(void)
{
    s_enabled = false;
    s_running = false;

    if (s_start_timer && esp_timer_is_active(s_start_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_start_timer));
    }
}

bool app_companion_autorun_is_running(void)
{
    return s_running;
}

#else

void app_companion_autorun_init(void)
{
}

void app_companion_autorun_start(void)
{
}

void app_companion_autorun_stop(void)
{
}

bool app_companion_autorun_is_running(void)
{
    return false;
}

#endif
