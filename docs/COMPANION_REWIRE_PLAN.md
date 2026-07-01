# Companion Rewire Plan

This plan proposes how to reuse the original factory firmware vision/taskflow capabilities through a thin companion layer. It does not implement the adapter yet.

## Goal

Use the existing Himax/WiseEye AI camera, taskflow engine, local models, condition filtering, and UI/audio/avatar primitives instead of adding a new camera pipeline or duplicating inference code.

Target shape:

```text
original vision/taskflow result
  -> companion event adapter
  -> app_avatar_controller
  -> companion avatar state
```

## Principles

1. Keep `tf_module_ai_camera` as the only camera/model inference owner.
2. Keep local taskflows as the source of human, pet, and gesture detection.
3. Add companion behavior as a listener/adapter first, not as a replacement for alarms or UI.
4. Route avatar changes through `app_avatar_controller_set_state()`.
5. Do not touch flashing, partitions, SPIFFS setup, `nvsfactory`, HTTP/API/Home Assistant, or model OTA behavior.

## Proposed Architecture

```text
Himax SSCMA camera
  -> tf_module_ai_camera
  -> taskflow event output: tf_data_dualimage_with_inference_t
  -> existing alarm trigger/local alarm/SenseCraft alarm
  -> companion adapter
  -> normalized companion events
  -> app_avatar_controller_set_state()
```

The adapter should initially be an app-level component, for example `app_companion_vision_adapter`, that registers to existing application events. Once that is stable, it can become or be complemented by a taskflow module that receives inference payloads directly.

## Phase 1: Event-Only Adapter

Use only existing app events:

| Existing event | Adapter interpretation | Avatar action |
| --- | --- | --- |
| `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL` | User selected local human/pet/gesture mode. | `APP_AVATAR_STATE_DETECTING` |
| `VIEW_EVENT_AI_CAMERA_READY` | Camera/model is running and preview/inference started. | Keep or refresh `APP_AVATAR_STATE_DETECTING` |
| `VIEW_EVENT_ALARM_ON` | Existing taskflow detected something and raised an alarm. | `APP_AVATAR_STATE_DETECTED` |
| `VIEW_EVENT_ALARM_OFF` | Existing alarm window ended. | Return to `APP_AVATAR_STATE_DETECTING` if taskflow is still running, otherwise `APP_AVATAR_STATE_STANDBY` |
| `VIEW_EVENT_TASK_FLOW_STOP` | Detection task stopped. | `APP_AVATAR_STATE_STANDBY` |
| `VIEW_EVENT_TASK_FLOW_ERROR` | Taskflow/camera error. | `APP_AVATAR_STATE_ERROR` |

This phase is intentionally coarse. It confirms that companion state can follow the original firmware lifecycle without touching AI camera internals.

Limitations:

| Limitation | Reason |
| --- | --- |
| Cannot reliably distinguish human/pet/gesture from `VIEW_EVENT_ALARM_ON` alone. | Alarm payload contains image/text but not a normalized task type. |
| Cannot detect "human lost" from current local human taskflow. | Current local human condition is `person > 0`, not presence transition mode. |
| Cannot access scores/boxes/classes. | App events are alarm-level events, not raw inference events. |

## Phase 2: Companion Taskflow Adapter Module

Add a small taskflow module that accepts `TF_DATA_TYPE_DUALIMAGE_WITH_INFERENCE` and emits an app-level companion event with normalized metadata. Wire it in parallel with the existing alarm path:

```text
ai camera
  -> alarm trigger -> local alarm / SenseCraft alarm
  -> companion adapter module -> VIEW_EVENT_COMPANION_VISION
```

Candidate normalized event:

```c
typedef enum {
    APP_COMPANION_VISION_UNKNOWN = 0,
    APP_COMPANION_VISION_HUMAN,
    APP_COMPANION_VISION_PET,
    APP_COMPANION_VISION_GESTURE,
} app_companion_vision_kind_t;

typedef struct {
    app_companion_vision_kind_t kind;
    bool present;
    uint8_t count;
    uint8_t score_max;
    char class_name[64];
    intmax_t task_id;
    intmax_t current_task_id;
} app_companion_vision_event_t;
```

The module should inspect `tf_data_inference_info.classes`, `INFERENCE_TYPE_BOX`, and `INFERENCE_TYPE_CLASS`. It should not own camera setup, model selection, thresholds, or preview drawing.

## Phase 3: Class-Aware Companion Behavior

Once raw inference events are available, map existing capabilities to companion states:

| Source result | Companion event | Avatar state now | Future behavior |
| --- | --- | --- | --- |
| `person` count > 0 | Human detected | `APP_AVATAR_STATE_DETECTED` or `APP_AVATAR_STATE_LISTENING` | Begin local wake/listen policy if enabled. |
| `person` transitions to 0 | Human lost | `APP_AVATAR_STATE_STANDBY` | End attention window. |
| `dog` or `cat` count > 0 | Pet detected | `APP_AVATAR_STATE_DETECTED` | Pet-specific reaction. |
| `paper` or future gesture class > 0 | Gesture detected | `APP_AVATAR_STATE_DETECTED` | Convert to future intent event. |
| No result or task stopped | No target | `APP_AVATAR_STATE_STANDBY` | Idle loop. |
| Camera/taskflow error | Vision error | `APP_AVATAR_STATE_ERROR` | Recovery UX/logging. |

