from fastapi import Depends, HTTPException, Request
from sqlalchemy.orm import Session
from app.db import get_session
from app.models import Device


def current_device(request: Request, db: Session = Depends(get_session)) -> Device:
    auth = request.headers.get("Authorization", "")
    if not auth.startswith("Bearer "):
        raise HTTPException(401, "missing bearer token")
    token = auth.removeprefix("Bearer ").strip()
    device = db.query(Device).filter(Device.token == token).first()
    if device is None:
        raise HTTPException(401, "invalid token")
    return device
