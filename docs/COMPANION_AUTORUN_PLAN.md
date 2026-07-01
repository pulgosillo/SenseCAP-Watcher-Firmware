# Companion Autorun Plan

## Goal

Run companion behavior in the background by automatically launching one existing local vision taskflow after normal boot. The original firmware UI, menu, configuration flows, task selection, AI camera pipeline, model handling, partitioning, flashing, and `nvsfactory` behavior must remain unchanged.

The recommended implementation is opt-in and default-off behind `CONFIG_APP_COMPANION_AUTORUN`.

## Local Task Inventory

The local taskflows are defined in `examples/factory_firmware/main/app/app_taskflow.c`.

| Local menu id | Taskflow JSON | Taskflow ids | Model type | Detection classes | User-facing task |
| --- | --- | --- | --- | --- | --- |
| `0` | `local_taskflow_gesture` | `tlid=1`, `ctd=1` | `model_type=3` | `paper` | Gesture detection |
| `1` | `local_taskflow_pet` | `tlid=2`, `ctd=2` | `model_type=2` | `dog`, `cat` | Pet detection |
| `2` | `local_taskflow_human` | `tlid=3`, `ctd=3` | `model_type=1` | `person` | Human/person detection |

`data_defs.h` documents `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL` as `uint32_t, 0: GESTURE, 1: PET, 2: HUMAN`.

## Menu Launch Path

The menu callbacks in `examples/factory_firmware/main/view/ui_manager/ui_events.c` use this path:

1. Human detection: `loctask2c_cb()` sets `local_task_id = 2`.
2. Pet detection: `loctask3c_cb()` sets `local_task_id = 1`.
3. Gesture detection: `loctask4c_cb()` sets `local_task_id = 0`.
4. When usage guide is disabled, each callback posts:

```c
esp_event_post_to(app_event_loop_handle,
                  VIEW_EVENT_BASE,
                  VIEW_EVENT_TASK_FLOW_START_BY_LOCAL,
                  &local_task_id,
                  sizeof(local_task_id),
                  pdMS_TO_TICKS(10000));
```

The backend handler is `__view_event_handler()` in `app_taskflow.c`. For `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL`, it maps ids `0`, `1`, and `2` to the built-in local JSON strings and calls:

```c
tf_engine_flow_set(p_task_flow, len);
```

This is the safest reusable launch path. It starts the same local taskflow as the menu without duplicating camera, Himax/WiseEye, inference, alarm, RGB, audio, preview, or UI feedback logic.

## Answers From Code Inspection

1. The menu starts local tasks by posting `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL`; the backend function that handles it is `__view_event_handler()` in `app_taskflow.c`.
2. The exact local ids are `0` gesture, `1` pet, `2` human.
3. Human/person detection is id `2`, `local_taskflow_human`, `tlid=3`, class `person`; pet detection is id `1`, `local_taskflow_pet`, `tlid=2`, classes `dog` and `cat`; gesture detection is id `0`, `local_taskflow_gesture`, `tlid=1`, class `paper`.
4. The taskflow engine stores the current parsed flow in `gp_engine->cur_flow_root`, current metadata in `gp_engine->tf_info`, and current status in `gp_engine->status`. App-level cached reporting state is stored in `gp_taskflow->status`.
5. The current task is stopped by posting `VIEW_EVENT_TASK_FLOW_STOP`, which calls `tf_engine_stop()` when the engine status is running, starting, or paused.
6. A new local task is started by posting `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL` with local id `0`, `1`, or `2`.
7. Yes. `tf_engine_flow_set()` queues a new flow, and the engine task logs `STOP LAST TASK`, then calls `__stop()` and `__clear()` before parsing/running the new flow.
8. There is no explicit taskflow-engine-ready event. `app_taskflow_init()` synchronously calls `tf_engine_init()` and registers taskflow modules before returning.
9. `VIEW_EVENT_AI_CAMERA_READY` means the AI camera module has started and returned to preview/inference resolution. It is emitted from `tf_module_ai_camera.c` after a task has already started; it is not a prerequisite event for starting the first local task.
10. Yes. Any app component can start a local task without menu UI by posting `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL`.
11. The safest boot point is after `view_init()` and `app_init()` have completed, with a conservative `esp_timer` delay. The timer should check `tf_engine_status_get()` and skip autorun if a task is already running, starting, or paused.
12. The likely menu breakage in the latest firmware is the boot companion/avatar path: `CONFIG_APP_COMPANION_MODE_BOOT` calls `app_companion_mode_start()`, which uses `app_avatar_controller_set_state()`. The avatar controller calls `ensure_avatar_screen()` and opens `ui_Page_ViewAva`, which can steal page/focus state from the original menu.
13. Keep the menu accessible by not manually switching LVGL screens, not forcing avatar mode, not consuming menu events, and letting menu-generated local task starts override the running task through the original taskflow engine semantics.

## Recommended Boot Timing

Use `app_companion_autorun_start()` after `app_init()` returns in `task_app_init()`. The function should not start the task immediately. It should create or use an `esp_timer` and post the local start event only after a conservative delay.

Recommended default delay: `10000 ms`.

Rationale:

- `board_init()` has initialized storage, LVGL, RGB/audio, SSCMA client, and RTC.
- `view_init()` has initialized the original UI.
- `app_init()` has created the event loop, initialized taskflow engine/modules, and registered the `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL` handler.
- The delay avoids racing boot-time UI and network setup.

