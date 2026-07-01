#include "app_companion_action_poller.h"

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
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER
#define CONFIG_APP_COMPANION_ACTION_POLLER 0
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_URL
#define CONFIG_APP_COMPANION_ACTION_POLLER_URL "http://192.168.0.18:8088/api/watcher/actions/pending?device_id=sensecap-watcher"
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_ACK_URL_BASE
#define CONFIG_APP_COMPANION_ACTION_POLLER_ACK_URL_BASE "http://192.168.0.18:8088/api/watcher/actions"
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_DEVICE_ID
#define CONFIG_APP_COMPANION_ACTION_POLLER_DEVICE_ID "sensecap-watcher"
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_INTERVAL_MS
#define CONFIG_APP_COMPANION_ACTION_POLLER_INTERVAL_MS 5000
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_START_DELAY_MS
#define CONFIG_APP_COMPANION_ACTION_POLLER_START_DELAY_MS 15000
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_TASK_STACK_SIZE
#define CONFIG_APP_COMPANION_ACTION_POLLER_TASK_STACK_SIZE 12288
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_TIMEOUT_MS
#define CONFIG_APP_COMPANION_ACTION_POLLER_TIMEOUT_MS 1500
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_MAX_ACTIONS
#define CONFIG_APP_COMPANION_ACTION_POLLER_MAX_ACTIONS 4
#endif

#ifndef CONFIG_APP_COMPANION_ACTION_POLLER_APPLY_SET_MOOD
#define CONFIG_APP_COMPANION_ACTION_POLLER_APPLY_SET_MOOD 0
#endif

#define APP_COMPANION_ACTION_POLLER_TASK_PRIORITY 3
#define APP_COMPANION_ACTION_POLLER_RESPONSE_SIZE 4096

#if CONFIG_APP_COMPANION_ACTION_POLLER
static const char *TAG = "app_companion_action_poller";

typedef struct {
    char *data;
    size_t len;
    size_t capacity;
    bool truncated;
} app_companion_action_response_t;

static TaskHandle_t s_task;
static bool s_initialized;
static volatile bool s_running;

static const char *json_string_or_empty(const cJSON *object, const char *name)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(value) && value->valuestring ? value->valuestring : "";
}

static const cJSON *json_object_or_null(const cJSON *object, const char *name)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsObject(value) ? value : NULL;
}

static esp_err_t http_response_event_handler(esp_http_client_event_t *evt)
{
    if (evt->event_id != HTTP_EVENT_ON_DATA || !evt->user_data || !evt->data || evt->data_len <= 0)
    {
        return ESP_OK;
    }

    app_companion_action_response_t *response = (app_companion_action_response_t *)evt->user_data;
    if (response->len >= response->capacity - 1)
    {
        response->truncated = true;
        return ESP_OK;
    }

    size_t remaining = response->capacity - response->len - 1;
    size_t copy_len = (size_t)evt->data_len;
    if (copy_len > remaining)
    {
        copy_len = remaining;
        response->truncated = true;
    }

    memcpy(response->data + response->len, evt->data, copy_len);
    response->len += copy_len;
    response->data[response->len] = '\0';
    return ESP_OK;
}

static esp_err_t poll_backend_once(char *response_buffer, size_t response_buffer_size, int *status_code)
{
    app_companion_action_response_t response = {
        .data = response_buffer,
        .len = 0,
        .capacity = response_buffer_size,
        .truncated = false,
    };
    esp_http_client_config_t config = {
        .url = CONFIG_APP_COMPANION_ACTION_POLLER_URL,
        .method = HTTP_METHOD_GET,
        .timeout_ms = CONFIG_APP_COMPANION_ACTION_POLLER_TIMEOUT_MS,
        .event_handler = http_response_event_handler,
        .user_data = &response,
    };

    response_buffer[0] = '\0';

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_http_client_perform(client);
    *status_code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (response.truncated)
    {
        ESP_LOGW(TAG, "poll response truncated at %u bytes", (unsigned)response.len);
    }

    return err;
}

