# Companion Event And Mood Plan

Sprint 5A adds a small internal companion event bus and mood engine so later companion behavior can subscribe to normalized events instead of hardcoding behavior directly inside presence and screen policy modules.

## Events

| Event | Meaning |
| --- | --- |
| `APP_COMPANION_EVENT_PERSON_APPEARED` | Presence policy observed a new person after absence. |
| `APP_COMPANION_EVENT_PERSON_STILL_PRESENT` | Presence policy observed repeated presence inside the active presence window. |
| `APP_COMPANION_EVENT_PERSON_LEFT` | Presence policy absence timeout elapsed. |
| `APP_COMPANION_EVENT_MENU_OPENED` | Screen policy detected user/menu interaction. |
| `APP_COMPANION_EVENT_MENU_IDLE` | Screen policy returned from menu after idle timeout. |
| `APP_COMPANION_EVENT_TASK_STARTED` | Autorun or taskflow event started or resumed a task. |
| `APP_COMPANION_EVENT_TASK_STOPPED` | Taskflow stopped. |
| `APP_COMPANION_EVENT_ALARM_SUPPRESSED` | Presence hysteresis suppressed a repeated alarm reaction. |
| `APP_COMPANION_EVENT_ERROR` | Taskflow or companion layer entered an error path. |

## Moods

| Mood | Meaning |
| --- | --- |
| `APP_COMPANION_MOOD_IDLE` | Default quiet state. |
| `APP_COMPANION_MOOD_CURIOUS` | Person recently left; short transition before idle. |
| `APP_COMPANION_MOOD_HAPPY_TO_SEE_YOU` | New person appeared. |
| `APP_COMPANION_MOOD_ATTENTIVE` | Person or task remains active. |
| `APP_COMPANION_MOOD_SLEEPY` | Reserved for future low-activity behavior. |
| `APP_COMPANION_MOOD_BUSY_MENU` | User is interacting with menu. |
| `APP_COMPANION_MOOD_ERROR` | Error state. |

## Initial Mapping

| Event | Mood |
| --- | --- |
| `PERSON_APPEARED` | `HAPPY_TO_SEE_YOU` |
| `PERSON_STILL_PRESENT` | `ATTENTIVE` |
| `PERSON_LEFT` | `CURIOUS`, then `IDLE` after a short timeout |
| `MENU_OPENED` | `BUSY_MENU` |
| `MENU_IDLE` | `ATTENTIVE` if presence is known, otherwise `IDLE` |
| `TASK_STARTED` | `ATTENTIVE` |
| `TASK_STOPPED` | `ATTENTIVE` if presence is known, otherwise `IDLE` |
| `ALARM_SUPPRESSED` | `ATTENTIVE` |
| `ERROR` | `ERROR` |

## Avatar Mapping

| Mood | Avatar state |
| --- | --- |
| `HAPPY_TO_SEE_YOU` | `APP_AVATAR_STATE_DETECTED` |
| `ATTENTIVE` | `APP_AVATAR_STATE_DETECTING` |
| `IDLE` | `APP_AVATAR_STATE_STANDBY` |
| `CURIOUS` | `APP_AVATAR_STATE_DETECTING` |
| `BUSY_MENU` | No forced avatar state |
| `ERROR` | `APP_AVATAR_STATE_ERROR` |

## Shadow Mode

`CONFIG_APP_COMPANION_MOOD_SHADOW_MODE` defaults to `y` when the mood engine is enabled.

In shadow mode the event bus logs published events and the mood engine logs mood transitions, but the mood engine does not call `app_avatar_controller_set_state()`. Existing companion behavior remains owned by the current autorun, presence hysteresis, and screen policy code paths.

This is the intended validation mode for Sprint 5A. Device logs should show whether mood decisions match current behavior before the mood engine is allowed to drive avatar state.

## Kconfig

| Option | Default |
| --- | --- |
| `CONFIG_APP_COMPANION_EVENT_BUS` | `y` when companion autorun, screen policy, or boot mode is enabled; otherwise `n` |
| `CONFIG_APP_COMPANION_MOOD_ENGINE` | `n` |
| `CONFIG_APP_COMPANION_MOOD_SHADOW_MODE` | `y` when mood engine is enabled |

## Next Steps

1. Validate event logs during autorun, menu interaction, repeated presence, absence timeout, and task errors.
2. Compare mood transition logs with existing avatar behavior while shadow mode remains enabled.
3. Add explicit tests or a replay harness for event-to-mood mapping.
4. After validation, consider enabling mood-driven avatar updates for selected events while keeping `BUSY_MENU` non-invasive.
5. Keep camera, storage, model, partition, and taskflow semantics unchanged unless a later sprint explicitly scopes those changes.