## Proposed Minimal Implementation

Add:

- `examples/factory_firmware/main/app/app_companion_autorun.h`
- `examples/factory_firmware/main/app/app_companion_autorun.c`

Public API:

```c
void app_companion_autorun_init(void);
void app_companion_autorun_start(void);
void app_companion_autorun_stop(void);
bool app_companion_autorun_is_running(void);
```

Behavior:

- Feature defaults off with `CONFIG_APP_COMPANION_AUTORUN=n`.
- When enabled, `main.c` initializes and starts autorun only behind `CONFIG_APP_COMPANION_AUTORUN`.
- Autorun uses `esp_timer_start_once()` with `CONFIG_APP_COMPANION_AUTORUN_START_DELAY_MS`.
- The timer callback checks `tf_engine_status_get()`.
- If the engine is running, starting, or paused, autorun skips and does not fight the existing task.
- If the engine is idle/stopped, autorun posts `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL` with the selected local id.
- No LVGL screen calls are made.
- No avatar screen is forced.
- No camera or inference pipeline is created.

Kconfig:

- `CONFIG_APP_COMPANION_AUTORUN`: default `n`
- `CONFIG_APP_COMPANION_AUTORUN_TASK_HUMAN`: default selected task
- `CONFIG_APP_COMPANION_AUTORUN_TASK_PET`
- `CONFIG_APP_COMPANION_AUTORUN_TASK_GESTURE`
- `CONFIG_APP_COMPANION_AUTORUN_START_DELAY_MS`: default `10000`
- `CONFIG_APP_COMPANION_AUTORUN_RETRY_ON_STOP`: default `n`
- `CONFIG_APP_COMPANION_AUTORUN_RETRY_DELAY_MS`: default `30000`

Retry-on-stop should remain disabled by default. There is no reliable distinction between a user intentionally stopping the autorun task and an unexpected stop, so automatic retry can fight the menu. A future retry policy should only retry when the stop/error source is unambiguously not user initiated.

## How To Avoid Breaking The Menu

- Keep `CONFIG_APP_COMPANION_MODE_BOOT` disabled when menu accessibility is required.
- Do not call `app_avatar_controller_set_state()` from autorun.
- Do not call `lv_pm_open_page()`, `_ui_screen_change()`, or directly manipulate LVGL objects from autorun.
- Use only `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL`, the same event used by the menu.
- Before autorun posts the event, check taskflow status and skip if anything is already active.
- Do not register handlers that consume or block menu events.
- Keep autorun default-off so normal firmware behavior remains unchanged unless explicitly enabled.

## Manual Menu Override

Manual menu task selection should win by using the original taskflow mechanism:

- If autorun has not fired yet and the user starts a task, the autorun timer checks engine status and skips.
- If autorun has already started a task and the user starts another local task, `tf_engine_flow_set()` queues the new flow; the engine stops and clears the previous flow before running the new one.
- If the user stops a task from the menu, autorun should not immediately restart it. Retry is disabled by default for this reason.

## Recommended Default Task

Human/person detection is the recommended default:

- It is already implemented as local id `2`.
- It uses `local_taskflow_human`.
- It detects class `person`.
- It is the requested default companion behavior and does not require new model code.

## Risks

| Risk | Mitigation |
| --- | --- |
| Autorun races boot or UI initialization. | Start only after `app_init()` and with a conservative timer delay. |
| Autorun overrides a manually selected task. | Check `tf_engine_status_get()` before posting; skip if active. |
| Autorun fights manual stop. | Keep retry disabled by default. |
| Menu becomes inaccessible due to avatar forcing. | Autorun must not call avatar controller or LVGL page APIs. |
| Starting local task still causes original UI feedback screens. | This is original firmware behavior from taskflow events; autorun should not add extra screen transitions. |
| `CONFIG_APP_COMPANION_MODE_BOOT` conflicts with menu. | Prefer menu accessibility; leave boot companion mode disabled and document the conflict. |

## Test Plan

1. Build:

```sh
cd examples/factory_firmware
idf.py -D CMAKE_POLICY_VERSION_MINIMUM=3.5 build
```

2. Flash app only. App at `0x110000` can be flashed with `--no-stub`.
3. Do not touch storage unless assets changed.
4. Do not touch `nvsfactory`.
5. Boot the device.
6. Confirm the original menu is still accessible before autorun fires.
7. Confirm logs show `app_companion_autorun` scheduling the selected task after the configured delay.
8. Confirm after the delay the selected local task starts automatically.
9. With the default task, confirm human/person detection works.
10. Manually select pet or gesture from the menu and confirm original task switching still works.
11. Stop/change the task from the menu and confirm autorun is not immediately re-posted.
12. Confirm no logs show companion autorun opening avatar screens or manipulating LVGL.

Expected key logs:

- `CONFIG_APP_COMPANION_AUTORUN enabled: scheduling local task autorun`
- `Scheduling local human task autorun in 10000 ms`
- `Starting local human task via VIEW_EVENT_TASK_FLOW_START_BY_LOCAL`
- Existing taskflow log: `event: VIEW_EVENT_TASK_FLOW_START_BY_LOCAL:2`

## Flashing Reminder

- App partition starts at `0x110000`.
- Use app-only flashing with `--no-stub`.
- Do not touch partition table.
- Do not touch flashing logic.
- Do not touch storage unless SPIFFS assets changed.
- Do not touch `nvsfactory`.
