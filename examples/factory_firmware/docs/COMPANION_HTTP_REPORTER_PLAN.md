# Companion HTTP Event Reporter Plan

## Goal

Sprint 5C adds an opt-in companion HTTP event reporter for local backend integration.

Local backend:

```text
POST http://192.168.0.18:8088/api/watcher/events
```

## Kconfig Options

Recommended test config:

```text
CONFIG_APP_COMPANION_EVENT_BUS=y
CONFIG_APP_COMPANION_MOOD_ENGINE=y
CONFIG_APP_COMPANION_EVENT_REPORTER=y
CONFIG_APP_COMPANION_EVENT_REPORTER_URL="http://192.168.0.18:8088/api/watcher/events"
CONFIG_APP_COMPANION_EVENT_REPORTER_TIMEOUT_MS=1500
CONFIG_APP_COMPANION_EVENT_REPORTER_QUEUE_SIZE=8
# CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_STILL_PRESENT is not set
# CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_SUPPRESSED_ALARMS is not set
```

Defaults:

```text
CONFIG_APP_COMPANION_EVENT_REPORTER=n
CONFIG_APP_COMPANION_EVENT_REPORTER_URL="http://192.168.0.18:8088/api/watcher/events"
CONFIG_APP_COMPANION_EVENT_REPORTER_TIMEOUT_MS=1500
CONFIG_APP_COMPANION_EVENT_REPORTER_QUEUE_SIZE=8
CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_STILL_PRESENT=n
CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_SUPPRESSED_ALARMS=n
```

Enabling `CONFIG_APP_COMPANION_EVENT_REPORTER` selects `CONFIG_APP_COMPANION_EVENT_BUS`.

## Event Filtering

Reported by default:

- `APP_COMPANION_EVENT_PERSON_APPEARED`
- `APP_COMPANION_EVENT_PERSON_LEFT`
- `APP_COMPANION_EVENT_MENU_OPENED`
- `APP_COMPANION_EVENT_MENU_IDLE`
- `APP_COMPANION_EVENT_TASK_STARTED`
- `APP_COMPANION_EVENT_TASK_STOPPED`
- `APP_COMPANION_EVENT_ERROR`

Skipped by default:

- `APP_COMPANION_EVENT_PERSON_STILL_PRESENT`
- `APP_COMPANION_EVENT_ALARM_SUPPRESSED`

The skipped events can be enabled with `CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_STILL_PRESENT` and `CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_SUPPRESSED_ALARMS`.

## Queue And Task Design

The companion event bus calls `app_companion_event_reporter_on_event(...)` only when the reporter is enabled. The callback path filters the event, copies the event id and optional reason into a fixed-size queue item, and calls `xQueueSend(..., 0)`.

A dedicated FreeRTOS task consumes the queue and performs the HTTP POST using `esp_http_client`. UI, camera, taskflow, presence policy, and mood callbacks do not perform HTTP work.

If the queue is full, the new event is dropped and a warning is logged.

## JSON Payload

Example payload:

```json
{
  "device_id": "sensecap-watcher",
  "event": "PERSON_APPEARED",
  "mood": "HAPPY_TO_SEE_YOU",
  "source": "companion",
  "uptime_ms": 123456,
  "reason": "presence detected",
  "payload": {}
}
```

The mood field is the current companion mood when `CONFIG_APP_COMPANION_MOOD_ENGINE=y`; otherwise it is `null`.

## Failure Behavior

HTTP uses `CONFIG_APP_COMPANION_EVENT_REPORTER_TIMEOUT_MS`, defaulting to 1500 ms. A failed POST is retried at most once by the reporter task, then discarded. Backend outages do not accumulate unbounded events and do not change companion behavior.

Required logs include:

- reporter initialized
- reporter started
- event queued
- event dropped because queue full
- event skipped by config
- POST start
- POST success with status code
- POST failed with esp_err/status
- backend URL at startup

## Test Plan

1. Build with the recommended test config.
2. Boot normally and confirm avatar/eyes still works.
3. Press the physical button and confirm the menu still opens.
4. Leave the menu idle and confirm avatar/eyes returns.
5. Confirm autorun still starts human/person detection.
6. Trigger `PERSON_APPEARED` and confirm the backend receives a JSON POST.
7. Wait past the absence timeout and confirm `PERSON_LEFT` is posted.
8. Confirm repeated still-present events and suppressed alarms are not posted with defaults.
9. Stop the backend and confirm POST failures are logged while firmware behavior continues normally.
10. Confirm automatic camera preview remains suppressed.
11. Manually start tasks from the menu and confirm task functionality remains usable.

Build command:

```sh
cd examples/factory_firmware
idf.py -D CMAKE_POLICY_VERSION_MINIMUM=3.5 build
```

## Future Steps

- Auth token
- Cloud relay
- Home Assistant bridge
- LLM/TTS trigger
