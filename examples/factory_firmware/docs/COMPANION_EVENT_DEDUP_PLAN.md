# Companion Event Deduplication Plan

## Observed Issue

The local backend can receive duplicate companion transition events, especially repeated `PERSON_LEFT` while the person is already absent.

Example sequence:

```text
PERSON_LEFT
PERSON_APPEARED
PERSON_LEFT
PERSON_LEFT
PERSON_APPEARED
```

Sprint 5C-fix deduplicates companion events before they reach the mood engine, HTTP reporter, or future integrations.

Follow-up hardening makes the presence policy authoritative for person transitions. The event bus remains a second safety layer, but `PERSON_APPEARED` and `PERSON_LEFT` are now emitted only by the presence policy transition handlers.

## Where Dedup Is Applied

Presence transition ownership is applied in `app_companion_presence_policy.c`:

- detection owns `ABSENT -> PRESENT` and publishes `PERSON_APPEARED`
- the presence timer owns `PRESENT -> ABSENT` and publishes `PERSON_LEFT`
- every detection refreshes `last_seen` before any transition decision
- read-only presence queries do not publish `PERSON_LEFT`

Deduplication is also applied in `app_companion_events_publish_with_reason(...)`, inside the companion event bus.

This keeps downstream behavior consistent:

- Mood engine sees accepted transition events only.
- HTTP reporter receives deduplicated events and keeps its own filtering rules.
- Future integrations inherit the same transition-level event stream.

The behavior is controlled by:

```text
CONFIG_APP_COMPANION_EVENT_DEDUP=y
```

The default is enabled.

## State Machine

The event bus tracks lightweight internal state:

```c
APP_COMPANION_PERSON_STATE_UNKNOWN
APP_COMPANION_PERSON_STATE_ABSENT
APP_COMPANION_PERSON_STATE_PRESENT

APP_COMPANION_TASK_STATE_UNKNOWN
APP_COMPANION_TASK_STATE_INACTIVE
APP_COMPANION_TASK_STATE_ACTIVE

APP_COMPANION_MENU_STATE_UNKNOWN
APP_COMPANION_MENU_STATE_NOT_MENU
APP_COMPANION_MENU_STATE_MENU_ACTIVE
APP_COMPANION_MENU_STATE_MENU_IDLE
```

No HTTP, camera, taskflow, storage, model, partition, Himax, nvsfactory, or flashing logic is touched.

## Presence Transition Table

| Current state | Event | Result |
| --- | --- | --- |
| Unknown/Absent | `PERSON_APPEARED` | Set Present, publish |
| Present | `PERSON_APPEARED` | Suppress |
| Unknown/Present | `PERSON_LEFT` | Set Absent, publish |
| Absent | `PERSON_LEFT` | Suppress |
| Unknown/Absent | `PERSON_STILL_PRESENT` | Set Present, publish |
| Present | first `PERSON_STILL_PRESENT` in current presence window | Publish |
| Present | repeated `PERSON_STILL_PRESENT` in same presence window | Suppress |

`PERSON_STILL_PRESENT` remains filtered by the HTTP reporter unless `CONFIG_APP_COMPANION_EVENT_REPORTER_REPORT_STILL_PRESENT=y`.

The presence policy transition table is stricter:

| Presence state | Input | Result |
| --- | --- | --- |
| Absent | Detection | Update `last_seen`, set Present, publish `PERSON_APPEARED` |
| Present | Detection | Update `last_seen`, do not publish `PERSON_APPEARED` |
| Present | Timer sees `now - last_seen > absence_timeout` | Set Absent, publish `PERSON_LEFT` |
| Absent | Timer | Do nothing, never publish `PERSON_LEFT` |

## Task Transition Table

| Current state | Event | Result |
| --- | --- | --- |
| Unknown/Inactive | `TASK_STARTED` | Set Active, publish |
| Active | `TASK_STARTED` | Suppress |
| Unknown/Active | `TASK_STOPPED` | Set Inactive, publish |
| Inactive | `TASK_STOPPED` | Suppress |

This suppresses duplicate `TASK_STARTED` caused by both the autorun start request and the taskflow start event.

`ERROR` is published normally for now and clears the internal task-active state because the screen policy emits it from the taskflow stop/error path.

## Menu Transition Table

| Current state | Event | Result |
| --- | --- | --- |
| Unknown/Idle | `MENU_OPENED` | Set Menu Active, publish |
| Menu Active | `MENU_OPENED` | Suppress |
| Unknown/Menu Active | `MENU_IDLE` | Set Menu Idle, publish |
| Menu Idle | `MENU_IDLE` | Suppress |

Menu dedup is intentionally simple. It prevents continuous menu-open or menu-idle spam without owning navigation.

## Logging

Accepted events log:

```text
event accepted: PERSON_APPEARED reason=presence detected
event accepted: PERSON_LEFT reason=presence absence timeout
```

Suppressed events log:

```text
event dedup suppressed: PERSON_LEFT already absent
event dedup suppressed: PERSON_APPEARED already present
event dedup suppressed: TASK_STARTED already active
event dedup suppressed: MENU_OPENED already active
```

## Test Plan

1. Build firmware.
2. Flash app only.
3. Start local FastAPI backend.
4. Boot Watcher.
5. Enter frame and confirm the backend receives exactly one `PERSON_APPEARED`.
6. Stay in frame and confirm the backend does not receive repeated `PERSON_APPEARED`.
7. Leave frame for the absence timeout and confirm the backend receives exactly one `PERSON_LEFT`.
8. Stay out of frame and confirm the backend does not receive repeated `PERSON_LEFT`.
9. Re-enter frame and confirm the backend receives exactly one `PERSON_APPEARED`.
10. Confirm menu/button still works.
11. Confirm visual/avatar behavior remains unchanged.
12. Confirm camera preview remains suppressed.
13. Confirm no storage/model/partition changes.

Build command:

```sh
cd examples/factory_firmware
idf.py -D CMAKE_POLICY_VERSION_MINIMUM=3.5 build
```

## Known Limitations

- `APP_COMPANION_EVENT_ERROR` is not deduplicated yet.
- Menu state is coarse and only deduplicates `MENU_OPENED` and `MENU_IDLE`.
- The event bus does not persist state across reboot, which is intentional.
