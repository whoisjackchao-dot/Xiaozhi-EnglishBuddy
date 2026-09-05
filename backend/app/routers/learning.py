from datetime import datetime, timedelta, timezone
from fastapi import APIRouter, Depends, HTTPException
from pydantic import BaseModel
from sqlalchemy import func
from sqlalchemy.orm import Session
from app.db import get_session
from app.deps import current_device
from app.models import Device, LearningEvent, WrongWordEntry
from app.services.checkin import do_checkin, get_status
from app.services.learning import apply_event

router = APIRouter(prefix="/api/v1/learning", tags=["learning"])

class EventItem(BaseModel):
    event_uuid: str
    word: str
    score: float
    stars: int = 0

class EventsBody(BaseModel):
    events: list[EventItem]

@router.post("/events")
def post_events(body: EventsBody, device: Device = Depends(current_device),
                db: Session = Depends(get_session)):
    accepted = duplicates = 0
    for ev in body.events:
        if apply_event(db, device, ev.model_dump()):
            accepted += 1
        else:
            duplicates += 1
        db.flush()  # 同批重复 event_uuid 需先落库才能被查重逻辑看到
    db.commit()
    return {"accepted": accepted, "duplicates": duplicates}

@router.get("/wrong-words")
def wrong_words(device: Device = Depends(current_device), db: Session = Depends(get_session)):
    rows = db.query(WrongWordEntry).filter_by(device_id=device.id).all()
    return {"words": [{"word": w.word, "wrong_count": w.wrong_count} for w in rows]}

@router.get("/summary")
def summary(days: int = 7, device: Device = Depends(current_device),
            db: Session = Depends(get_session)):
    since = datetime.now(timezone.utc) - timedelta(days=days)
    q = db.query(LearningEvent).filter(LearningEvent.device_id == device.id,
                                       LearningEvent.created_at >= since)
    total = q.count()
    avg = q.with_entities(func.avg(LearningEvent.score)).scalar() or 0.0
    words = q.with_entities(func.count(func.distinct(LearningEvent.word))).scalar()
    return {"total": total, "avg_score": round(float(avg), 1), "practiced_words": words}

class MacBody(BaseModel):
    mac: str

def _by_mac(db: Session, mac: str):
    d = db.query(Device).filter_by(mac=mac).first()
    if d is None:
        raise HTTPException(404, "unknown device mac")
    return d

# mac 身份鉴权：调用方为小智服务端 MCP 工具，设备身份即 mac，非 Bearer
@router.post("/checkin")
def checkin(body: MacBody, db: Session = Depends(get_session)):
    return do_checkin(db, _by_mac(db, body.mac))

# mac 身份鉴权：调用方为小智服务端 MCP 工具，设备身份即 mac，非 Bearer
@router.get("/checkin/status")
def checkin_status(mac: str, db: Session = Depends(get_session)):
    return get_status(db, _by_mac(db, mac))
