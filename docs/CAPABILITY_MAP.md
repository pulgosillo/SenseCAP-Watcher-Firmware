# SenseCAP Watcher Factory Firmware Capability Map

This map captures the original factory firmware vision/taskflow capabilities that can be reused by companion behavior. It is intentionally documentation-only: no camera pipeline, taskflow, partition, SPIFFS, or `nvsfactory` behavior is changed.

## Summary

The factory firmware already has a reusable Himax/WiseEye AI camera path built around `tf_module_ai_camera`. The taskflow engine starts the AI camera module, selects either a local model or a cloud-downloaded model, streams 416x416 preview/inference events from the Himax SSCMA client, filters inference results through configurable conditions, and emits taskflow data when a condition passes.

Three local taskflows are already embedded:

| Local task id | Taskflow | Local model | Classes/conditions | Current reaction |
| --- | --- | --- | --- | --- |
| `0` | Local Gesture Detection | `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_GESTURE` | `paper > 0` | Alarm trigger text `"paper gesture detected"`, local alarm, SenseCraft alarm |
| `1` | Local Pet Detection | `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_APPLE` | `dog > 0 OR cat > 0` | Alarm trigger text `"dog or cat detected"`, local alarm, SenseCraft alarm |
| `2` | Local Human Detection | `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_PERSON` | `person > 0` | Alarm trigger text `"human detected"`, local alarm, SenseCraft alarm |

The existing visual reaction is not a companion adapter yet. It is the original detection UI: detecting/detected avatar emoji, live preview with boxes/classes, alarm ring, optional detected image/text, RGB blink, and alarm audio.

## AI Camera Constants

| Constant | Value | Meaning |
| --- | ---: | --- |
| `TF_MODULE_AI_CAMERA_MODES_INFERENCE` | `0` | Run model inference with `AT+INVOKE` and parse inference results. |
| `TF_MODULE_AI_CAMERA_MODES_SAMPLE` | `1` | Sample camera frames without model inference. Conditions always pass. |
| `TF_MODULE_AI_CAMERA_MODEL_TYPE_CLOUD` | `0` | Download/select cloud model, stored in Himax model slot `4`. |
| `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_PERSON` | `1` | Built-in local person/human model. |
| `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_APPLE` | `2` | Built-in local model used by the firmware's pet detection taskflow. Name is misleading; the taskflow checks `dog` and `cat`. |
| `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_GESTURE` | `3` | Built-in local gesture model. Current taskflow checks class `paper`. |
| `TF_MODULE_AI_CAMERA_SHUTTER_TRIGGER_CONSTANTLY` | `0` | Continuously allow output when conditions/silent period pass. |
| `TF_MODULE_AI_CAMERA_SHUTTER_TRIGGER_BY_UI` | `1` | Output only after UI shutter trigger. |
| `TF_MODULE_AI_CAMERA_SHUTTER_TRIGGER_BY_INPUT` | `2` | Output only after taskflow input event. |
| `TF_MODULE_AI_CAMERA_SHUTTER_TRIGGER_ONCE` | `3` | Output once after module start. |
| `TF_MODULE_AI_CAMERA_CONDITIONS_COMBO_AND` | `0` | All conditions must match. |
| `TF_MODULE_AI_CAMERA_CONDITIONS_COMBO_OR` | `1` | Any condition may match. |
| `TF_MODULE_AI_CAMERA_CONDITION_MODE_PRESENCE_DETECTION` | `0` | Trigger when a class transitions between absent and present. |
| `TF_MODULE_AI_CAMERA_CONDITION_MODE_VALUE_COMPARE` | `1` | Trigger when detected class count compares to configured number. |
| `TF_MODULE_AI_CAMERA_CONDITION_MODE_NUM_CHANGE` | `2` | Trigger when detected class count changes. |
| `TF_MODULE_AI_CAMERA_CONDITION_TYPE_LESS` | `0` | Count `< num`. |
| `TF_MODULE_AI_CAMERA_CONDITION_TYPE_EQUAL` | `1` | Count `== num`. |
| `TF_MODULE_AI_CAMERA_CONDITION_TYPE_GREATER` | `2` | Count `> num`. |
| `TF_MODULE_AI_CAMERA_CONDITION_TYPE_NOT_EQUAL` | `3` | Count `!= num`. |
| `TF_MODULE_AI_CAMERA_OUTPUT_TYPE_SMALL_IMG_ONLY` | `0` | Emit 416x416 image plus inference only. |
| `TF_MODULE_AI_CAMERA_OUTPUT_TYPE_SMALL_IMG_AND_LARGE_IMG` | `1` | Capture 640x480 image before emitting dual-image result. |

