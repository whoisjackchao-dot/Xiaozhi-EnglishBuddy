from sqlalchemy.orm import Session
from app.models import Device, LearningEvent, WrongWordEntry

def apply_event(db: Session, device: Device, ev: dict) -> bool:
    """返回 False 表示重复事件（幂等去重）。调用方负责 commit。"""
    exists = (
        db.query(LearningEvent)
        .filter(
            LearningEvent.device_id == device.id,
            LearningEvent.event_uuid == ev["event_uuid"],
        )
        .first()
    )
    if exists:
        return False
    db.add(LearningEvent(event_uuid=ev["event_uuid"], device_id=device.id,
                         word=ev["word"], score=ev["score"], stars=ev.get("stars", 0)))
    entry = db.query(WrongWordEntry).filter_by(device_id=device.id, word=ev["word"]).first()
    if ev["score"] < 50:
        if entry is None:
            entry = WrongWordEntry(device_id=device.id, word=ev["word"],
                                   wrong_count=0, streak=0)
            db.add(entry)
        entry.wrong_count += 1
        entry.streak = 0
    elif ev["score"] >= 70 and entry is not None:
        entry.streak += 1
        if entry.streak >= 3:
            db.delete(entry)
    return True
