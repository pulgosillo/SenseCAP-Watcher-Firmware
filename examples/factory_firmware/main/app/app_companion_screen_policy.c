#include "app_companion_screen_policy.h"

#include "sdkconfig.h"

#ifdef CONFIG_APP_COMPANION_SCREEN_POLICY

#include <inttypes.h>
#include <stdint.h>

#include "app_avatar_controller.h"
#include "app_companion_autorun.h"
#include "app_companion_events.h"
#include "app_companion_presence_policy.h"
#include "data_defs.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "event_loops.h"
#include "lvgl.h"
#include "tf_module_local_alarm.h"
#include "ui/ui.h"

#define APP_COMPANION_SCREEN_POLICY_TIMER_MS 1000
#define APP_COMPANION_SCREEN_POLICY_LVGL_LOCK_TIMEOUT_MS 100
#define APP_COMPANION_SCREEN_POLICY_INPUT_JITTER_MS 250
#define APP_COMPANION_SCREEN_POLICY_BOOT_DELAY_MS 5000

#ifndef CONFIG_APP_COMPANION_SUPPRESS_AUTO_CAMERA_PREVIEW
#define CONFIG_APP_COMPANION_SUPPRESS_AUTO_CAMERA_PREVIEW 1
#endif

#ifndef CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS
#define CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS 3000
#endif

static const char *TAG = "app_companion_screen_policy";

extern lv_obj_t *ui_Page_Standby;

static bool s_running;
static bool s_user_grace_active;
static bool s_user_interaction_seen;
static bool s_task_active;
static bool s_alarm_active;
static int64_t s_last_user_interaction_us;
static int64_t s_last_forced_avatar_us;
static int64_t s_force_suspended_until_us;
static int64_t s_started_at_us;
static uint32_t s_last_inactive_ms;
static app_avatar_state_t s_last_requested_avatar_state;
static bool s_have_last_inactive_ms;
static bool s_have_last_requested_avatar_state;
static bool s_boot_avatar_pending;
static bool s_boot_avatar_done;
static esp_timer_handle_t s_idle_timer;
static esp_timer_handle_t s_detection_gesture_timer;

typedef enum {
    APP_COMPANION_SCREEN_UNKNOWN = 0,
    APP_COMPANION_SCREEN_AVATAR_ENTRY,
    APP_COMPANION_SCREEN_AVATAR_VIEW,
    APP_COMPANION_SCREEN_MENU,
    APP_COMPANION_SCREEN_TASK_PREVIEW,
    APP_COMPANION_SCREEN_SETTINGS,
    APP_COMPANION_SCREEN_CRITICAL,
} app_companion_screen_type_t;

static app_companion_screen_type_t classify_active_screen_locked(void)
{
    lv_obj_t *screen = lv_scr_act();

    if (screen == ui_Page_Avatar)
    {
        return APP_COMPANION_SCREEN_AVATAR_ENTRY;
    }

    if (screen == ui_Page_ViewAva || screen == ui_Page_Guideavatar || screen == ui_Page_Standby)
    {
        return APP_COMPANION_SCREEN_AVATAR_VIEW;
    }

    if (screen == ui_Page_Home || screen == ui_Page_Example || screen == ui_Page_Notask || screen == ui_Page_Extension)
    {
        return APP_COMPANION_SCREEN_MENU;
    }

    if (screen == ui_Page_ViewLive || screen == ui_Page_Revtask)
    {
        return APP_COMPANION_SCREEN_TASK_PREVIEW;
    }

    if (screen == ui_Page_Set || screen == ui_Page_Slider || screen == ui_Page_About || screen == ui_Page_Sleep ||
        screen == ui_Page_Network || screen == ui_Page_Connect || screen == ui_Page_Swipe)
    {
        return APP_COMPANION_SCREEN_SETTINGS;
    }

    if (screen == ui_Page_Startup || screen == ui_Page_Loading || screen == ui_Page_Battery ||
        screen == ui_Page_OTA || screen == ui_Page_ModelOTA || screen == ui_Page_Push2talk || screen == ui_Page_Flag)
    {
        return APP_COMPANION_SCREEN_CRITICAL;
    }

    return APP_COMPANION_SCREEN_UNKNOWN;
}