static esp_err_t ack_action_once(const char *action_id, int *status_code)
{
    char url[256];
    char body[96];

    *status_code = 0;
    int url_len = snprintf(url,
                           sizeof(url),
                           "%s/%s/ack",
                           CONFIG_APP_COMPANION_ACTION_POLLER_ACK_URL_BASE,
                           action_id);
    if (url_len < 0 || url_len >= (int)sizeof(url))
    {
        ESP_LOGW(TAG, "ack URL truncated id=%s", action_id);
        ESP_LOGW(TAG,
                 "ack failed id=%s url=%s err=%s status=0 body_len=0",
                 action_id,
                 url,
                 esp_err_to_name(ESP_ERR_INVALID_SIZE));
        return ESP_ERR_INVALID_SIZE;
    }

    int body_len = snprintf(body,
                            sizeof(body),
                            "{\"device_id\":\"%s\"}",
                            CONFIG_APP_COMPANION_ACTION_POLLER_DEVICE_ID);
    if (body_len < 0 || body_len >= (int)sizeof(body))
    {
        ESP_LOGW(TAG, "ack body truncated id=%s url=%s", action_id, url);
        ESP_LOGW(TAG,
                 "ack failed id=%s url=%s err=%s status=0 body_len=%d",
                 action_id,
                 url,
                 esp_err_to_name(ESP_ERR_INVALID_SIZE),
                 body_len);
        return ESP_ERR_INVALID_SIZE;
    }

    ESP_LOGI(TAG, "ack url=%s", url);
    ESP_LOGI(TAG, "ack body_len=%d", body_len);

    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = CONFIG_APP_COMPANION_ACTION_POLLER_TIMEOUT_MS,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        ESP_LOGW(TAG,
                 "ack failed id=%s url=%s err=%s status=%d body_len=%d",
                 action_id,
                 url,
                 esp_err_to_name(ESP_ERR_NO_MEM),
                 *status_code,
                 body_len);
        return ESP_ERR_NO_MEM;
    }

    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, body, strlen(body));

    esp_err_t err = esp_http_client_perform(client);
    *status_code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || *status_code < 200 || *status_code >= 300)
    {
        ESP_LOGW(TAG,
                 "ack failed id=%s url=%s err=%s status=%d body_len=%d",
                 action_id,
                 url,
                 esp_err_to_name(err),
                 *status_code,
                 body_len);
    }

    return err;
}

static void ack_action(const char *action_id)
{
    int status_code = 0;

    ESP_LOGI(TAG, "ack start id=%s", action_id);
    esp_err_t err = ack_action_once(action_id, &status_code);
    if (err == ESP_OK && status_code >= 200 && status_code < 300)
    {
        ESP_LOGI(TAG, "ack success id=%s status=%d", action_id, status_code);
        return;
    }
}

static void maybe_apply_set_mood(const char *mood)
{
    (void)mood;

#if CONFIG_APP_COMPANION_ACTION_POLLER_APPLY_SET_MOOD
    ESP_LOGW(TAG, "SET_MOOD apply requested but no safe direct mood setter is available");
#endif
}

static void log_payload(const cJSON *payload)
{
    if (!payload)
    {
        ESP_LOGI(TAG, "action LOG payload=null");
        return;
    }

    char *payload_str = cJSON_PrintUnformatted(payload);
    if (!payload_str)
    {
        ESP_LOGW(TAG, "action LOG payload print failed");
        return;
    }

    ESP_LOGI(TAG, "action LOG payload=%s", payload_str);
    free(payload_str);
}

static bool handle_action(const cJSON *action_item)
{
    if (!cJSON_IsObject(action_item))
    {
        ESP_LOGW(TAG, "invalid action item: not object");
        return false;
    }

    const char *action_id = json_string_or_empty(action_item, "action_id");
    const char *action = json_string_or_empty(action_item, "action");
    const char *reason = json_string_or_empty(action_item, "reason");
    const cJSON *payload = json_object_or_null(action_item, "payload");

    if (action_id[0] == '\0')
    {
        ESP_LOGW(TAG, "invalid action item: missing action_id");
        return false;
    }

    if (action[0] == '\0')
    {
        action = "NONE";
    }

    ESP_LOGI(TAG, "action received id=%s action=%s", action_id, action);

    if (strcmp(action, "SAY") == 0)
    {
        const char *text = payload ? json_string_or_empty(payload, "text") : "";
        ESP_LOGI(TAG, "action SAY text=\"%s\"", text);
    }
    else if (strcmp(action, "LOG") == 0)
    {
        ESP_LOGI(TAG, "action LOG reason=%s", reason);
        log_payload(payload);
    }
    else if (strcmp(action, "SET_MOOD") == 0)
    {
        const char *mood = payload ? json_string_or_empty(payload, "mood") : "";
        ESP_LOGI(TAG, "action SET_MOOD mood=%s", mood);
        maybe_apply_set_mood(mood);
    }
    else if (strcmp(action, "NONE") == 0)
    {
        ESP_LOGI(TAG, "action NONE reason=%s", reason);
    }
    else
    {
        ESP_LOGW(TAG, "unknown action=%s", action);
    }

    ack_action(action_id);
    return true;
}

static const cJSON *get_actions_array(const cJSON *root)
{
    if (cJSON_IsArray(root))
    {
        return root;
    }

    if (cJSON_IsObject(root))
    {
        const cJSON *actions = cJSON_GetObjectItemCaseSensitive(root, "actions");
        if (cJSON_IsArray(actions))
        {
            return actions;
        }
    }

    return NULL;
}

