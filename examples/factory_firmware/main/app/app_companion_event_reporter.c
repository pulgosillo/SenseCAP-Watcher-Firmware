#include "app_companion_event_reporter.h"

#include "sdkconfig.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#ifdef CONFIG_APP_COMPANION_MOOD_ENGINE
#include "app_companion_mood.h"
#endif

#ifndef CONFIG_APP_COMPANION_EVENT_REPORTER
#define CONFIG_APP_COMPANION_EVENT_REPORTER 0
#endif

#ifndef CONFIG_APP_COMPANION_EVENT_REPORTER_URL
#define CONFIG_APP_COMPANION_EVENT_REPORTER_URL "http://192.168.0.18:8088/api/watcher/events"
#endif

#ifndef CONFIG_APP_COMPANION_EVENT_REPORTER_TIMEOUT_MS
#define CONFIG_APP_COMPANION_EVENT_REPORTER_TIMEOUT_MS 1500
#endif

#ifndef CONFIG_APP_COMPANION_EVENT_REPORTER_QUEUE_SIZE
#define CONFIG_APP_COMPANION_EVENT_REPORTER_QUEUE_SIZE 8
#endif

#ifndef CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_STILL_PRESENT
#define CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_STILL_PRESENT 0
#endif

#ifndef CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_SUPPRESSED_ALARMS
#define CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_SUPPRESSED_ALARMS 0
#endif

#define APP_COMPANION_EVENT_REPORTER_TASK_STACK_SIZE 4096
#define APP_COMPANION_EVENT_REPORTER_TASK_PRIORITY 3
#define APP_COMPANION_EVENT_REPORTER_REASON_SIZE 96

#if CONFIG_APP_COMPANION_EVENT_REPORTER
static const char *TAG = "app_companion_event_reporter";

typedef struct {
    app_companion_event_t event;
    char reason[APP_COMPANION_EVENT_REPORTER_REASON_SIZE];
    bool has_reason;
} app_companion_event_report_t;

static QueueHandle_t s_queue;
static TaskHandle_t s_task;
static bool s_initialized;
static volatile bool s_running;

static bool should_report_event(app_companion_event_t event)
{
    switch (event)
    {
        case APP_COMPANION_EVENT_PERSON_APPEARED:
        case APP_COMPANION_EVENT_PERSON_LEFT:
        case APP_COMPANION_EVENT_MENU_OPENED:
        case APP_COMPANION_EVENT_MENU_IDLE:
        case APP_COMPANION_EVENT_TASK_STARTED:
        case APP_COMPANION_EVENT_TASK_STOPPED:
        case APP_COMPANION_EVENT_ERROR:
            return true;
        case APP_COMPANION_EVENT_PERSON_STILL_PRESENT:
            return CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_STILL_PRESENT;
        case APP_COMPANION_EVENT_ALARM_SUPPRESSED:
            return CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_SUPPRESSED_ALARMS;
        default:
            return false;
    }
}

static char *build_json(const app_companion_event_report_t *item)
{
    char *json_str = NULL;
    cJSON *root = cJSON_CreateObject();
    if (!root)
    {
        return NULL;
    }

    cJSON_AddStringToObject(root, "device_id", "sensecap-watcher");
    cJSON_AddStringToObject(root, "event", app_companion_event_to_string(item->event));

#ifdef CONFIG_APP_COMPANION_MOOD_ENGINE
    cJSON_AddStringToObject(root, "mood", app_companion_mood_to_string(app_companion_mood_get()));
#else
    cJSON_AddNullToObject(root, "mood");
#endif

    cJSON_AddStringToObject(root, "source", "companion");
    cJSON_AddNumberToObject(root, "uptime_ms", (double)(esp_timer_get_time() / 1000));
    if (item->has_reason)
    {
        cJSON_AddStringToObject(root, "reason", item->reason);
    }
    else
    {
        cJSON_AddNullToObject(root, "reason");
    }
    cJSON_AddItemToObject(root, "payload", cJSON_CreateObject());

    json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json_str;
}

static esp_err_t post_json_once(const char *json_str, int *status_code)
{
    esp_err_t err;
    esp_http_client_config_t config = {
        .url = CONFIG_APP_COMPANION_EVENT_REPORTER_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = CONFIG_APP_COMPANION_EVENT_REPORTER_TIMEOUT_MS,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        return ESP_ERR_NO_MEM;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, json_str, strlen(json_str));

    err = esp_http_client_perform(client);
    *status_code = esp_http_client_get_status_code(client);

    esp_http_client_cleanup(client);
    return err;
}

