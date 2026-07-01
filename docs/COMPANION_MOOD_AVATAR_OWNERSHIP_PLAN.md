# Companion Mood Avatar Ownership Plan

## Current Baseline Ownership Model

The validated companion firmware still uses the existing screen and presence policies as the primary owners of avatar behavior:

- `app_companion_screen_policy` decides when detection, idle return, and protected-screen rules may request avatar states.
- `app_companion_presence_policy` owns person-present hysteresis, including first detection after absence, repeated-presence suppression, and absence timeout.
- Local alarm and UI hooks still provide the RGB/audio/avatar side effects that were validated before the mood engine existed.
- `app_companion_mood` listens to companion events and records mood transitions, but default firmware behavior must remain unchanged.

This keeps the known-good boot, button/menu flow, autorun, camera preview suppression, and presence hysteresis behavior intact.

## Why Shadow Mode Existed

Shadow mode lets the mood engine observe events and log mood decisions without owning the avatar. It was added so event ordering and mood transitions could be validated against real device behavior before moving visual ownership into the mood layer.

When `CONFIG_APP_COMPANION_MOOD_SHADOW_MODE=y`, the mood engine must never call `app_avatar_controller_set_state(...)`.

## New Mood-Driven Avatar Opt-In Mode

Sprint 5B adds an explicit opt-in path where the mood engine may request avatar states. This path is disabled by default and is only active when all of the following are true:

- `CONFIG_APP_COMPANION_MOOD_ENGINE=y`
- `CONFIG_APP_COMPANION_MOOD_SHADOW_MODE=n`
- `CONFIG_APP_COMPANION_MOOD_DRIVES_AVATAR=y`

Even when enabled, the mood engine must ask `app_companion_screen_policy_can_mood_drive_avatar()` before changing the avatar. If screen context cannot be read safely, the transition is skipped.

The mood engine also suppresses duplicate state requests and enforces `CONFIG_APP_COMPANION_MOOD_AVATAR_MIN_UPDATE_INTERVAL_MS` between avatar updates.

## Kconfig Matrix

| Event bus | Mood engine | Shadow mode | Mood drives avatar | Result |
| --- | --- | --- | --- | --- |
| `n` | unavailable | unavailable | unavailable | No mood engine or mood avatar ownership |
| `y` | `n` | unavailable | unavailable | Events may be logged, mood engine inactive |
| `y` | `y` | `y` | `n` or `y` | Mood logs only; avatar drive disabled by shadow mode |
| `y` | `y` | `n` | `n` | Mood logs only; avatar drive disabled by config |
| `y` | `y` | `n` | `y` | Mood engine may drive avatar after screen-policy approval |

Recommended first validation:

```text
CONFIG_APP_COMPANION_EVENT_BUS=y
CONFIG_APP_COMPANION_MOOD_ENGINE=y
CONFIG_APP_COMPANION_MOOD_SHADOW_MODE=y
CONFIG_APP_COMPANION_MOOD_DRIVES_AVATAR=n
```

Recommended second validation:

```text
CONFIG_APP_COMPANION_EVENT_BUS=y
CONFIG_APP_COMPANION_MOOD_ENGINE=y
CONFIG_APP_COMPANION_MOOD_SHADOW_MODE=n
CONFIG_APP_COMPANION_MOOD_DRIVES_AVATAR=y
CONFIG_APP_COMPANION_MOOD_AVATAR_MIN_UPDATE_INTERVAL_MS=1000
```

## Mood-To-Avatar Mapping

| Mood | Avatar state |
| --- | --- |
| `APP_COMPANION_MOOD_IDLE` | `APP_AVATAR_STATE_STANDBY` |
| `APP_COMPANION_MOOD_CURIOUS` | `APP_AVATAR_STATE_DETECTING` |
| `APP_COMPANION_MOOD_HAPPY_TO_SEE_YOU` | `APP_AVATAR_STATE_DETECTED` |
| `APP_COMPANION_MOOD_ATTENTIVE` | `APP_AVATAR_STATE_DETECTING` |
| `APP_COMPANION_MOOD_SLEEPY` | `APP_AVATAR_STATE_STANDBY` |
| `APP_COMPANION_MOOD_BUSY_MENU` | No avatar change |
| `APP_COMPANION_MOOD_ERROR` | `APP_AVATAR_STATE_ERROR` |

`BUSY_MENU` never forces avatar. Menu ownership has priority.

`HAPPY_TO_SEE_YOU` is reached from `PERSON_APPEARED`, which is emitted by the presence policy only for a new presence after absence or after the alert guard allows it. Repeated detections while a person remains present emit `PERSON_STILL_PRESENT` and map to `ATTENTIVE`, keeping the detecting loop instead of replaying detected visuals.

## Protected Screen Rules

The mood engine may drive avatar only when the screen policy says it is safe.

Denied contexts:

- Screen policy is not running.
- LVGL screen context cannot be read.
- Active menu use before idle timeout.
- Settings/config screens.
- Task preview/configuration screens.
- Critical screens such as startup, loading, OTA, battery, push-to-talk, or unknown screens.

Allowed contexts:

- Avatar entry/view screens.
- Menu/home screens only after existing idle-return rules allow avatar return.

## Known Risks

- Screen policy and mood policy can both request avatar states while the opt-in mode is enabled. Duplicate mood requests are suppressed, but full single-owner migration is deferred.
- Existing detection gesture timers remain active in screen policy. This preserves baseline behavior but means mood-driven `DETECTED` still coexists with existing timeout logic.
- The helper is intentionally conservative. If LVGL context is unavailable or unknown, mood avatar updates are skipped.

## Test Plan

Phase 1, shadow/default behavior:

- Build firmware with mood shadow mode enabled and mood avatar drive disabled.
- Confirm boot to avatar/eyes still works.
- Confirm physical button opens menu.
- Confirm menu idle returns to avatar/eyes.
- Confirm autorun still starts human detection.
- Confirm automatic camera preview remains suppressed in companion mode.
- Confirm first detection after absence triggers LED/audio and detected visuals.
- Confirm repeated presence does not repeat LED/audio or detected visuals.
- Confirm logs include `mood avatar drive disabled: shadow mode`.

Phase 2, opt-in mood avatar drive:

- Build firmware with shadow mode disabled and mood avatar drive enabled.
- Confirm mood logs show mappings and applied avatar states.
- Confirm `BUSY_MENU` logs `mood avatar skipped: busy menu` and does not force avatar.
- Confirm `PERSON_APPEARED` maps to detected once after absence.
- Confirm `PERSON_STILL_PRESENT` maps to detecting.
- Confirm repeated detected visual and LED/audio suppression remain intact.
- Confirm protected screens log `mood avatar skipped: protected screen`.
- Confirm button/menu flow and manual task controls remain usable.
- Confirm automatic camera preview remains suppressed.

## Future Migration Steps

- Add explicit ownership handoff from screen policy to mood policy once opt-in behavior is validated.
- Move detection gesture timeout decisions behind mood state instead of screen policy timers.
- Replace scattered local avatar hooks with companion events.
- Add conflict telemetry for screen-policy versus mood-policy avatar requests.
- Eventually make the mood engine the single companion avatar decision owner after repeated device validation.
