from pathlib import Path

from fastapi import FastAPI

from .brain import generate_actions
from .models import CompanionAction, WatcherEvent
from .state import get_state, list_states, update_state_from_event
from .storage import append_jsonl, read_recent_jsonl


APP_DIR = Path(__file__).resolve().parent
EVENTS_PATH = APP_DIR / "events.jsonl"
ACTIONS_PATH = APP_DIR / "actions.jsonl"

app = FastAPI(title="SenseCAP Watcher Companion Backend")

_pending_actions: dict[str, CompanionAction] = {}


def _model_dict(model):
    if hasattr(model, "model_dump"):
        return model.model_dump()
    return model.dict()


@app.get("/health")
def health():
    return {"ok": True}


@app.post("/api/watcher/events")
def receive_watcher_event(event: WatcherEvent):
    event_dict = _model_dict(event)
    append_jsonl(EVENTS_PATH, event_dict)
    print(f"[watcher-event] {event.device_id} {event.event} mood={event.mood} uptime_ms={event.uptime_ms}")

    state = update_state_from_event(event)
    print(f"[watcher-state] {state.device_id} last_event={state.last_event} person_present={state.person_present} mood={state.current_mood}")

    actions = generate_actions(event, state)
    for action in actions:
        _pending_actions[action.action_id] = action
        append_jsonl(ACTIONS_PATH, _model_dict(action))
        print(f"[watcher-action] {action.device_id} {action.action} id={action.action_id} priority={action.priority} reason={action.reason}")

    return {
        "ok": True,
        "received_event": event.event,
        "mood": event.mood,
        "generated_actions": [_model_dict(action) for action in actions],
    }


@app.get("/api/watcher/events/recent")
def recent_events(limit: int = 20):
    return read_recent_jsonl(EVENTS_PATH, limit)


@app.get("/api/watcher/state")
def watcher_states():
    return list_states()


@app.get("/api/watcher/state/{device_id}")
def watcher_state(device_id: str):
    return get_state(device_id)


@app.get("/api/watcher/actions/recent")
def recent_actions(limit: int = 20):
    return read_recent_jsonl(ACTIONS_PATH, limit)


@app.get("/api/watcher/actions/pending")
def pending_actions(device_id: str = "sensecap-watcher"):
    return [
        action
        for action in _pending_actions.values()
        if action.device_id == device_id and action.status == "pending"
    ]


@app.post("/api/watcher/actions/{action_id}/ack")
def ack_action(action_id: str):
    action = _pending_actions.get(action_id)
    if action is None:
        return {
            "ok": False,
            "action_id": action_id,
            "status": "not_found",
            "message": "Action acknowledgement is in-memory for this MVP.",
        }

    action.status = "acknowledged"
    return {"ok": True, "action_id": action_id, "status": action.status}
