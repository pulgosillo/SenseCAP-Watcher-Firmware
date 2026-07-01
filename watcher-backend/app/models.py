from typing import Any

from pydantic import BaseModel, Field


class WatcherEvent(BaseModel):
    device_id: str = "sensecap-watcher"
    event: str
    mood: str | None = None
    source: str | None = "companion"
    uptime_ms: int | None = None
    reason: str | None = None
    payload: dict[str, Any] | None = None


class CompanionAction(BaseModel):
    action_id: str
    created_at: str
    device_id: str
    action: str
    priority: str = "normal"
    status: str = "pending"
    reason: str | None = None
    payload: dict[str, Any] = Field(default_factory=dict)


class DeviceState(BaseModel):
    device_id: str
    last_event: str | None = None
    current_mood: str | None = None
    person_present: bool = False
    last_person_appeared_at: str | None = None
    last_person_left_at: str | None = None
    last_seen_uptime_ms: int | None = None
    menu_open: bool = False
    task_active: bool = False
    updated_at: str