static void process_poll_response(const char *response)
{
    cJSON *root = cJSON_Parse(response);
    if (!root)
    {
        ESP_LOGW(TAG, "poll response parse failed");
        return;
    }

    const cJSON *actions = get_actions_array(root);
    if (!actions)
    {
        ESP_LOGW(TAG, "poll response missing actions array");
        cJSON_Delete(root);
        return;
    }

    int received_count = cJSON_GetArraySize(actions);
    int process_count = received_count;
    if (process_count > CONFIG_APP_COMPANION_ACTION_POLLER_MAX_ACTIONS)
    {
        process_count = CONFIG_APP_COMPANION_ACTION_POLLER_MAX_ACTIONS;
    }

    ESP_LOGI(TAG, "actions received count=%d", received_count);

    for (int i = 0; i < process_count; ++i)
    {
        const cJSON *action_item = cJSON_GetArrayItem(actions, i);
        handle_action(action_item);
    }

    if (received_count > process_count)
    {
        ESP_LOGW(TAG,
                 "actions processing limited processed=%d received=%d",
                 process_count,
                 received_count);
    }

    cJSON_Delete(root);
}

static void poll_once(char *response_buffer, size_t response_buffer_size)
{
    int status_code = 0;

    ESP_LOGI(TAG, "polling backend URL=%s", CONFIG_APP_COMPANION_ACTION_POLLER_URL);
    esp_err_t err = poll_backend_once(response_buffer, response_buffer_size, &status_code);
    ESP_LOGI(TAG,
             "stack high watermark after poll=%u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "poll failed err=%s status=%d", esp_err_to_name(err), status_code);
        return;
    }

    if (status_code < 200 || status_code >= 300)
    {
        ESP_LOGW(TAG, "poll failed err=%s status=%d", esp_err_to_name(ESP_FAIL), status_code);
        return;
    }

    ESP_LOGI(TAG, "poll success status=%d", status_code);
    process_poll_response(response_buffer);
    ESP_LOGI(TAG,
             "stack high watermark after actions=%u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

static void poller_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG,
             "stack high watermark start=%u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    ESP_LOGI(TAG,
             "waiting start delay_ms=%d before first poll",
             CONFIG_APP_COMPANION_ACTION_POLLER_START_DELAY_MS);

    TickType_t start_delay_ticks = pdMS_TO_TICKS(CONFIG_APP_COMPANION_ACTION_POLLER_START_DELAY_MS);
    if (CONFIG_APP_COMPANION_ACTION_POLLER_START_DELAY_MS > 0 && start_delay_ticks == 0)
    {
        start_delay_ticks = 1;
    }
    if (start_delay_ticks > 0)
    {
        vTaskDelay(start_delay_ticks);
    }

    char *response_buffer = calloc(1, APP_COMPANION_ACTION_POLLER_RESPONSE_SIZE);
    if (!response_buffer)
    {
        ESP_LOGE(TAG,
                 "response buffer allocation failed size=%d; poller stopping safely",
                 APP_COMPANION_ACTION_POLLER_RESPONSE_SIZE);
        s_running = false;
    }

    while (s_running)
    {
        poll_once(response_buffer, APP_COMPANION_ACTION_POLLER_RESPONSE_SIZE);

        TickType_t delay_ticks = pdMS_TO_TICKS(CONFIG_APP_COMPANION_ACTION_POLLER_INTERVAL_MS);
        if (delay_ticks == 0)
        {
            delay_ticks = 1;
        }

        vTaskDelay(delay_ticks);
    }

    free(response_buffer);
    s_task = NULL;
    vTaskDelete(NULL);
}
#endif

void app_companion_action_poller_init(void)
{
#if CONFIG_APP_COMPANION_ACTION_POLLER
    if (s_initialized)
    {
        return;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "action poller initialized");
    ESP_LOGI(TAG,
             "poll interval_ms=%d timeout_ms=%d max_actions=%d stack_size=%d start_delay_ms=%d",
             CONFIG_APP_COMPANION_ACTION_POLLER_INTERVAL_MS,
             CONFIG_APP_COMPANION_ACTION_POLLER_TIMEOUT_MS,
             CONFIG_APP_COMPANION_ACTION_POLLER_MAX_ACTIONS,
             CONFIG_APP_COMPANION_ACTION_POLLER_TASK_STACK_SIZE,
             CONFIG_APP_COMPANION_ACTION_POLLER_START_DELAY_MS);
#endif
}

void app_companion_action_poller_start(void)
{
#if CONFIG_APP_COMPANION_ACTION_POLLER
    app_companion_action_poller_init();

    if (!s_initialized || s_running)
    {
        return;
    }

    s_running = true;
    if (xTaskCreate(poller_task,
                    "companion_action",
                    CONFIG_APP_COMPANION_ACTION_POLLER_TASK_STACK_SIZE,
                    NULL,
                    APP_COMPANION_ACTION_POLLER_TASK_PRIORITY,
                    &s_task) != pdPASS)
    {
        s_running = false;
        ESP_LOGE(TAG, "action poller start failed: task allocation failed");
        return;
    }

    ESP_LOGI(TAG, "action poller started");
#endif
}

void app_companion_action_poller_stop(void)
{
#if CONFIG_APP_COMPANION_ACTION_POLLER
    s_running = false;
    ESP_LOGI(TAG, "action poller stopped");
#endif
}

bool app_companion_action_poller_is_running(void)
{
#if CONFIG_APP_COMPANION_ACTION_POLLER
    return s_running;
#else
    return false;
#endif
}