## Algorithm Types

`sscma_client_invoke_with_reply_extraction()` reads `/data/algorithm/type` and `/data/algorithm/categroy` or `/data/algorithm/category` from the Himax invoke reply.

| Constant | Value | Current handling |
| --- | ---: | --- |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_UNDEFINED` | `0` | No special handling. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_FOMO` | `1` | Parsed through detection category when reported as detection. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_PFLD` | `2` | Fetches points as `INFERENCE_TYPE_POINT`; confidence threshold is not set for this type. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_YOLO` | `3` | Detection model; sets IoU/confidence thresholds and fetches boxes. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_IMCLS` | `4` | Fetches classes as `INFERENCE_TYPE_CLASS`. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_YOLO_POSE` | `5` | Threshold setup exists, but event parsing logs that YOLO pose is not supported yet. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_YOLO_V8` | `6` | Detection threshold setup; boxes are fetched through detection category. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_NVIDIA_DET` | `7` | Detection category support if Himax reports category `DET`. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_TYPE_YOLO_WORLD` | `8` | Detection threshold setup. |

Algorithm categories:

| Constant | Value | Meaning |
| --- | ---: | --- |
| `TF_MODULE_AI_CAMERA_ALGORITHM_CAT_UNDEFINED` | `0` | Unknown/unspecified. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_CAT_DET` | `1` | Detection boxes. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_CAT_POSE` | `2` | Pose class of algorithms. |
| `TF_MODULE_AI_CAMERA_ALGORITHM_CAT_CLS` | `3` | Classification class of algorithms. |

## Result Types

| Type | Payload | Produced by | Consumed by |
| --- | --- | --- | --- |
| `struct tf_module_ai_camera_preview_info` | `tf_data_image` plus `tf_data_inference_info` | `sscma_on_event()` for 416x416 replies | `view_image_preview_flush()` directly under LVGL lock |
| `tf_data_dualimage_with_inference_t` | Small image, optional large image, inference | `tf_module_ai_camera` taskflow output | `tf_module_alarm_trigger`, other wired modules |
| `tf_data_dualimage_with_audio_text_t` | Dual image, inference, configured audio/text | `tf_module_alarm_trigger` | `tf_module_local_alarm`, remote alarm modules |
| `struct tf_module_local_alarm_info` | Duration, image/text display flags, image/text | `tf_module_local_alarm` | `VIEW_EVENT_ALARM_ON` UI handler |
| `struct view_data_taskflow_status` | Task ids, engine status, module status | `app_taskflow` callbacks | UI, MQTT status reporting |

Inference payload details:

| `tf_data_inference_type` | Backing SSCMA type | UI support |
| --- | --- | --- |
| `INFERENCE_TYPE_BOX` | `sscma_client_box_t` | Live preview draws boxes and class labels. |
| `INFERENCE_TYPE_CLASS` | `sscma_client_class_t` | Live preview lists class labels and scores. |
| `INFERENCE_TYPE_POINT` | `sscma_client_point_t` | Parsed, but current preview UI does not draw points. |
| `INFERENCE_TYPE_KEYPOINT` | `sscma_client_keypoint_t` | Defined, but not observed in current AI camera parsing. |

## Relevant Files

| File | Responsibility |
| --- | --- |
| `examples/factory_firmware/main/task_flow_module/tf_module_ai_camera.h` | AI camera modes, model types, condition modes, algorithm types/categories, output/result structs, module state. |
| `examples/factory_firmware/main/task_flow_module/tf_module_ai_camera.c` | Himax SSCMA client setup, model selection/update, preview/inference start, condition filtering, taskflow output posting. |
| `examples/factory_firmware/main/task_flow_module/common/tf_module_data_type.h` | Shared taskflow data types for images, inference, audio/text augmentation. |
| `examples/factory_firmware/main/app/app_taskflow.c` | Registers taskflow modules, embeds local gesture/pet/human taskflows, starts local/cloud/BLE/SR/CMD taskflows, posts taskflow status. |
| `examples/factory_firmware/main/data_defs.h` | Application event ids, including taskflow, AI camera, alarm, voice interaction, and control events. |
| `examples/factory_firmware/main/task_flow_module/tf_module_alarm_trigger.c` | Converts AI camera detection output into audio/text-enriched alarm payloads. |
| `examples/factory_firmware/main/task_flow_module/tf_module_local_alarm.c` | Posts UI alarm event, starts RGB blink, plays default or supplied alarm audio. |
| `examples/factory_firmware/main/task_flow_module/tf_module_sensecraft_alarm.c` | Sends detection alarm to SenseCraft. |
| `examples/factory_firmware/main/task_flow_module/tf_module_http_alarm.c` | HTTP notification/event reporting module. |
| `examples/factory_firmware/main/task_flow_module/tf_module_uart_alarm.c` | UART alarm/reporting module. |
| `examples/factory_firmware/main/view/view.c` | Main UI event handler for alarm, taskflow, and AI-camera-ready events. |
| `examples/factory_firmware/main/view/view_alarm.c` | Detection alarm visual UI: image/text display, alarm arc, temporary avatar/live transitions, detected emoji flag. |
| `examples/factory_firmware/main/view/view_image_preview.c` | Live camera preview and box/class overlay rendering. |
| `examples/factory_firmware/main/view/ui_manager/ui_events.c` | UI callbacks that start local human/pet/gesture taskflows and switch detection emoji states. |
| `examples/factory_firmware/main/app/app_avatar_controller.c` | Current companion-facing avatar state API. |
| `examples/factory_firmware/main/app/app_companion_mode.c` | Current companion boot greeting/standby sequence. |

## Event And Result Flow

Text diagram of the current local detection path:

```text
User selects local task in UI
  ui_events.c:
    loctask2c_cb -> local_task_id = 2 human
    loctask3c_cb -> local_task_id = 1 pet
    loctask4c_cb -> local_task_id = 0 gesture
  posts VIEW_EVENT_TASK_FLOW_START_BY_LOCAL

