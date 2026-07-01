# Companion Action Poller Plan

## Goal

Sprint 6B adds an opt-in firmware action poller for local companion backend integration.
The firmware periodically fetches pending actions, logs supported action content, and
acknowledges each valid parsed action. It does not execute TTS, display text, call an
LLM, alter taskflow behavior, or re-enable camera preview.

## Backend URLs

Pending actions:

```text
GET http://192.168.0.18:8088/api/watcher/actions/pending?device_id=sensecap-watcher
```

Acknowledgement:

```text
POST http://192.168.0.18:8088/api/watcher/actions/{action_id}/ack
```

The acknowledgement body is:

```json
{"device_id":"sensecap-watcher"}
```

## Kconfig Options

Recommended test config:

```text
CONFIG_APP_COMPANION_EVENT_BUS=y
CONFIG_APP_COMPANION_MOOD_ENGINE=y
CONFIG_APP_COMPANION_EVENT_REPORTER=y
CONFIG_APP_COMPANION_ACTION_POLLER=y
CONFIG_APP_COMPANION_ACTION_POLLER_URL="http://192.168.0.18:8088/api/watcher/actions/pending?device_id=sensecap-watcher"
CONFIG_APP_COMPANION_ACTION_POLLER_ACK_URL_BASE="http://192.168.0.18:8088/api/watcher/actions"
CONFIG_APP_COMPANION_ACTION_POLLER_DEVICE_ID="sensecap-watcher"
CONFIG_APP_COMPANION_ACTION_POLLER_INTERVAL_MS=5000
CONFIG_APP_COMPANION_ACTION_POLLER_START_DELAY_MS=15000
CONFIG_APP_COMPANION_ACTION_POLLER_TASK_STACK_SIZE=12288
CONFIG_APP_COMPANION_ACTION_POLLER_TIMEOUT_MS=1500
CONFIG_APP_COMPANION_ACTION_POLLER_MAX_ACTIONS=4
# CONFIG_APP_COMPANION_ACTION_POLLER_APPLY_SET_MOOD is not set
```

Defaults:

```text
CONFIG_APP_COMPANION_ACTION_POLLER=n
CONFIG_APP_COMPANION_ACTION_POLLER_URL="http://192.168.0.18:8088/api/watcher/actions/pending?device_id=sensecap-watcher"
CONFIG_APP_COMPANION_ACTION_POLLER_ACK_URL_BASE="http://192.168.0.18:8088/api/watcher/actions"
CONFIG_APP_COMPANION_ACTION_POLLER_DEVICE_ID="sensecap-watcher"
CONFIG_APP_COMPANION_ACTION_POLLER_INTERVAL_MS=5000
CONFIG_APP_COMPANION_ACTION_POLLER_START_DELAY_MS=15000
CONFIG_APP_COMPANION_ACTION_POLLER_TASK_STACK_SIZE=12288
CONFIG_APP_COMPANION_ACTION_POLLER_TIMEOUT_MS=1500
CONFIG_APP_COMPANION_ACTION_POLLER_MAX_ACTIONS=4
CONFIG_APP_COMPANION_ACTION_POLLER_APPLY_SET_MOOD=n
```

## Polling Interval

The default polling interval is 5000 ms. HTTP GET and ACK requests use a 1500 ms
timeout. Backend failures are logged and the next attempt waits until the normal
interval; there is no aggressive retry loop.

The first poll waits 15000 ms by default so HTTP setup does not overlap the busiest
part of boot. The dedicated task uses a conservative 12288-byte stack. Its 4096-byte
HTTP response buffer and variable-length ACK URL are heap allocated rather than
placed on that task stack. Allocation failures are logged and handled without an
assert, abort, or restart. Parsed JSON is deleted after the capped action-processing
pass, and action data is not retained afterward.

These changes fix the Sprint 6B reboot loop caused by stack exhaustion in the HTTP
polling and JSON processing path.

## Action JSON Shape

Object with `actions` array:

```json
{
  "device_id": "sensecap-watcher",
  "count": 1,
  "actions": [
    {
      "action_id": "abc123",
      "action": "SAY",
      "priority": "normal",
      "status": "pending",
      "reason": "person appeared after absence",
      "payload": {
        "text": "Has vuelto.",
        "mood": "HAPPY_TO_SEE_YOU"
      }
    }
  ]
}
```

Plain list responses are also accepted:

```json
[
  {
    "action_id": "abc123",
    "action": "SAY",
    "payload": {
      "text": "Has vuelto."
    }
  }
]
```

## Supported Actions

- `SAY`: logs `payload.text`; does not speak or display text.
- `LOG`: logs `reason` and the payload JSON.
- `SET_MOOD`: logs `payload.mood`; default config does not apply it.
- `NONE`: logs and acknowledges.
- Unknown action: logs a warning and acknowledges the valid JSON action to avoid
  endless pending loops.

Processing is capped by `CONFIG_APP_COMPANION_ACTION_POLLER_MAX_ACTIONS`.

## Ack Behavior

Each valid parsed action with a non-empty `action_id` is acknowledged after it is
logged. ACK failure is logged and does not affect device behavior. Invalid action
items without `action_id` cannot be acknowledged.

## Failure Behavior

The poller runs in its own FreeRTOS task and performs no HTTP work inside UI,
event bus, taskflow, camera, mood, or reporter callbacks. If WiFi or the backend
is unavailable, it logs the poll failure and continues normally on the next
interval. It keeps no unbounded state.

## Test Plan

1. Build with the recommended test config.
2. Boot normally and confirm avatar/eyes still works.
3. Press the physical button and confirm the menu still opens.
4. Leave the menu idle and confirm avatar/eyes returns.
5. Confirm autorun still starts human/person detection.
6. Trigger `PERSON_APPEARED` and confirm the event reporter still posts to the backend.
7. Confirm the backend creates a pending `SAY` action.
8. Confirm firmware logs the pending `SAY` action text.
9. Confirm firmware acknowledges the action.
10. Confirm the backend no longer returns the acknowledged action as pending.
11. Stop the backend and confirm poll failures are logged while firmware behavior continues normally.
12. Confirm automatic camera preview remains suppressed.
13. Confirm no menu/button, watchdog, storage, model, partition, or flashing regression.

During serial validation, confirm these messages appear in order and that the
watermarks remain nonzero across repeated polls:

```text
app_companion_action_poller: action poller initialized
app_companion_action_poller: action poller started
app_companion_action_poller: stack high watermark start=...
app_companion_action_poller: waiting start delay_ms=15000 before first poll
app_companion_action_poller: stack high watermark after poll=...
app_companion_action_poller: stack high watermark after actions=...
```

With the backend stopped, confirm one failure is logged per configured interval,
the watermark remains nonzero, and the device neither restarts nor enters a tight
retry loop.

Build command:

```sh
cd examples/factory_firmware
idf.py -D CMAKE_POLICY_VERSION_MINIMUM=3.5 build
```

## Future Steps

- Display message bubble
- TTS playback
- Home Assistant command action
- LLM-generated actions