Human-lost support likely requires changing or adding a companion-specific taskflow condition from `VALUE_COMPARE person > 0` to `PRESENCE_DETECTION person`, or adding adapter-side tracking over raw inference frames. Adapter-side tracking is preferable if it can observe raw preview/inference continuously; changing original local taskflow behavior should be deferred until the compatibility impact is clear.

## Candidate Hook Designs

### Option A: App Event Listener First

Add `app_companion_vision_adapter.c` under `examples/factory_firmware/main/app/`.

Responsibilities:

| Function | Responsibility |
| --- | --- |
| `app_companion_vision_adapter_init()` | Register event handlers. |
| event handler | Convert taskflow/alarm lifecycle events to avatar states. |
| internal state | Track whether a detection task appears active and latest local task id. |

Pros:

| Pro | Detail |
| --- | --- |
| Very low risk | Does not modify taskflow JSON or AI camera module. |
| Easy rollback | Single app component. |
| Good first integration test | Proves avatar can follow original detection lifecycle. |

Cons:

| Con | Detail |
| --- | --- |
| Coarse data | Alarm-level events do not expose raw class/score. |
| Ambiguous detection type | Needs local task id tracking or later raw inference adapter. |

### Option B: Taskflow Adapter Module

Add `tf_module_companion_adapter` under `task_flow_module/`.

Responsibilities:

| Function | Responsibility |
| --- | --- |
| `__event_handler()` | Accept `TF_DATA_TYPE_DUALIMAGE_WITH_INFERENCE`. |
| inference parser | Identify class hits and counts from existing `tf_data_inference_info`. |
| event publisher | Post a compact companion event to `app_event_loop_handle`. |
| memory handling | Deep-copy only what is needed, then free taskflow payload correctly. |

Pros:

| Pro | Detail |
| --- | --- |
| Class-aware | Can distinguish `person`, `dog`, `cat`, gesture classes. |
| Reuses taskflow wiring | No new inference path. |
| Keeps companion behavior modular | Adapter can be wired only into companion taskflows. |

Cons:

| Con | Detail |
| --- | --- |
| Requires JSON wiring | Existing local taskflows need an additional output branch. |
| More memory-risk | Must follow taskflow payload ownership rules. |
| Slightly larger blast radius | New taskflow module registration and flow changes. |

## Rewire Examples

### Current Human Taskflow

```text
ai camera(local person, person > 0)
  -> alarm trigger("human detected")
  -> local alarm + SenseCraft alarm
```

### Proposed Companion-Aware Human Taskflow

```text
ai camera(local person, person > 0)
  -> alarm trigger("human detected")
  -> local alarm + SenseCraft alarm
  -> companion adapter(kind=human, present=true)
  -> avatar controller(APP_AVATAR_STATE_DETECTED or LISTENING)
```

### Proposed Future Presence-Aware Human Flow

```text
ai camera(local person, presence detection on person)
  -> companion adapter(kind=human, present changed)
  -> present=true: avatar detected/listening
  -> present=false: avatar standby
```

Only consider this after verifying it does not break original local human detection semantics.

## Minimal Implementation Sprint

Recommended next sprint:

1. Add an app-level `app_companion_vision_adapter` that listens to existing events only.
2. Track latest local task id from `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL`.
3. Map local task start/camera ready to `APP_AVATAR_STATE_DETECTING`.
4. Map `VIEW_EVENT_ALARM_ON` to `APP_AVATAR_STATE_DETECTED`.
5. Map `VIEW_EVENT_ALARM_OFF` to detecting or standby based on tracked task active state.
6. Map `VIEW_EVENT_TASK_FLOW_STOP` to standby and `VIEW_EVENT_TASK_FLOW_ERROR` to error.
7. Keep all existing alarm, RGB, audio, preview, and taskflow behavior intact.

Acceptance criteria:

| Criterion | Expected result |
| --- | --- |
| Firmware builds | No new camera/model/partition changes. |
| Original local human/pet/gesture tasks still start from UI | Existing UI and alarm behavior remains. |
| Avatar follows detection lifecycle | Detecting while task active, detected during alarm, standby after stop. |
| Adapter is removable | Deleting adapter init returns firmware to previous behavior. |

## Later Sprint

After event-only integration is proven, add a taskflow-level adapter for normalized class-aware companion events. That is the right point to support:

| Future feature | Needed signal |
| --- | --- |
| Human detected/listening | Raw or normalized `person` hit. |
| Human lost/standby | Presence transition or adapter-side absence timeout. |
| Pet reaction | `dog`/`cat` hit. |
| Gesture intent | Gesture class hit and score. |
| Confidence policy | Max score and count from inference payload. |

## Open Questions

| Question | How to answer |
| --- | --- |
| What classes does local model type `2` actually expose? | Log Himax model classes at runtime during pet task start. |
| What classes does local gesture model expose beyond `paper`? | Log Himax model classes at runtime during gesture task start. |
| Should companion suppress original alarm audio/RGB? | Defer. Current instruction is reuse and observe, not alter original behavior. |
| Should human detection become continuous presence? | Defer until raw inference adapter or a separate companion-specific taskflow exists. |
| Does `VIEW_EVENT_AI_CAMERA_PREVIEW` need reviving? | Not for first sprint; current preview is direct function call. |

## Recommendation

Implement Phase 1 first. It provides a safe, reversible bridge from original detection lifecycle events to `app_avatar_controller` and validates user-facing companion behavior without changing inference, taskflow semantics, flashing, storage, or model handling.