static const char *screen_type_name(app_companion_screen_type_t screen_type)
{
    switch (screen_type)
    {
        case APP_COMPANION_SCREEN_AVATAR_ENTRY:
            return "avatar_entry";
        case APP_COMPANION_SCREEN_AVATAR_VIEW:
            return "avatar_view";
        case APP_COMPANION_SCREEN_MENU:
            return "menu";
        case APP_COMPANION_SCREEN_TASK_PREVIEW:
            return "task_preview";
        case APP_COMPANION_SCREEN_SETTINGS:
            return "settings";
        case APP_COMPANION_SCREEN_CRITICAL:
            return "critical";
        default:
            return "unknown";
    }
}

static bool read_screen_context(uint32_t *inactive_ms, app_companion_screen_type_t *screen_type)
{
    if (!lvgl_port_lock(APP_COMPANION_SCREEN_POLICY_LVGL_LOCK_TIMEOUT_MS))
    {
        ESP_LOGW(TAG, "Could not acquire LVGL lock to read screen context");
        return false;
    }

    *inactive_ms = lv_disp_get_inactive_time(NULL);
    *screen_type = classify_active_screen_locked();

    lvgl_port_unlock();
    return true;
}

static bool user_grace_elapsed(void)
{
    return esp_timer_get_time() >= s_force_suspended_until_us;
}

static bool is_avatar_screen(app_companion_screen_type_t screen_type)
{
    return screen_type == APP_COMPANION_SCREEN_AVATAR_ENTRY || screen_type == APP_COMPANION_SCREEN_AVATAR_VIEW;
}

static bool is_menu_screen(app_companion_screen_type_t screen_type)
{
    return screen_type == APP_COMPANION_SCREEN_MENU;
}

static bool is_protected_screen(app_companion_screen_type_t screen_type)
{
    return screen_type == APP_COMPANION_SCREEN_TASK_PREVIEW ||
           screen_type == APP_COMPANION_SCREEN_SETTINGS ||
           screen_type == APP_COMPANION_SCREEN_CRITICAL ||
           screen_type == APP_COMPANION_SCREEN_UNKNOWN;
}

static bool can_detection_show_avatar(app_companion_screen_type_t screen_type, uint32_t inactive_ms)
{
    if (is_avatar_screen(screen_type))
    {
        return true;
    }

    if (is_menu_screen(screen_type) && inactive_ms >= CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS)
    {
        return true;
    }

    return !is_protected_screen(screen_type);
}

static void log_policy_state(const char *reason)
{
    ESP_LOGD(TAG,
             "%s: running=%d user_grace=%d task_active=%d alarm_active=%d last_user=%" PRId64 " last_avatar=%" PRId64 " suspended_until=%" PRId64,
             reason,
             s_running,
             s_user_grace_active,
             s_task_active,
             s_alarm_active,
             s_last_user_interaction_us,
             s_last_forced_avatar_us,
             s_force_suspended_until_us);
}

static void suspend_for_user_grace(const char *reason, uint32_t inactive_ms, app_companion_screen_type_t screen_type)
{
    int64_t now_us = esp_timer_get_time();

    s_user_grace_active = true;
    s_user_interaction_seen = true;
    s_last_user_interaction_us = now_us - ((int64_t)inactive_ms * 1000);
    s_force_suspended_until_us = now_us + ((int64_t)CONFIG_APP_COMPANION_SCREEN_USER_GRACE_MS * 1000);

    ESP_LOGI(TAG,
             "%s: screen=%s inactive=%" PRIu32 " ms suspend_for=%d ms",
             reason,
             screen_type_name(screen_type),
             inactive_ms,
             CONFIG_APP_COMPANION_SCREEN_USER_GRACE_MS);

    if (is_menu_screen(screen_type))
    {
        app_companion_events_publish_with_reason(APP_COMPANION_EVENT_MENU_OPENED, reason);
    }
}

static void update_user_context(uint32_t inactive_ms, app_companion_screen_type_t screen_type)
{
    if (s_have_last_inactive_ms &&
        inactive_ms + APP_COMPANION_SCREEN_POLICY_INPUT_JITTER_MS < s_last_inactive_ms)
    {
        suspend_for_user_grace("button/user interaction detected", inactive_ms, screen_type);
    }
    s_have_last_inactive_ms = true;
    s_last_inactive_ms = inactive_ms;
    s_user_grace_active = !user_grace_elapsed();
}

