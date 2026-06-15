# Companion Presence Policy Plan

## Original Repeated Alert Flow

Companion autorun starts the existing local human/person taskflow. The AI camera inference continues in the taskflow engine and emits matching detections downstream.

For the local human flow, the repeated alert path is:

1. AI camera produces a matching person detection.
2. The alarm trigger forwards alarm text/audio/image data.
3. `main/task_flow_module/tf_module_local_alarm.c` receives `TF_DATA_TYPE_DUALIMAGE_WITH_INFERENCE_AUDIO_TEXT`.
4. `tf_module_local_alarm.c` posts `VIEW_EVENT_ALARM_ON` with `struct tf_module_local_alarm_info`.
5. The same local alarm handler then starts RGB via `app_rgb_set(ALARM, RGB_BLINK_RED)` and sound via `app_audio_player_file()` or `app_audio_player_mem()`.
6. `main/view/view.c` receives `VIEW_EVENT_ALARM_ON` and calls `view_alarm_on()`.
7. `view_alarm_on()` sets `emoticon_disp_id = 1` and sends `LV_EVENT_SCREEN_LOADED` to `ui_Page_ViewAva`.
8. `main/view/ui_manager/ui_events.c` handles the ViewAva screen-loaded event in `viewasl_cb()` and maps `emoticon_disp_id == 1` to `EMOJI_DETECTED`, replaying `detected1.png` / `detected2.png`.
9. `main/app/app_companion_screen_policy.c` also observes `VIEW_EVENT_ALARM_ON` and triggers the companion detected avatar gesture.

Because the taskflow keeps detecting the continuously visible person, this path can retrigger the legacy ViewAva detected animation, the companion avatar gesture, LED, and sound repeatedly.

## Chosen Suppression Point

The presence decision is made in `tf_module_local_alarm.c` before posting `VIEW_EVENT_ALARM_ON`, because RGB/audio side effects happen immediately after the event post and cannot safely wait for asynchronous UI event delivery.

The selected hook is:

```c
app_companion_presence_policy_on_detection();
```

The local alarm module still frees taskflow data normally. For first detections after absence, it posts the UI alarm event exactly as before. For repeated companion presence, it skips posting `VIEW_EVENT_ALARM_ON` because that event drives the original ViewAva detected animation path.

Only repeated companion alert side effects are skipped when:

- `CONFIG_APP_COMPANION_SUPPRESS_REPEATED_ALARM=y`
- companion screen policy is running
- companion autorun is running
- the presence policy decided the current detection is a repeated person-present detection

Suppressed side effects:

- `VIEW_EVENT_ALARM_ON` from `tf_module_local_alarm.c` for repeated companion presence
- local alarm RGB start
- local alarm sound start
- companion detected avatar gesture replay while the same person remains present
- legacy ViewAva `EMOJI_DETECTED` replay while the same person remains present

Preserved behavior:

- inference and taskflow execution
- local alarm event delivery for first detections after absence and non-suppressed contexts
- alarm image/text data flow
- alarm timer/off event behavior
- manual/menu task selection
- existing automatic camera preview suppression

Suppressing only the companion screen policy was insufficient because the original view path also listens to `VIEW_EVENT_ALARM_ON`: `view_alarm_on()` sets `emoticon_disp_id = 1` and reloads `ui_Page_ViewAva`, which causes `viewasl_cb()` to replay `EMOJI_DETECTED`. Gating the local alarm event for repeated companion presence prevents that legacy visual path from firing while leaving inference and first-detection alarms intact.

## Presence State Machine

The policy treats presence as generic person-present state. It does not identify individuals.

```text
NO_PERSON_PRESENT
  on human detection:
    PERSON_PRESENT
    allow one alert/reaction

PERSON_PRESENT
  on repeated human detection:
    update last_seen
    suppress repeated alert/reaction

PERSON_PRESENT
  if now - last_seen > absence_timeout:
    NO_PERSON_PRESENT
    next detection may alert again
```

The implementation uses `esp_timer_get_time()` and stores:

- `s_person_present`
- `s_last_seen_us`
- `s_last_alert_us`

A periodic `esp_timer` checks absence timeout so state can return to `NO_PERSON_PRESENT` even when no further detection event arrives. `VIEW_EVENT_ALARM_OFF` is not used as the only absence signal because it represents alarm UI/timer state, not a reliable person-absent inference result.

The minimum alert interval is an additional safety guard. If `now - s_last_alert_us` is less than `CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS`, the alert is suppressed even if absence timeout already elapsed.

## Visual Presence State Policy

The companion avatar uses the same presence decision as RGB/audio suppression:

```text
absent
  on allowed human detection:
    APP_AVATAR_STATE_DETECTED for CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS
    APP_AVATAR_STATE_DETECTING while person presence or active detection task remains

still present
  on repeated human detection:
    do not replay APP_AVATAR_STATE_DETECTED
    keep or return to APP_AVATAR_STATE_DETECTING

absent timeout
  mark person absent
  do not immediately show APP_AVATAR_STATE_DETECTED
  allow a future detection to show APP_AVATAR_STATE_DETECTED again, subject to the minimum alert interval
```

