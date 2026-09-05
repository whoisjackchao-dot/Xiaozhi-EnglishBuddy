import secrets

from fastapi import APIRouter, Depends, HTTPException
from pydantic import BaseModel
from sqlalchemy.orm import Session

from app.config import settings
from app.db import get_session
from app.deps import current_device
from app.models import Device

router = APIRouter(prefix="/api/v1/devices", tags=["devices"])


class ActivateBody(BaseModel):
    serial: str
    bind_code: str
    mac: str | None = None


@router.post("/activate")
def activate(body: ActivateBody, db: Session = Depends(get_session)):
    if body.bind_code != settings.bind_code:
        raise HTTPException(403, "invalid bind code")
    device = db.query(Device).filter(Device.serial == body.serial).first()
    if device is None:
        device = Device(serial=body.serial, token=secrets.token_urlsafe(32), mac=body.mac)
        db.add(device)
        db.commit()
    elif body.mac:
        device.mac = body.mac
        db.commit()
    return {"device_token": device.token}


ota_router = APIRouter(prefix="/api/v1/ota", tags=["ota"])


@ota_router.get("/check")
def ota_check(fw_ver: str, device: Device = Depends(current_device)):
    return {"latest": fw_ver, "url": None}