static bool avatar_state_already_requested(app_avatar_state_t state, const char *reason)
{
    if (s_have_last_requested_avatar_state && s_last_requested_avatar_state == state)
    {
        ESP_LOGI(TAG, "Skipped avatar state %d for %s because already requested", state, reason);
        return true;
    }

    return false;
}

static void execute_avatar_state(app_avatar_state_t state,
                                 const char *reason,
                                 app_companion_screen_type_t screen_type,
                                 uint32_t inactive_ms)
{
    ESP_LOGI(TAG,
             "Avatar transition executed: state=%d reason=%s screen=%s inactive=%" PRIu32 " ms",
             state,
             reason,
             screen_type_name(screen_type),
             inactive_ms);
    app_avatar_controller_set_state(state);
    s_last_forced_avatar_us = esp_timer_get_time();
    s_last_requested_avatar_state = state;
    s_have_last_requested_avatar_state = true;
}

static void keep_detecting_loop(const char *reason)
{
    uint32_t inactive_ms = 0;
    app_companion_screen_type_t screen_type = APP_COMPANION_SCREEN_UNKNOWN;

    if (!read_screen_context(&inactive_ms, &screen_type))
    {
        return;
    }

    update_user_context(inactive_ms, screen_type);

    if (!user_grace_elapsed())
    {
        ESP_LOGI(TAG,
                 "keeping detecting loop skipped due to user grace: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    if (!can_detection_show_avatar(screen_type, inactive_ms))
    {
        ESP_LOGI(TAG,
                 "keeping detecting loop skipped to preserve manual flow: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    if (avatar_state_already_requested(APP_AVATAR_STATE_DETECTING, reason))
    {
        ESP_LOGI(TAG, "keeping detecting loop");
        return;
    }

    ESP_LOGI(TAG, "keeping detecting loop");
    execute_avatar_state(APP_AVATAR_STATE_DETECTING, reason, screen_type, inactive_ms);
}

static void detection_gesture_timer_cb(void *arg)
{
    uint32_t inactive_ms = 0;
    app_companion_screen_type_t screen_type = APP_COMPANION_SCREEN_UNKNOWN;

    (void)arg;

    if (!s_running)
    {
        ESP_LOGI(TAG, "detected gesture ended; return skipped because policy is stopped");
        return;
    }

    if (!read_screen_context(&inactive_ms, &screen_type))
    {
        ESP_LOGW(TAG, "detected gesture ended; return skipped because screen context is unavailable");
        return;
    }

    if (!is_avatar_screen(screen_type))
    {
        ESP_LOGI(TAG,
                 "detected gesture ended; return skipped to preserve manual flow: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    if (app_companion_presence_policy_is_person_present())
    {
        ESP_LOGI(TAG, "detected gesture ended; returning to detecting");
        execute_avatar_state(APP_AVATAR_STATE_DETECTING, "detection gesture timeout", screen_type, inactive_ms);
        return;
    }

    if (s_task_active || s_alarm_active)
    {
        ESP_LOGI(TAG, "detected gesture ended; returning to detecting");
        execute_avatar_state(APP_AVATAR_STATE_DETECTING, "detection gesture timeout active task", screen_type, inactive_ms);
        return;
    }

    ESP_LOGI(TAG, "detected gesture ended; returning to standby");
    execute_avatar_state(APP_AVATAR_STATE_STANDBY, "detection gesture timeout idle", screen_type, inactive_ms);
}

static void maybe_run_detection_reaction(const char *reason)
{
    int64_t gesture_duration_us = (int64_t)CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS * 1000;
    uint32_t inactive_ms = 0;
    app_companion_screen_type_t screen_type = APP_COMPANION_SCREEN_UNKNOWN;

    ESP_LOGI(TAG,
             "Detection event received: reason=%s preview_suppression=%d gesture=%d ms",
             reason,
             CONFIG_APP_COMPANION_SUPPRESS_AUTO_CAMERA_PREVIEW,
             CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS);

    if (!CONFIG_APP_COMPANION_SCREEN_SHOW_ON_DETECTION)
    {
        ESP_LOGI(TAG, "Detection reaction skipped because show-on-detection is disabled");
        return;
    }

    if (!app_companion_presence_policy_should_allow_alert())
    {
        ESP_LOGI(TAG, "repeated presence: detected gesture suppressed");
        ESP_LOGI(TAG, "person still present; keeping detecting loop, detected gesture suppressed");
        keep_detecting_loop("repeated presence");
        return;
    }

    if (!read_screen_context(&inactive_ms, &screen_type))
    {
        return;
    }

    update_user_context(inactive_ms, screen_type);

    if (!user_grace_elapsed())
    {
        ESP_LOGI(TAG,
                 "Detection reaction skipped due to user grace: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    if (!can_detection_show_avatar(screen_type, inactive_ms))
    {
        ESP_LOGI(TAG,
                 "Detection reaction skipped to preserve manual flow: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    execute_avatar_state(APP_AVATAR_STATE_DETECTED, reason, screen_type, inactive_ms);
    ESP_LOGI(TAG, "detected gesture started");

    if (s_detection_gesture_timer)
    {
        if (esp_timer_is_active(s_detection_gesture_timer))
        {
            ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_detection_gesture_timer));
        }
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_once(s_detection_gesture_timer, gesture_duration_us));
    }
}

static void maybe_execute_boot_avatar(uint32_t inactive_ms, app_companion_screen_type_t screen_type)
{
    if (!s_boot_avatar_pending || s_boot_avatar_done)
    {
        return;
    }

    if (esp_timer_get_time() - s_started_at_us < ((int64_t)APP_COMPANION_SCREEN_POLICY_BOOT_DELAY_MS * 1000))
    {
        ESP_LOGD(TAG, "Boot avatar scheduled: waiting for normal boot delay");
        return;
    }

    s_boot_avatar_pending = false;
    s_boot_avatar_done = true;

    if (s_user_interaction_seen && !user_grace_elapsed())
    {
        ESP_LOGI(TAG,
                 "Boot avatar skipped due to user grace: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    if (is_protected_screen(screen_type))
    {
        ESP_LOGI(TAG,
                 "Boot avatar skipped due to protected screen: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    if (avatar_state_already_requested(APP_AVATAR_STATE_STANDBY, "boot standby"))
    {
        ESP_LOGI(TAG, "Boot avatar skipped because already avatar standby");
        return;
    }

    execute_avatar_state(APP_AVATAR_STATE_STANDBY, "boot standby", screen_type, inactive_ms);
}

static void idle_timer_cb(void *arg)
{
    uint32_t inactive_ms = 0;
    app_companion_screen_type_t screen_type = APP_COMPANION_SCREEN_UNKNOWN;

    (void)arg;

    if (!s_running)
    {
        return;
    }

    if (!read_screen_context(&inactive_ms, &screen_type))
    {
        return;
    }

    update_user_context(inactive_ms, screen_type);

    ESP_LOGD(TAG,
             "Current screen classification: screen=%s inactive=%" PRIu32 " ms",
             screen_type_name(screen_type),
             inactive_ms);

    maybe_execute_boot_avatar(inactive_ms, screen_type);

    if (!CONFIG_APP_COMPANION_SCREEN_RETURN_TO_AVATAR_ON_IDLE)
    {
        return;
    }

    if (is_avatar_screen(screen_type))
    {
        ESP_LOGD(TAG, "Skipped idle avatar because already avatar: screen=%s", screen_type_name(screen_type));
        return;
    }

    if (!is_menu_screen(screen_type))
    {
        ESP_LOGI(TAG,
                 "Skipped idle avatar due to protected screen: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    if (!user_grace_elapsed())
    {
        ESP_LOGI(TAG,
                 "Skipped idle avatar because user grace is active: screen=%s inactive=%" PRIu32 " ms",
                 screen_type_name(screen_type),
                 inactive_ms);
        return;
    }

    if (inactive_ms < CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS)
    {
        return;
    }

    ESP_LOGI(TAG,
             "Idle return to avatar from menu: inactive=%" PRIu32 " ms timeout=%d ms",
             inactive_ms,
             CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS);
    app_companion_events_publish_with_reason(APP_COMPANION_EVENT_MENU_IDLE, "idle menu timeout");
    execute_avatar_state(APP_AVATAR_STATE_STANDBY, "idle menu timeout", screen_type, inactive_ms);
}

static void policy_view_event_handler(void *handler_args, esp_event_base_t base, int32_t id, void *event_data)
{
    (void)handler_args;
    (void)base;
    if (!s_running)
    {
        return;
    }

    switch (id)
    {
        case VIEW_EVENT_TASK_FLOW_START_BY_LOCAL:
        case VIEW_EVENT_TASK_FLOW_START_CURRENT_TASK:
        case VIEW_EVENT_TASK_FLOW_RESUME:
            s_task_active = true;
            app_companion_events_publish_with_reason(APP_COMPANION_EVENT_TASK_STARTED, "taskflow event");
            log_policy_state("taskflow active");
            break;

        case VIEW_EVENT_AI_CAMERA_READY:
            s_task_active = true;
            log_policy_state("ai camera ready");
            break;

        case VIEW_EVENT_ALARM_ON:
            s_alarm_active = true;
            if (event_data == NULL ||
                !((struct tf_module_local_alarm_info *)event_data)->companion_presence_processed)
            {
                app_companion_presence_policy_on_detection();
            }
            maybe_run_detection_reaction("alarm on");
            log_policy_state("alarm on");
            break;

        case VIEW_EVENT_ALARM_OFF:
            s_alarm_active = false;
            log_policy_state("alarm off");
            break;

        case VIEW_EVENT_TASK_FLOW_STOP:
        case VIEW_EVENT_TASK_FLOW_ERROR:
            s_task_active = false;
            s_alarm_active = false;
            app_companion_events_publish_with_reason(
                id == VIEW_EVENT_TASK_FLOW_ERROR ? APP_COMPANION_EVENT_ERROR : APP_COMPANION_EVENT_TASK_STOPPED,
                "taskflow stop/error");
            log_policy_state("taskflow stop/error");
            break;

        case VIEW_EVENT_TASK_FLOW_PAUSE:
            s_task_active = false;
            log_policy_state("taskflow pause");
            break;

        default:
            break;
    }
}

static void register_view_event(int32_t id)
{
    esp_err_t ret = esp_event_handler_register_with(app_event_loop_handle,
                                                    VIEW_EVENT_BASE,
                                                    id,
                                                    policy_view_event_handler,
                                                    NULL);
    ESP_ERROR_CHECK_WITHOUT_ABORT(ret);
}

void app_companion_screen_policy_init(void)
{
    if (!s_idle_timer)
    {
        const esp_timer_create_args_t timer_args = {
            .callback = idle_timer_cb,
            .name = "companion_screen",
        };

        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_create(&timer_args, &s_idle_timer));

        const esp_timer_create_args_t detection_timer_args = {
            .callback = detection_gesture_timer_cb,
            .name = "companion_detect",
        };

        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_create(&detection_timer_args, &s_detection_gesture_timer));

        app_companion_presence_policy_init();

        register_view_event(VIEW_EVENT_TASK_FLOW_START_BY_LOCAL);
        register_view_event(VIEW_EVENT_TASK_FLOW_START_CURRENT_TASK);
        register_view_event(VIEW_EVENT_TASK_FLOW_STOP);
        register_view_event(VIEW_EVENT_TASK_FLOW_ERROR);
        register_view_event(VIEW_EVENT_TASK_FLOW_PAUSE);
        register_view_event(VIEW_EVENT_TASK_FLOW_RESUME);
        register_view_event(VIEW_EVENT_AI_CAMERA_READY);
        register_view_event(VIEW_EVENT_ALARM_ON);
        register_view_event(VIEW_EVENT_ALARM_OFF);
    }
}

void app_companion_screen_policy_start(void)
{
    app_companion_screen_policy_init();

    if (!s_idle_timer)
    {
        ESP_LOGE(TAG, "Screen policy timer is not available");
        return;
    }

    s_running = true;
    s_user_grace_active = true;
    s_user_interaction_seen = false;
    s_task_active = false;
    s_alarm_active = false;
    s_last_user_interaction_us = esp_timer_get_time();
    s_started_at_us = s_last_user_interaction_us;
    s_last_forced_avatar_us = 0;
    s_force_suspended_until_us = s_last_user_interaction_us + ((int64_t)CONFIG_APP_COMPANION_SCREEN_USER_GRACE_MS * 1000);
    s_last_inactive_ms = 0;
    s_have_last_inactive_ms = false;
    s_have_last_requested_avatar_state = false;
    s_boot_avatar_pending = true;
    s_boot_avatar_done = false;

    if (esp_timer_is_active(s_idle_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_idle_timer));
    }

    ESP_LOGI(TAG,
             "Starting companion screen policy: idle=%d ms user_grace=%d ms show_detection=%d return_idle=%d",
             CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS,
             CONFIG_APP_COMPANION_SCREEN_USER_GRACE_MS,
             CONFIG_APP_COMPANION_SCREEN_SHOW_ON_DETECTION,
             CONFIG_APP_COMPANION_SCREEN_RETURN_TO_AVATAR_ON_IDLE);
    ESP_LOGI(TAG,
             "Companion detection policy: suppress_preview=%d gesture=%d ms",
             CONFIG_APP_COMPANION_SUPPRESS_AUTO_CAMERA_PREVIEW,
             CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS);
    ESP_LOGI(TAG, "Boot avatar scheduled in %d ms", APP_COMPANION_SCREEN_POLICY_BOOT_DELAY_MS);
    app_companion_presence_policy_start();
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_periodic(
        s_idle_timer,
        APP_COMPANION_SCREEN_POLICY_TIMER_MS * 1000ULL));
}

void app_companion_screen_policy_stop(void)
{
    s_running = false;
    s_user_grace_active = false;
    s_user_interaction_seen = false;
    s_task_active = false;
    s_alarm_active = false;
    s_have_last_inactive_ms = false;
    s_have_last_requested_avatar_state = false;
    s_boot_avatar_pending = false;
    s_boot_avatar_done = false;

    if (s_idle_timer && esp_timer_is_active(s_idle_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_idle_timer));
    }

    if (s_detection_gesture_timer && esp_timer_is_active(s_detection_gesture_timer))
    {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_stop(s_detection_gesture_timer));
    }

    app_companion_presence_policy_stop();

    ESP_LOGI(TAG, "Stopping companion screen policy");
}

bool app_companion_screen_policy_is_running(void)
{
    return s_running;
}

bool app_companion_screen_policy_should_suppress_camera_preview(void)
{
    app_companion_screen_type_t screen_type = classify_active_screen_locked();
    bool autorun_context = app_companion_autorun_is_running();

    if (!CONFIG_APP_COMPANION_SUPPRESS_AUTO_CAMERA_PREVIEW)
    {
        ESP_LOGI(TAG, "Preview suppression disabled by config; manual/original camera preview flow preserved");
        return false;
    }

    if (!s_running)
    {
        ESP_LOGI(TAG, "Preview suppression skipped because companion screen policy is not running");
        return false;
    }

    if (!autorun_context)
    {
        ESP_LOGI(TAG,
                 "Preview suppression skipped to preserve manual flow: screen=%s task_active=%d",
                 screen_type_name(screen_type),
                 s_task_active);
        return false;
    }

    if (!is_avatar_screen(screen_type))
    {
        ESP_LOGI(TAG,
                 "Preview suppression skipped because current screen is manual/protected: screen=%s",
                 screen_type_name(screen_type));
        return false;
    }

    ESP_LOGI(TAG,
             "Auto camera preview suppressed: screen=%s task_active=%d alarm_active=%d autorun=%d",
             screen_type_name(screen_type),
             s_task_active,
             s_alarm_active,
             autorun_context);
    return true;
}

bool app_companion_screen_policy_can_mood_drive_avatar(void)
{
    uint32_t inactive_ms = 0;
    app_companion_screen_type_t screen_type = APP_COMPANION_SCREEN_UNKNOWN;

    if (!s_running)
    {
        ESP_LOGI(TAG, "Mood avatar drive denied because screen policy is not running");
        return false;
    }

    if (!read_screen_context(&inactive_ms, &screen_type))
    {
        ESP_LOGW(TAG, "Mood avatar drive denied because screen context is unavailable");
        return false;
    }

    if (is_avatar_screen(screen_type))
    {
        return true;
    }

    if (is_menu_screen(screen_type) &&
        CONFIG_APP_COMPANION_SCREEN_RETURN_TO_AVATAR_ON_IDLE &&
        user_grace_elapsed() &&
        inactive_ms >= CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS)
    {
        return true;
    }

    ESP_LOGI(TAG,
             "Mood avatar drive denied: screen=%s inactive=%" PRIu32 " ms user_grace=%d",
             screen_type_name(screen_type),
             inactive_ms,
             !user_grace_elapsed());
    return false;
}

#else

void app_companion_screen_policy_init(void) {}
void app_companion_screen_policy_start(void) {}
void app_companion_screen_policy_stop(void) {}
bool app_companion_screen_policy_is_running(void)
{
    return false;
}

bool app_companion_screen_policy_should_suppress_camera_preview(void)
{
    return false;
}

bool app_companion_screen_policy_can_mood_drive_avatar(void)
{
    return false;
}

#endif