app_taskflow.c __view_event_handler
  maps local_task_id to local_taskflow_human / local_taskflow_pet / local_taskflow_gesture
  calls tf_engine_flow_set()

task_flow_engine
  instantiates and wires modules from JSON
  starts ai camera -> alarm trigger -> local alarm and SenseCraft alarm

tf_module_ai_camera.c __start / ai_camera_task
  sets model:
    cloud model -> model slot 4, optional OTA/model-info update
    local model -> model type 1/2/3
  gets model classes
  sets Himax sensor to 416x416
  posts VIEW_EVENT_AI_CAMERA_READY
  starts invoke/sample on SSCMA client

Himax SSCMA callback: sscma_on_event()
  receives 416x416 event replies
  extracts base64 image
  extracts boxes/classes/points depending on algorithm metadata
  calls view_image_preview_flush() for live preview
  checks conditions, silent period, shutter
  emits tf_data_dualimage_with_inference_t to taskflow wires
  optionally requests 640x480 capture before output

tf_module_alarm_trigger.c __event_handler
  accepts TF_DATA_TYPE_DUALIMAGE_WITH_INFERENCE
  adds configured text/audio
  emits TF_DATA_TYPE_DUALIMAGE_WITH_INFERENCE_AUDIO_TEXT

tf_module_local_alarm.c __event_handler
  posts VIEW_EVENT_ALARM_ON with tf_module_local_alarm_info
  starts RGB blink
  plays supplied audio or default alarm audio

view.c __view_event_handler
  handles VIEW_EVENT_ALARM_ON
  calls view_alarm_on()

view_alarm.c
  sets emoticon_disp_id = 1
  displays detected image/text where enabled
  shows alarm indicator on live page
  may switch avatar/live focus
  timer posts VIEW_EVENT_ALARM_OFF

VIEW_EVENT_ALARM_OFF
  local alarm turns RGB off
  view_alarm_off() hides alarm UI and returns avatar/live state
