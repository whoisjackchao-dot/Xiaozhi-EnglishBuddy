from fastapi import APIRouter, Depends, HTTPException
from sqlalchemy.orm import Session
from app.db import get_session
from app.deps import current_device
from app.models import ContentPackage, Device

router = APIRouter(prefix="/api/v1/content", tags=["content"])


@router.get("/manifest")
def manifest(since_ver: int = 0,
             device: Device = Depends(current_device),
             db: Session = Depends(get_session)):
    q = db.query(ContentPackage).filter(ContentPackage.version > since_ver).order_by(ContentPackage.version)
    packages = [{"name": p.name, "version": p.version, "sha256": p.sha256} for p in q.all()]
    latest = db.query(ContentPackage).order_by(ContentPackage.version.desc()).first()
    return {"latest_version": latest.version if latest else 0, "packages": packages}


@router.get("/packages/{name}")
def get_package(name: str,
                device: Device = Depends(current_device),
                db: Session = Depends(get_session)):
    p = db.query(ContentPackage).filter(ContentPackage.name == name).first()
    if p is None:
        raise HTTPException(404, "package not found")
    return {"name": p.name, "version": p.version, "sha256": p.sha256, **p.payload}