This keeps `detected1.png` / `detected2.png` as the one-time "person appeared" gesture and uses `detecting1.png` through `detecting5.png` as the sustained watching loop while the person remains continuously present.

The visual suppression gate is intentionally small:

```c
app_companion_presence_should_suppress_detected_visual()
```

There is also a UI-level backstop gate at the legacy visual transition point in `viewasl_cb()`. If a repeated companion event ever reaches that callback, it skips only the `EMOJI_DETECTED` transition and keeps `EMOJI_DETECTING`. For new presence, it returns false so the original detected animation remains visible.

The gate uses the presence reaction already computed by `tf_module_local_alarm.c` before `VIEW_EVENT_ALARM_ON` is posted. It does not depend on reading the current LVGL screen context, so screen-context lock warnings in the companion screen policy cannot cause repeated detected visuals to slip through.

The primary repeated-presence visual suppression is now earlier than the UI path:

```c
app_companion_presence_should_allow_alarm_event()
```

`tf_module_local_alarm.c` checks this before posting `VIEW_EVENT_ALARM_ON`. For repeated companion presence it does not post the event, so `view_alarm_on()` does not start its view alarm timer and no timer-created `VIEW_EVENT_ALARM_OFF` is needed for that suppressed repeat. Other explicit/manual `VIEW_EVENT_ALARM_OFF` posts remain unchanged.

## Kconfig Options

```ini
CONFIG_APP_COMPANION_PRESENCE_HYSTERESIS=y
CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS=8000
CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS=30000
CONFIG_APP_COMPANION_SUPPRESS_REPEATED_ALARM=y
```

Recommended companion test config:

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
CONFIG_APP_COMPANION_PRESENCE_HYSTERESIS=y
CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS=8000
CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS=30000
CONFIG_APP_COMPANION_SUPPRESS_REPEATED_ALARM=y
# CONFIG_APP_COMPANION_MODE_BOOT is not set
# CONFIG_APP_AVATAR_CONTROLLER_DEMO is not set
```

## Logs

The policy logs:

- `person became present`
- `new presence: detected gesture allowed`
- `person still present; repeated alert suppressed`
- `person still present; keeping detecting loop, detected gesture suppressed`
- `person absent after timeout`
- `person absent; next detection may trigger detected gesture`
- `alert allowed`
- `alert suppressed by min interval`

The screen policy logs:

- `detected gesture started`
- `detected gesture ended; returning to detecting`
- `repeated presence: detected gesture suppressed`
- `keeping detecting loop`

The legacy ViewAva visual gate logs:

- `visual detected allowed: new presence`
- `visual detected suppressed: person still present`
- `keeping detecting loop instead of detected`

`tf_module_local_alarm.c` logs `Companion repeated alarm side effects suppressed` when RGB/audio are skipped for a repeated companion detection.

The local alarm event gate logs:

- `local_alarm: first companion detection; posting VIEW_EVENT_ALARM_ON`
- `local_alarm: repeated companion detection; suppressing VIEW_EVENT_ALARM_ON`
- `local_alarm: repeated companion detection; keeping detecting loop`

## Test Plan

1. Build `examples/factory_firmware`.
2. Boot with `CONFIG_APP_COMPANION_MODE_BOOT` unset and confirm normal boot reaches avatar/eyes.
3. Press the physical button and confirm the menu opens.
4. Leave the menu idle longer than `CONFIG_APP_COMPANION_SCREEN_IDLE_TIMEOUT_MS` and confirm avatar/eyes returns.
5. Confirm companion autorun starts the human/person local task.
6. Put a person in view and confirm the first detection triggers one avatar/LED/audio alert and shows `detected1.png` / `detected2.png`.
7. Wait past `CONFIG_APP_COMPANION_DETECTION_GESTURE_DURATION_MS` and confirm the avatar enters the `detecting1.png` through `detecting5.png` loop.
8. Keep the person continuously in view and confirm repeated detections log suppression without retriggering sound, LED, or the detected avatar gesture.
9. Leave view for longer than `CONFIG_APP_COMPANION_PRESENCE_ABSENCE_TIMEOUT_MS`, then return and confirm the next detection alerts again unless blocked by the configured minimum alert interval.
10. Confirm automatic camera preview remains suppressed during companion autorun detection.
11. Start a task manually from the menu and confirm manual task selection still works.
12. Confirm no partition, SPIFFS, storage, model, Himax firmware, nvsfactory, flashing, or direct camera start/stop paths changed.

## Known Limitations

- The guard is intentionally scoped to companion autorun context through `app_companion_autorun_is_running()` and `app_companion_screen_policy_is_running()`. If future UX allows a manual task to run while autorun remains marked active, repeated local alarm side effects may still be suppressed.
- The absence timeout is inferred from lack of local alarm detections, not from an explicit negative inference event.
- With the recommended defaults, returning after 8 seconds can still be suppressed until the 30 second minimum alert interval has elapsed. Set `CONFIG_APP_COMPANION_PRESENCE_ALERT_MIN_INTERVAL_MS=0` or below the absence timeout for immediate re-alert after absence.