static void post_report(const app_companion_event_report_t *item)
{
    char *json_str = build_json(item);
    if (!json_str)
    {
        ESP_LOGE(TAG, "POST failed: json allocation failed");
        return;
    }

    ESP_LOGI(TAG, "POST start event=%s", app_companion_event_to_string(item->event));

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        int status_code = 0;
        esp_err_t err = post_json_once(json_str, &status_code);
        if (err == ESP_OK && status_code >= 200 && status_code < 300)
        {
            ESP_LOGI(TAG, "POST success status=%d", status_code);
            free(json_str);
            return;
        }

        ESP_LOGW(TAG,
                 "POST failed attempt=%d err=%s status=%d",
                 attempt + 1,
                 esp_err_to_name(err),
                 status_code);
    }

    free(json_str);
}

static void reporter_task(void *arg)
{
    (void)arg;

    while (s_running)
    {
        app_companion_event_report_t item;
        if (xQueueReceive(s_queue, &item, pdMS_TO_TICKS(500)) == pdTRUE)
        {
            post_report(&item);
        }
    }

    s_task = NULL;
    vTaskDelete(NULL);
}
#endif

void app_companion_event_reporter_init(void)
{
#if CONFIG_APP_COMPANION_EVENT_REPORTER
    if (s_initialized)
    {
        return;
    }

    s_queue = xQueueCreate(CONFIG_APP_COMPANION_EVENT_REPORTER_QUEUE_SIZE,
                           sizeof(app_companion_event_report_t));
    if (!s_queue)
    {
        ESP_LOGE(TAG, "reporter init failed: queue allocation failed");
        return;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "reporter initialized queue_size=%d timeout_ms=%d",
             CONFIG_APP_COMPANION_EVENT_REPORTER_QUEUE_SIZE,
             CONFIG_APP_COMPANION_EVENT_REPORTER_TIMEOUT_MS);
    ESP_LOGI(TAG, "backend URL: %s", CONFIG_APP_COMPANION_EVENT_REPORTER_URL);
#endif
}

void app_companion_event_reporter_start(void)
{
#if CONFIG_APP_COMPANION_EVENT_REPORTER
    app_companion_event_reporter_init();

    if (!s_initialized || s_running)
    {
        return;
    }

    s_running = true;
    if (xTaskCreate(reporter_task,
                    "companion_http",
                    APP_COMPANION_EVENT_REPORTER_TASK_STACK_SIZE,
                    NULL,
                    APP_COMPANION_EVENT_REPORTER_TASK_PRIORITY,
                    &s_task) != pdPASS)
    {
        s_running = false;
        ESP_LOGE(TAG, "reporter start failed: task allocation failed");
        return;
    }

    ESP_LOGI(TAG, "reporter started");
#endif
}

void app_companion_event_reporter_stop(void)
{
#if CONFIG_APP_COMPANION_EVENT_REPORTER
    s_running = false;
    ESP_LOGI(TAG, "reporter stopped");
#endif
}

bool app_companion_event_reporter_is_running(void)
{
#if CONFIG_APP_COMPANION_EVENT_REPORTER
    return s_running;
#else
    return false;
#endif
}

void app_companion_event_reporter_on_event(app_companion_event_t event, const char *reason)
{
#if CONFIG_APP_COMPANION_EVENT_REPORTER
    app_companion_event_report_t item = { 0 };

    if (!should_report_event(event))
    {
        ESP_LOGI(TAG, "event skipped by config event=%s", app_companion_event_to_string(event));
        return;
    }

    if (!s_running || !s_queue)
    {
        ESP_LOGW(TAG, "event dropped: reporter not running event=%s", app_companion_event_to_string(event));
        return;
    }

    item.event = event;
    if (reason && reason[0] != '\0')
    {
        item.has_reason = true;
        snprintf(item.reason, sizeof(item.reason), "%s", reason);
    }

    if (xQueueSend(s_queue, &item, 0) != pdTRUE)
    {
        ESP_LOGW(TAG, "event dropped because queue full event=%s", app_companion_event_to_string(event));
        return;
    }

    ESP_LOGI(TAG, "event queued event=%s", app_companion_event_to_string(event));
#else
    (void)event;
    (void)reason;
#endif
}
