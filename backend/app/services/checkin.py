from datetime import date, timedelta

from sqlalchemy.orm import Session

from app.models import Checkin


def _streak(db: Session, device_id: int) -> int:
    dates = {c.date for c in db.query(Checkin).filter_by(device_id=device_id).all()}
    today = date.today()
    start = today if today in dates else (today - timedelta(days=1) if (today - timedelta(days=1)) in dates else None)
    if start is None:
        return 0
    n, cur = 0, start
    while cur in dates:
        n += 1
        cur -= timedelta(days=1)
    return n


def do_checkin(db: Session, device) -> dict:
    today = date.today()
    row = db.query(Checkin).filter_by(device_id=device.id, date=today).first()
    if row:
        return {"checked": True, "streak": _streak(db, device.id), "already": True}
    db.add(Checkin(device_id=device.id, date=today))
    db.commit()
    return {"checked": True, "streak": _streak(db, device.id), "already": False}


def get_status(db: Session, device) -> dict:
    today = date.today()
    return {
        "streak": _streak(db, device.id),
        "total": db.query(Checkin).filter_by(device_id=device.id).count(),
        "today_checked": db.query(Checkin).filter_by(device_id=device.id, date=today).count() > 0,
    }
