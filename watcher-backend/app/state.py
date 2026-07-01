from datetime import UTC, datetime

from .models import DeviceState, WatcherEvent


_states: dict[str, DeviceState] = {}


def utc_now() -> str:
    return datetime.now(UTC).isoformat().replace("+00:00", "Z")


def get_state(device_id: str) -> DeviceState:
    if device_id not in _states:
        _states[device_id] = DeviceState(device_id=device_id, updated_at=utc_now())
    return _states[device_id]


def update_state_from_event(event: WatcherEvent) -> DeviceState:
    state = get_state(event.device_id)
    now = utc_now()

    if event.event == "PERSON_APPEARED":
        state.person_present = True
        state.current_mood = event.mood
        state.last_person_appeared_at = now
        state.last_seen_uptime_ms = event.uptime_ms
    elif event.event == "PERSON_LEFT":
        state.person_present = False
        state.current_mood = event.mood
        state.last_person_left_at = now
    elif event.event == "MENU_OPENED":
        state.menu_open = True
        state.current_mood = event.mood
    elif event.event == "MENU_IDLE":
        state.menu_open = False
        state.current_mood = event.mood
    elif event.event == "TASK_STARTED":
        state.task_active = True
        state.current_mood = event.mood
    elif event.event == "TASK_STOPPED":
        state.task_active = False
        state.current_mood = event.mood
    elif event.mood is not None:
        state.current_mood = event.mood

    state.last_event = event.event
    state.updated_at = now
    _states[event.device_id] = state
    return state


def list_states() -> list[DeviceState]:
    return list(_states.values())
