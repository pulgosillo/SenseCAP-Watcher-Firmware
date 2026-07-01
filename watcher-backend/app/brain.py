from uuid import uuid4

from .models import CompanionAction, DeviceState, WatcherEvent
from .state import utc_now


def _action(
    event: WatcherEvent,
    action: str,
    reason: str | None = None,
    payload: dict | None = None,
    priority: str = "normal",
) -> CompanionAction:
    return CompanionAction(
        action_id=uuid4().hex[:12],
        created_at=utc_now(),
        device_id=event.device_id,
        action=action,
        priority=priority,
        reason=reason,
        payload=payload or {},
    )


def generate_actions(event: WatcherEvent, state: DeviceState) -> list[CompanionAction]:
    if event.event == "PERSON_APPEARED":
        text = "Has vuelto." if event.mood == "HAPPY_TO_SEE_YOU" else "Te veo."
        return [
            _action(
                event,
                "SAY",
                reason="person appeared after absence",
                payload={"text": text, "mood": event.mood},
            )
        ]

    if event.event == "PERSON_LEFT":
        return [_action(event, "LOG", reason="person left", payload={"event": event.event})]

    if event.event == "MENU_OPENED":
        return [_action(event, "LOG", reason="user opened menu", payload={"message": "user opened menu"})]

    if event.event == "MENU_IDLE":
        return [_action(event, "SET_MOOD", reason="menu idle", payload={"mood": "IDLE"})]

    if event.event == "TASK_STARTED":
        return [_action(event, "LOG", reason="watcher task started", payload={"message": "watcher task started"})]

    if event.event == "ERROR":
        return [_action(event, "LOG", reason=event.reason or "watcher error", payload=event.payload or {}, priority="high")]

    return []
