#include "app_companion_mode.h"

#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "app_avatar_controller.h"

#define APP_COMPANION_BOOT_DELAY_US (1500 * 1000)
#define APP_COMPANION_GREETING_DURATION_US (4 * 1000 * 1000)

static const char *TAG = "app_companion_mode";

static esp_timer_handle_t s_boot_timer;
static esp_timer_handle_t s_standby_timer;

static void companion_standby_timer_callback(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "Switching companion avatar to standby state");
    app_avatar_controller_set_state(APP_AVATAR_STATE_STANDBY);
}

static void companion_boot_timer_callback(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "Opening companion avatar through avatar controller");
    app_avatar_controller_set_state(APP_AVATAR_STATE_GREETING);

    if (s_standby_timer != NULL)
    {
        if (esp_timer_is_active(s_standby_timer))
        {
            ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_standby_timer));
        }

        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_once(s_standby_timer, APP_COMPANION_GREETING_DURATION_US));
    }
}

void app_companion_mode_start(void)
{
    if (s_boot_timer == NULL)
    {
        const esp_timer_create_args_t boot_timer_args = {
            .callback = companion_boot_timer_callback,
            .name = "companion_boot",
        };

        ESP_ERROR_CHECK(esp_timer_create(&boot_timer_args, &s_boot_timer));
    }

    if (s_standby_timer == NULL)
    {
        const esp_timer_create_args_t standby_timer_args = {
            .callback = companion_standby_timer_callback,
            .name = "companion_standby",
        };

        ESP_ERROR_CHECK(esp_timer_create(&standby_timer_args, &s_standby_timer));
    }

    ESP_LOGI(TAG, "Starting companion boot mode");

    if (esp_timer_is_active(s_boot_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_boot_timer));
    }

    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_once(s_boot_timer, APP_COMPANION_BOOT_DELAY_US));
}
