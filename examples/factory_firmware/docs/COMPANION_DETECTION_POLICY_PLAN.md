# Companion Detection Policy Plan

## Original Detection To Preview Flow

Local taskflows emit alarm output through `main/task_flow_module/tf_module_local_alarm.c`.
`__module_local_alarm_exec()` builds `struct tf_module_local_alarm_info`, optionally attaches the task result text/image, then posts `VIEW_EVENT_ALARM_ON`.

The UI receives that event in `main/view/view.c`.
The `VIEW_EVENT_ALARM_ON` case calls `view_alarm_on(alarm_st)`, then frees the copied alarm text/image buffers. This event path also leaves the local alarm module's RGB and sound behavior intact because those actions happen after the event post inside `tf_module_local_alarm.c`.

The automatic camera preview transition happens in `main/view/view_alarm.c`, inside `view_alarm_on()`.
When the active screen is `ui_Page_ViewAva`, `g_avarlive == 0`, and the live screen is not active, the original code calls:

```c
lv_group_focus_obj(ui_Page_ViewLive);
```

That focus change is the detection-time jump from avatar/eyes to the camera preview/result view. The preview image and indicator are then updated by the same function from `alarm_st->img` and `alarm_st->text` when available.

## Cause Classification

- `VIEW_EVENT_ALARM_ON`: yes, this is the event that carries the detection alarm into the UI.
- Local alarm handling: yes, `tf_module_local_alarm.c` posts the event and separately preserves RGB/audio alarm behavior.
- Taskflow result handling: indirectly. Inference data is converted into the local alarm payload before the UI event.
- Preview UI event: not the root cause. Manual preview events still open `ui_Page_ViewLive`.
- `tf_data_dualimage_with_inference_t`: not the direct transition cause. It is upstream data consumed before local alarm output.
- Direct `_ui_screen_change(...)`: no for the detection jump. The alarm-time jump is `lv_group_focus_obj(ui_Page_ViewLive)`.

## Scope

This auto-preview path applies to alarm events that reach `view_alarm_on()` while the UI is already on `ui_Page_ViewAva` or `ui_Page_ViewLive`. It is most visible for local taskflows because local human/pet/gesture flows use `tf_module_local_alarm.c`.

Other alarm producers that post `VIEW_EVENT_ALARM_ON` can reuse the same UI alarm handler, but the Sprint 4D suppression only activates when the companion screen policy is running and companion autorun is active.

## Suppression Point

The chosen hook is `app_companion_screen_policy_should_suppress_camera_preview()`, called from `view_alarm_on()` immediately before the automatic `lv_group_focus_obj(ui_Page_ViewLive)` call.

This preserves:

- camera and inference startup
- taskflow output data
- local alarm duration/timer state
- alarm image/text decoding
- RGB/audio behavior in `tf_module_local_alarm.c`
- manual live-preview navigation from menu/current-task flows

The helper returns false when preview suppression is disabled, the companion screen policy is stopped, companion autorun is not active, or the current screen is not an avatar screen. Those cases keep the original preview behavior.

## Detection Reaction And Presence

`app_companion_screen_policy.c` now handles `VIEW_EVENT_ALARM_ON` as the companion visual reaction trigger.

On each alarm event:

1. Log that detection was received and report suppression/gesture configuration.
2. If `CONFIG_APP_COMPANION_SCREEN_SHOW_ON_DETECTION=n`, skip visual reaction only.
3. If the companion presence policy says the person is already present, suppress `APP_AVATAR_STATE_DETECTED` and keep `APP_AVATAR_STATE_DETECTING` when the current screen is avatar-safe.
4. If the current screen is protected/manual or user grace is active, skip forcing the avatar.
5. Otherwise set `APP_AVATAR_STATE_DETECTED`.
6. Start a one-shot timer for `CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS`.
7. When the timer fires, return to `APP_AVATAR_STATE_DETECTING` while person presence or an active detection task remains. Return to `APP_AVATAR_STATE_STANDBY` only when no presence/task activity remains and the active screen is still an avatar screen.

Presence-based visual suppression affects only the companion avatar reaction. It does not stop inference, discard results, suppress RGB/audio by itself, or stop the alarm timer. RGB/audio repeated-alert suppression is handled at the local alarm module using the same presence decision.

## Config

Recommended Sprint 4D config:

```ini
CONFIG_APP_COMPANION_AUTORUN=y
CONFIG_APP_COMPANION_AUTORUN_TASK_HUMAN=y
CONFIG_APP_COMPANION_SCREEN_POLICY=y
CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS=15000
CONFIG_APP_COMPANION_SCREEN_USER_GRACE_MS=10000
CONFIG_APP_COMPANION_SCREEN_SHOW_ON_DETECTION=y
CONFIG_APP_COMPANION_SCREEN_RETURN_TO_AVATAR_ON_IDLE=y
CONFIG_APP_COMPANION_SUPPRESS_AUTO_CAMERA_PREVIEW=y
CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS=3000
# CONFIG_APP_COMPANION_MODE_BOOT is not set
# CONFIG_APP_AVATAR_CONTROLLER_DEMO is not set
```

## Risks

- The manual/autorun distinction uses `app_companion_autorun_is_running()`. If a future flow keeps autorun marked running while a user intentionally repurposes the same active local task, alarm-time auto-preview remains suppressed until the companion autorun state is stopped.
- If a non-local alarm producer also posts `VIEW_EVENT_ALARM_ON` during companion autorun while the avatar screen is active, the preview jump is suppressed because the UI-level transition is shared.
- The post-gesture timer intentionally skips if the user has navigated away from avatar during the gesture, preserving manual flows at the cost of leaving the last avatar state unchanged until the next policy transition.

## Test Plan

1. Build `examples/factory_firmware`.
2. Boot with `CONFIG_APP_COMPANION_MODE_BOOT` unset and confirm normal boot reaches avatar/eyes via screen policy.
3. Press the physical button and confirm the menu opens.
4. Leave the menu idle longer than `CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS` and confirm avatar/eyes returns.
5. Confirm companion autorun starts the human/person local task.
6. Trigger human/person detection and confirm the device does not auto-switch to `ui_Page_ViewLive`.
7. Confirm the first detection after absence enters `APP_AVATAR_STATE_DETECTED`.
8. Wait past `CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS` and confirm avatar returns to `APP_AVATAR_STATE_DETECTING`.
9. Keep the person present and confirm repeated detections suppress the detected gesture in logs.
10. Open current task/manual preview from the menu and confirm the original camera preview remains available.
11. Confirm RGB/audio alarm behavior remains unchanged.

## Future Extensions

- Voice greeting on first presence detection.
- Backend presence event emitted from the same companion policy.
- Different avatar gestures based on time since last detection.
- Pet and gesture-specific companion reactions.