```

## Existing UI/Avatar Reactions

| Trigger | Existing behavior |
| --- | --- |
| Local task selected | UI sets `local_task_id`, opens guide or avatar view, and starts detecting emoji. |
| `VIEW_EVENT_AI_CAMERA_READY` | UI opens avatar/guide/live context for the running camera task. |
| Live 416x416 preview | `view_image_preview_flush()` decodes image and draws boxes/classes on `ui_Page_ViewLive`. |
| Detection alarm on | `view_alarm_on()` sets `emoticon_disp_id = 1`; `viewasl_cb()` maps that to `EMOJI_DETECTED`. |
| Detection alarm off | `view_alarm_off()` resets `emoticon_disp_id = 0`; avatar view returns to `EMOJI_DETECTING`. |
| Local alarm | RGB blink red and default alarm audio. |

## Reusable Hook Points

| Hook point | Location | Pros | Cautions |
| --- | --- | --- | --- |
| Taskflow module after AI camera output | Add a small module wired after `ai camera` or in parallel with `alarm trigger` | Gets structured `tf_data_dualimage_with_inference_t` with classes, counts, scores, images, and taskflow context. Reuses all model/inference code. | Requires taskflow JSON rewiring or a registered module. Must copy/free taskflow payloads correctly. |
| AI camera output path | `tf_module_ai_camera.c` before/after `tf_event_post()` | Earliest structured detection point, before alarm-specific conversion. | Higher risk: touches core camera module and all taskflows. Prefer not as first sprint. |
| Alarm trigger input/output | `tf_module_alarm_trigger.c` | Existing detection-positive point with original alert text. | Loses "no longer present" signals unless condition mode is changed. It is alarm-specific. |
| `VIEW_EVENT_ALARM_ON` / `VIEW_EVENT_ALARM_OFF` listener | New app component registering to app event loop | Minimal behavior change; can drive avatar detected/standby without changing taskflow JSON. | Receives alarm-level events, not raw inference class/score. Cannot distinguish human/pet/gesture unless text/image/task id is inferred from current flow. |
| `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL` listener | New app component | Knows selected local mode before inference starts; can set detecting avatar state. | Selection is not the same as detection. |
| Taskflow status callback | `app_taskflow.c` or event listener for `VIEW_EVENT_TASK_FLOW_STATUS` | Knows engine start/stop/error lifecycle. | No detection result data. |
| Existing `app_avatar_controller_set_state()` | `app_avatar_controller.c` | Stable thin API for companion avatar states. | Must respect LVGL locking and avoid fighting original UI event callbacks. |

## Risks And Unknowns

| Item | Risk/unknown |
| --- | --- |
| `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_APPLE` | Constant name does not match pet taskflow usage. Need confirm Himax model slot 2 classes on hardware. |
| Gesture semantics | Current local gesture task detects class `paper`; actual gesture taxonomy may live in the Himax model and should be observed from runtime model classes/logs. |
| Lost-human behavior | Current local human task uses `VALUE_COMPARE person > 0`, so it emits positives only. Presence/lost transitions are supported by `PRESENCE_DETECTION`, but local taskflow JSON does not use that mode today. |
| Condition filter | A condition must pass all 5 entries in `condition_trigger_buf` because threshold equals buffer size. This creates stability but adds latency and suppresses transient detections. |
| YOLO pose/keypoints | Constants exist, but `sscma_on_event()` logs YOLO pose as not supported and the preview UI does not draw points/keypoints. |
| Event ownership | `VIEW_EVENT_AI_CAMERA_PREVIEW` exists in `data_defs.h`, but current `tf_module_ai_camera` flushes preview directly to `view_image_preview_flush()` rather than posting this event. |
| Memory ownership | Taskflow payloads contain heap-owned images/classes/inference arrays. Any adapter must deep-copy or consume/free exactly like existing modules. |
| UI contention | Original detection UI changes pages, `emoticon_disp_id`, audio, and RGB. Companion avatar updates must avoid fighting those transitions. |

## Recommended Next Step

Build a documentation-backed, opt-in companion adapter as a thin event/taskflow bridge. The lowest-risk first sprint is to listen to existing `VIEW_EVENT_TASK_FLOW_START_BY_LOCAL`, `VIEW_EVENT_ALARM_ON`, `VIEW_EVENT_ALARM_OFF`, and `VIEW_EVENT_TASK_FLOW_STOP` events, then drive `app_avatar_controller_set_state()` without touching camera inference, partitioning, SPIFFS, or `nvsfactory`.

After that is stable, add a proper taskflow companion adapter module that can receive `tf_data_dualimage_with_inference_t` in parallel with `alarm trigger`. That gives class-aware behavior for human/pet/gesture while preserving the original model and taskflow machinery.
