# SenseCAP Watcher Backend

Minimal local macOS companion backend for SenseCAP Watcher events and planned companion actions.

This Sprint 6A backend:

- receives watcher events
- appends events to `app/events.jsonl`
- keeps lightweight in-memory device state
- generates simple companion actions
- appends actions to `app/actions.jsonl`
- exposes events, state, and actions for debugging

It does not require Docker, a database, cloud services, authentication, firmware polling, TTS, or an LLM.

## Setup

```bash
cd watcher-backend
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
```

## Run

```bash
uvicorn app.main:app --host 0.0.0.0 --port 8088 --reload
```

The watcher can continue posting events to:

```text
http://192.168.0.18:8088/api/watcher/events
```

## Test

Health:

```bash
curl http://localhost:8088/health
```

Post an event:

```bash
curl -X POST http://localhost:8088/api/watcher/events \
  -H "Content-Type: application/json" \
  -d '{
    "device_id": "sensecap-watcher",
    "event": "PERSON_APPEARED",
    "mood": "HAPPY_TO_SEE_YOU",
    "source": "companion",
    "uptime_ms": 123456,
    "reason": "presence detected",
    "payload": {}
  }'
```

Example generated action:

```json
{
  "action_id": "abc123def456",
  "created_at": "2026-06-17T14:30:00Z",
  "device_id": "sensecap-watcher",
  "action": "SAY",
  "priority": "normal",
  "status": "pending",
  "reason": "person appeared after absence",
  "payload": {
    "text": "Has vuelto.",
    "mood": "HAPPY_TO_SEE_YOU"
  }
}
```

## Endpoints

- `GET /health`
- `POST /api/watcher/events`
- `GET /api/watcher/events/recent?limit=20`
- `GET /api/watcher/state`
- `GET /api/watcher/state/{device_id}`
- `GET /api/watcher/actions/recent?limit=20`
- `GET /api/watcher/actions/pending?device_id=sensecap-watcher`
- `POST /api/watcher/actions/{action_id}/ack`

## Notes

Pending action acknowledgement is intentionally in-memory for this MVP. Restarting the backend clears the pending queue, while historical generated actions remain available in `app/actions.jsonl`.

## Future Next Steps

- firmware polling for pending actions
- TTS service
- LLM integration
- Home Assistant bridge
- persistent SQLite storage
