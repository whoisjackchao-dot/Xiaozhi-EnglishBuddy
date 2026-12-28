from datetime import date as date_cls, datetime, timezone
from sqlalchemy import String, Float, Integer, ForeignKey, DateTime, Date, UniqueConstraint, JSON
from sqlalchemy.orm import Mapped, mapped_column
from app.db import Base

def _now():
    return datetime.now(timezone.utc)

class Device(Base):
    __tablename__ = "devices"
    id: Mapped[int] = mapped_column(primary_key=True)
    serial: Mapped[str] = mapped_column(String(64), unique=True)
    token: Mapped[str] = mapped_column(String(64), unique=True)
    bound_parent_id: Mapped[int | None] = mapped_column(nullable=True)
    mac: Mapped[str | None] = mapped_column(String(32), unique=True, nullable=True)
    activated_at: Mapped[datetime] = mapped_column(DateTime(timezone=True), default=_now)

class ContentPackage(Base):
    __tablename__ = "content_packages"
    id: Mapped[int] = mapped_column(primary_key=True)
    name: Mapped[str] = mapped_column(String(128), unique=True)  # 如 "pep-grade3-unit1"
    version: Mapped[int] = mapped_column(Integer, default=1)
    sha256: Mapped[str] = mapped_column(String(64))
    payload: Mapped[dict] = mapped_column(JSON)

class LearningEvent(Base):
    __tablename__ = "learning_events"
    __table_args__ = (UniqueConstraint("device_id", "event_uuid"),)
    id: Mapped[int] = mapped_column(primary_key=True)
    event_uuid: Mapped[str] = mapped_column(String(64))
    device_id: Mapped[int] = mapped_column(ForeignKey("devices.id"))
    word: Mapped[str] = mapped_column(String(128))
    score: Mapped[float] = mapped_column(Float)
    stars: Mapped[int] = mapped_column(Integer)
    created_at: Mapped[datetime] = mapped_column(DateTime(timezone=True), default=_now)

class WrongWordEntry(Base):
    __tablename__ = "wrong_words"
    __table_args__ = (UniqueConstraint("device_id", "word"),)
    id: Mapped[int] = mapped_column(primary_key=True)
    device_id: Mapped[int] = mapped_column(ForeignKey("devices.id"))
    word: Mapped[str] = mapped_column(String(128))
    wrong_count: Mapped[int] = mapped_column(Integer, default=0)
    streak: Mapped[int] = mapped_column(Integer, default=0)  # 连续答对次数，>=3 出错词本

class Checkin(Base):
    __tablename__ = "checkins"
    __table_args__ = (UniqueConstraint("device_id", "date"),)
    id: Mapped[int] = mapped_column(primary_key=True)
    device_id: Mapped[int] = mapped_column(ForeignKey("devices.id"))
    date: Mapped[date_cls] = mapped_column(Date)
    created_at: Mapped[datetime] = mapped_column(DateTime(timezone=True), default=_now)
