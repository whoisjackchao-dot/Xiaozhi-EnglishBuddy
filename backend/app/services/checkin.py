from datetime import date, datetime, timedelta, timezone
from zoneinfo import ZoneInfo

from sqlalchemy.orm import Session

from app.models import Checkin

BEIJING_TZ = ZoneInfo("Asia/Shanghai")


def _now_utc() -> datetime:
    return datetime.now(timezone.utc)


def today_in_beijing(now_utc: datetime | None = None) -> date:
    """Return the calendar date in Beijing (Asia/Shanghai).

    Target users are Beijing primary-school students, so check-in days must not
    depend on the server's local timezone. Naive datetimes are treated as UTC.
    """
    now = now_utc if now_utc is not None else _now_utc()
    if now.tzinfo is None:
        now = now.replace(tzinfo=timezone.utc)
    return now.astimezone(BEIJING_TZ).date()


def _streak(db: Session, device_id: int, today: date | None = None) -> int:
    dates = {c.date for c in db.query(Checkin).filter_by(device_id=device_id).all()}
    today = today or today_in_beijing()
    start = today if today in dates else (today - timedelta(days=1) if (today - timedelta(days=1)) in dates else None)
    if start is None:
        return 0
    n, cur = 0, start
    while cur in dates:
        n += 1
        cur -= timedelta(days=1)
    return n


def do_checkin(db: Session, device, today: date | None = None) -> dict:
    today = today or today_in_beijing()
    row = db.query(Checkin).filter_by(device_id=device.id, date=today).first()
    if row:
        return {"checked": True, "streak": _streak(db, device.id, today), "already": True}
    db.add(Checkin(device_id=device.id, date=today))
    db.commit()
    return {"checked": True, "streak": _streak(db, device.id, today), "already": False}


def get_status(db: Session, device, today: date | None = None) -> dict:
    today = today or today_in_beijing()
    return {
        "streak": _streak(db, device.id, today),
        "total": db.query(Checkin).filter_by(device_id=device.id).count(),
        "today_checked": db.query(Checkin).filter_by(device_id=device.id, date=today).count() > 0,
    }
