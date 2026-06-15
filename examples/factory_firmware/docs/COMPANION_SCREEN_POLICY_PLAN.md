# Companion Screen Policy Plan

## Confirmed Button And Menu Flow

The physical button used for normal menu selection is the LVGL encoder enter button. The BSP registers the knob as an LVGL encoder input device; normal short presses are consumed by LVGL and delivered as `LV_EVENT_CLICKED` on the focused object. The app only registers direct BSP callbacks for long press and long release in `app_voice_interaction_init()` through `bsp_set_btn_long_press_cb()` and `bsp_set_btn_long_release_cb()`.

The original boot/menu path is:

1. `view_init()` posts `VIEW_EVENT_SCREEN_START`.
2. `view.c` handles `VIEW_EVENT_SCREEN_START` by loading `ui_Page_Avatar`.
3. `ui_Page_Avatar` registers `ui_event_Page_Avatar()`.
4. A physical button click on `ui_Page_Avatar` is delivered as `LV_EVENT_CLICKED`.
5. `ui_event_Page_Avatar()` calls `virclick_cb()`.
6. `virclick_cb()` opens `ui_Page_Home` with `lv_pm_open_page(... &group_page_main ... &ui_Page_Home ...)` when the device is already bound.

The companion avatar controller does not return to `ui_Page_Avatar`. `app_avatar_controller_set_state(APP_AVATAR_STATE_STANDBY)` calls `ensure_avatar_screen()`, which opens `ui_Page_ViewAva` through `lv_pm_open_page(... &group_page_view ... &ui_Page_ViewAva ...)` unless the active screen is already `ui_Page_ViewAva`, `ui_Page_Guideavatar`, `ui_Page_Standby`, or `ui_Page_Push2talk`.

Before this change, a physical click from `ui_Page_ViewAva` ran `viewac_cb()` and could open the task alarm panel instead of the original menu. To keep the required sequence `button -> menu` after policy-driven avatar transitions, `viewac_cb()` now opens `ui_Page_Home` when no alarm panel is already active. This preserves the approved screen-policy transition path through `app_avatar_controller_set_state(...)` while restoring physical-button menu access from the resulting avatar/eyes screen.

## Screen Identifiers

Avatar screens:

- `ui_Page_Avatar`: original boot/greeting avatar entry screen; click path is `virclick_cb()`.
- `ui_Page_ViewAva`: avatar/eyes task view used by `app_avatar_controller_set_state(...)`.
- `ui_Page_Guideavatar`: usage-guide avatar screen.
- `ui_Page_Standby`: standby avatar screen.

Home/menu screens eligible for idle return to avatar:

- `ui_Page_Home`: main menu.
- `ui_Page_Example`: task template menu.
- `ui_Page_Notask`: current-task no-task screen.
- `ui_Page_Extension`: extension screen.

Protected task-preview screens:

- `ui_Page_ViewLive`
- `ui_Page_Revtask`

Protected settings/config screens:

- `ui_Page_Set`
- `ui_Page_Slider`
- `ui_Page_About`
- `ui_Page_Sleep`
- `ui_Page_Network`
- `ui_Page_Connect`
- `ui_Page_Swipe`

Protected critical screens:

- `ui_Page_Startup`
- `ui_Page_Loading`
- `ui_Page_Battery`
- `ui_Page_OTA`
- `ui_Page_ModelOTA`
- `ui_Page_Push2talk`
- `ui_Page_Flag`
- unknown/unclassified screens

## Implemented Policy

`app_companion_screen_policy.c` remains opt-in behind `CONFIG_APP_COMPANION_SCREEN_POLICY` and does not use `CONFIG_APP_COMPANION_MODE_BOOT`.

Boot behavior:

- `app_companion_screen_policy_start()` schedules a one-shot boot avatar transition after a normal boot delay.
- The transition calls `app_avatar_controller_set_state(APP_AVATAR_STATE_STANDBY)` once.
- The boot transition is skipped if a protected screen is active when the delay expires.

Idle menu behavior:

- The timer reads `lv_disp_get_inactive_time(NULL)` and the active LVGL screen under the LVGL lock.
- If the active screen is a home/menu screen and inactivity is at least `CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS`, the policy returns to avatar standby through `app_avatar_controller_set_state(APP_AVATAR_STATE_STANDBY)`.
- The policy does not return to avatar from protected settings, config, task-preview, OTA, push-to-talk, startup, battery, guide, or unknown screens.
- The policy skips idle transitions during `CONFIG_APP_COMPANION_SCREEN_USER_GRACE_MS` after detected input.
- The policy skips repeated idle transitions when already on an avatar screen.

User interaction behavior:

- A decrease in LVGL inactive time is treated as physical-button/menu/user interaction.
- Detected interaction updates the last interaction timestamp and extends the user grace deadline.
- Merely being on a menu screen no longer refreshes grace forever; otherwise an untouched menu could never time out.

Detection behavior:

- `VIEW_EVENT_ALARM_ON` may set `APP_AVATAR_STATE_DETECTED` only when `CONFIG_APP_COMPANION_SCREEN_SHOW_ON_DETECTION=y` and user grace has elapsed.
- Detection may update the avatar if the current screen is already avatar, if the current screen is home/menu and idle timeout has elapsed, or if the current screen is not protected.
- Detection does not interrupt active settings/config/task-preview/critical screens.

Taskflow behavior:

- `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL`, `VIEW_EVENT_TASK_FLOW_START_CURRENT_TASK`, and `VIEW_EVENT_TASK_FLOW_RESUME` update internal task-active state only.
- `VIEW_EVENT_AI_CAMERA_READY` updates internal task-active state only.
- The policy does not start or stop camera, models, storage, partitions, SPIFFS, Himax firmware, nvsfactory, or taskflow inference code.

## Logging

The policy logs:

- screen policy start/stop and configured timeouts
- boot avatar scheduled/executed/skipped
- current screen classification
- button/user interaction detection
- idle return to avatar from menu
- skips due to user grace
- skips due to protected screens
- skips because already on avatar
- alarm detection avatar transition executed/skipped

## Recommended Test Config

```text
CONFIG_APP_COMPANION_AUTORUN=y
CONFIG_APP_COMPANION_AUTORUN_TASK_HUMAN=y
CONFIG_APP_COMPANION_SCREEN_POLICY=y
CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS=15000
CONFIG_APP_COMPANION_SCREEN_USER_GRACE_MS=10000
CONFIG_APP_COMPANION_SCREEN_SHOW_ON_DETECTION=y
CONFIG_APP_COMPANION_SCREEN_RETURN_TO_AVATAR_ON_IDLE=y
# CONFIG_APP_COMPANION_MODE_BOOT is not set
# CONFIG_APP_AVATAR_CONTROLLER_DEMO is not set
```

## Real Device Test Plan

1. Build the firmware.
2. Boot and confirm the policy logs the scheduled boot avatar transition.
3. Confirm the device reaches avatar/eyes through `app_avatar_controller_set_state(APP_AVATAR_STATE_STANDBY)`.
4. Press the physical button and confirm `ui_Page_Home` opens.
5. Leave `ui_Page_Home` or `ui_Page_Example` untouched longer than `CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS`; confirm it returns to avatar/eyes.
6. Press the physical button again from avatar/eyes and confirm the original menu opens again.
7. Confirm autorun still posts `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL` for the human task.
8. Confirm human detection still triggers the existing LED/audio/alarm behavior.
9. Manually select tasks from the menu and confirm original menu task selection still works.
10. Open settings/config screens and confirm they are not interrupted by forced avatar transitions.

## Optional Future Fallback

If future UI changes remove a reliable physical-button path from avatar/eyes back to `ui_Page_Home`, add an explicit "Back to companion" or "Back to menu" item in the view/menu layer. Do not put that fallback in the screen policy; the policy should continue to use `app_avatar_controller_set_state(...)` for avatar transitions and avoid owning menu navigation.
