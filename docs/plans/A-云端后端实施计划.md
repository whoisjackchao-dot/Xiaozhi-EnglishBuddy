# 计划 A：云端后端（口袋外教 MVP）Implementation Plan


**Goal:** 构建口袋外教 MVP 云端后端：设备网关、内容下发、语音评测编排、学情/错词本/周报四个 FastAPI 服务。

**Architecture:** 单体 FastAPI 应用按模块分包（routers/models/services 分层），SQLAlchemy 2.0 + PostgreSQL（测试用 SQLite），厂商语音 API 通过适配器接口隔离（MVP 用 FakeVendor 实现可替换）。REST 契约是本计划最重要的交付物，固件（计划 B）与小程序（计划 C）均依赖它。

**Tech Stack:** Python 3.11+ / FastAPI / SQLAlchemy 2.0 / Pydantic v2 / pytest

**Spec:** `docs/specs/P001-MVP-顶层设计.md`（§2.2 云端后端、§3 数据流、§4 错误处理）

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

## Global Constraints

- 所有业务接口前缀 `/api/v1`
- 设备接口鉴权：`Authorization: Bearer <device_token>`（token 为 `secrets.token_urlsafe(32)`，激活时生成）
- 学情事件以 `event_uuid` 幂等去重
- 评测返回统一结构 `{"score": float, "stars": int}`，stars = score>=90?3 : score>=70?2 : score>=50?1 : 0
- 评测 API 超时/失败不得抛 500：统一降级返回 `{"score": -1, "stars": 0, "degraded": true}`
- 厂商适配器接口：`VendorEvaluator.evaluate(audio: bytes, word: str) -> dict`（返回 `{"score": float}`）
- 测试命令统一 `cd backend && python -m pytest tests/ -v`；每任务结束必须 commit

---

### Task 1: 项目脚手架与健康检查

**Files:**
- Create: `backend/pyproject.toml`、`backend/app/__init__.py`、`backend/app/main.py`、`backend/app/config.py`、`backend/app/db.py`、`backend/tests/__init__.py`、`backend/tests/conftest.py`、`backend/tests/test_health.py`

**Interfaces:**
- Produces: `app.main.app`（FastAPI 实例，后续 router 挂载于此）；`app.db.get_session`；`app.config.settings`（含 `database_url`、`bind_code`、`vendor_timeout_s`）

- [ ] **Step 1: 创建 pyproject.toml**

```toml
[project]
name = "pocket-tutor-backend"
version = "0.1.0"
requires-python = ">=3.11"
dependencies = [
    "fastapi>=0.110",
    "uvicorn[standard]>=0.29",
    "sqlalchemy>=2.0",
    "pydantic-settings>=2.2",
    "python-multipart>=0.0.9",
    "httpx>=0.27",
]

[project.optional-dependencies]
dev = ["pytest>=8.0"]

[tool.pytest.ini_options]
testpaths = ["tests"]
```

- [ ] **Step 2: 写配置与 DB 模块**

`backend/app/config.py`:

```python
from pydantic_settings import BaseSettings

class Settings(BaseSettings):
    database_url: str = "sqlite:///./pocket.db"
    bind_code: str = "PEP2026"
    vendor_timeout_s: float = 5.0

settings = Settings()
```

`backend/app/db.py`:

```python
from sqlalchemy import create_engine
from sqlalchemy.orm import sessionmaker, DeclarativeBase
from app.config import settings

engine = create_engine(
    settings.database_url,
    connect_args={"check_same_thread": False} if settings.database_url.startswith("sqlite") else {},
)
SessionLocal = sessionmaker(bind=engine, autoflush=False)

class Base(DeclarativeBase):
    pass

def get_session():
    db = SessionLocal()
    try:
        yield db
    finally:
        db.close()
```

- [ ] **Step 3: 写 conftest 与失败的健康检查测试**

`backend/tests/conftest.py`（模块级共享 engine，`client` 与 `session` fixture 共用）：

```python
import pytest
from fastapi.testclient import TestClient
from sqlalchemy import create_engine
from sqlalchemy.orm import sessionmaker
from app.db import Base, get_session
from app.main import app

_engine = create_engine("sqlite:///:memory:", connect_args={"check_same_thread": False})
_TestSession = sessionmaker(bind=_engine)

@pytest.fixture()
def client():
    Base.metadata.create_all(_engine)
    def override():
        s = _TestSession()
        try:
            yield s
        finally:
            s.close()
    app.dependency_overrides[get_session] = override
    yield TestClient(app)
    app.dependency_overrides.clear()

@pytest.fixture()
def session(client):
    s = _TestSession()
    try:
        yield s
    finally:
        s.close()
```

`backend/tests/test_health.py`:

```python
def test_health(client):
    resp = client.get("/api/v1/health")
    assert resp.status_code == 200
    assert resp.json() == {"status": "ok"}
```

- [ ] **Step 4: 运行确认失败**

Run: `cd backend && python -m pytest tests/test_health.py -v`
Expected: FAIL（`app.main` 不存在）

- [ ] **Step 5: 实现 main.py 并创建空包文件**

`backend/app/main.py`:

```python
from fastapi import FastAPI

app = FastAPI(title="pocket-tutor-backend")

@app.get("/api/v1/health")
def health():
    return {"status": "ok"}
```

创建空文件：`backend/app/__init__.py`、`backend/tests/__init__.py`。

- [ ] **Step 6: 运行确认通过**

Run: `cd backend && python -m pytest tests/test_health.py -v`
Expected: 1 passed

- [ ] **Step 7: Commit**

```bash
git add backend && git commit -m "feat(backend): scaffold FastAPI app with health check"
```

---

### Task 2: 数据模型（Device / ContentPackage / LearningEvent / WrongWordEntry）

**Files:**
- Create: `backend/app/models.py`
- Test: `backend/tests/test_models.py`

**Interfaces:**
- Consumes: `app.db.Base`（Task 1）
- Produces: SQLAlchemy 模型
  - `Device(id, serial unique, token unique, bound_parent_id nullable, activated_at)`
  - `ContentPackage(id, name unique, version int, sha256 str(64), payload JSON)`，payload 形如 `{"grade": 3, "unit": 1, "words": [{"word", "phonetic", "meaning", "example"}]}`
  - `LearningEvent(id, event_uuid unique, device_id FK, word, score float, stars int, created_at)`
  - `WrongWordEntry(id, device_id FK, word, wrong_count int, streak int)`，`(device_id, word)` 唯一

- [ ] **Step 1: 写失败测试**

`backend/tests/test_models.py`:

```python
import pytest
from sqlalchemy.exc import IntegrityError
from app.models import Device, LearningEvent, WrongWordEntry

def test_device_unique_serial(session):
    session.add(Device(serial="SN001", token="tok1"))
    session.commit()
    session.add(Device(serial="SN001", token="tok2"))
    with pytest.raises(IntegrityError):
        session.commit()
    session.rollback()

def test_learning_event_uuid_dedup(session):
    d = Device(serial="SN010", token="tok10")
    session.add(d); session.commit()
    session.add(LearningEvent(event_uuid="u1", device_id=d.id, word="apple", score=88.0, stars=2))
    session.commit()
    session.add(LearningEvent(event_uuid="u1", device_id=d.id, word="apple", score=88.0, stars=2))
    with pytest.raises(IntegrityError):
        session.commit()
    session.rollback()

def test_wrong_word_unique_per_device_word(session):
    d = Device(serial="SN011", token="tok11")
    session.add(d); session.commit()
    session.add(WrongWordEntry(device_id=d.id, word="apple", wrong_count=1, streak=0))
    session.commit()
    session.add(WrongWordEntry(device_id=d.id, word="apple", wrong_count=1, streak=0))
    with pytest.raises(IntegrityError):
        session.commit()
    session.rollback()
```

- [ ] **Step 2: 运行确认失败**

Run: `cd backend && python -m pytest tests/test_models.py -v`
Expected: FAIL（`app.models` 不存在）

- [ ] **Step 3: 实现模型**

`backend/app/models.py`:

```python
from datetime import datetime, timezone
from sqlalchemy import String, Float, Integer, ForeignKey, DateTime, UniqueConstraint, JSON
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
    id: Mapped[int] = mapped_column(primary_key=True)
    event_uuid: Mapped[str] = mapped_column(String(64), unique=True)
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
```

- [ ] **Step 4: 运行确认通过**

Run: `cd backend && python -m pytest tests/ -v`
Expected: 全部 passed

- [ ] **Step 5: Commit**

```bash
git add backend && git commit -m "feat(backend): add core data models"
```

---

### Task 3: 设备网关——激活、token 鉴权、OTA 检查

**Files:**
- Create: `backend/app/routers/__init__.py`、`backend/app/routers/devices.py`、`backend/app/deps.py`
- Modify: `backend/app/main.py`（挂载 router）
- Test: `backend/tests/test_devices.py`

**Interfaces:**
- Consumes: `models.Device`、`db.get_session`
- Produces:
  - `POST /api/v1/devices/activate` body `{"serial": str, "bind_code": str}` → `200 {"device_token": str}`；同 serial 重复激活返回既有 token；bind_code 错误返回 403（MVP 阶段 bind_code 来自 `settings.bind_code`）
  - `GET /api/v1/ota/check?fw_ver=1.0.0`（Bearer 鉴权）→ `{"latest": "1.0.0", "url": null}`（MVP 无 OTA 包时 url 为 null）
  - `app.deps.current_device(request, db) -> Device`（FastAPI 依赖：无/错 Bearer 返回 401）

- [ ] **Step 1: 写失败测试**

`backend/tests/test_devices.py`:

```python
def _activate(client, serial="SN100"):
    return client.post("/api/v1/devices/activate",
                       json={"serial": serial, "bind_code": "PEP2026"})

def test_activate_returns_token(client):
    resp = _activate(client)
    assert resp.status_code == 200
    assert len(resp.json()["device_token"]) >= 32

def test_activate_repeats_same_token(client):
    t1 = _activate(client).json()["device_token"]
    t2 = _activate(client).json()["device_token"]
    assert t1 == t2

def test_activate_wrong_bind_code(client):
    resp = client.post("/api/v1/devices/activate",
                       json={"serial": "SN100", "bind_code": "WRONG"})
    assert resp.status_code == 403

def test_current_device_auth(client):
    token = _activate(client).json()["device_token"]
    ok = client.get("/api/v1/ota/check?fw_ver=1.0.0",
                    headers={"Authorization": f"Bearer {token}"})
    assert ok.status_code == 200 and ok.json()["url"] is None
    bad = client.get("/api/v1/ota/check?fw_ver=1.0.0",
                     headers={"Authorization": "Bearer nope"})
    assert bad.status_code == 401
```

- [ ] **Step 2: 运行确认失败**

Run: `cd backend && python -m pytest tests/test_devices.py -v`
Expected: FAIL（404，路由不存在）

- [ ] **Step 3: 实现**

`backend/app/deps.py`:

```python
from fastapi import HTTPException, Request
from sqlalchemy.orm import Session
from app.db import get_session
from app.models import Device

def current_device(request: Request, db: Session) -> Device:
    auth = request.headers.get("Authorization", "")
    if not auth.startswith("Bearer "):
        raise HTTPException(401, "missing bearer token")
    token = auth.removeprefix("Bearer ").strip()
    device = db.query(Device).filter(Device.token == token).first()
    if device is None:
        raise HTTPException(401, "invalid token")
    return device
```

注意：作为 FastAPI 依赖使用时签名写成 `def current_device(request: Request, db: Session = Depends(get_session))`，供其他模块 `Depends(current_device)` 引用。

`backend/app/routers/devices.py`:

```python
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

@router.post("/activate")
def activate(body: ActivateBody, db: Session = Depends(get_session)):
    if body.bind_code != settings.bind_code:
        raise HTTPException(403, "invalid bind code")
    device = db.query(Device).filter(Device.serial == body.serial).first()
    if device is None:
        device = Device(serial=body.serial, token=secrets.token_urlsafe(32))
        db.add(device)
        db.commit()
    return {"device_token": device.token}

@router.get("/ota/check")
def ota_check(fw_ver: str, device: Device = Depends(current_device)):
    return {"latest": fw_ver, "url": None}
```

`backend/app/main.py` 追加：

```python
from app.routers.devices import router as devices_router
app.include_router(devices_router)
```

创建空文件 `backend/app/routers/__init__.py`。

- [ ] **Step 4: 运行确认通过**

Run: `cd backend && python -m pytest tests/ -v`
Expected: 全部 passed

- [ ] **Step 5: Commit**

```bash
git add backend && git commit -m "feat(backend): device activation, auth dependency, ota check"
```

---

### Task 4: 内容服务——manifest 增量与课程包下发

**Files:**
- Create: `backend/app/routers/content.py`
- Test: `backend/tests/test_content.py`

**Interfaces:**
- Consumes: `models.ContentPackage`、`deps.current_device`
- Produces:
  - `GET /api/v1/content/manifest?since_ver=0`（Bearer 鉴权）→ `{"latest_version": int, "packages": [{"name", "version", "sha256"}]}`，仅返回 `version > since_ver` 的包
  - `GET /api/v1/content/packages/{name}`（Bearer 鉴权）→ `{"name", "version", "sha256", "grade", "unit", "words": [...]}`；不存在 404

- [ ] **Step 1: 写失败测试**

`backend/tests/test_content.py`:

```python
from app.models import ContentPackage

def _seed(session):
    session.add(ContentPackage(
        name="pep-grade3-unit1", version=2, sha256="a" * 64,
        payload={"grade": 3, "unit": 1, "words": [
            {"word": "apple", "phonetic": "/ˈæpl/", "meaning": "苹果", "example": "I like apples."}
        ]}))
    session.add(ContentPackage(name="pep-grade3-unit2", version=1, sha256="b" * 64,
                               payload={"grade": 3, "unit": 2, "words": []}))
    session.commit()

def _auth(client, serial="SN200"):
    token = client.post("/api/v1/devices/activate",
                        json={"serial": serial, "bind_code": "PEP2026"}).json()["device_token"]
    return {"Authorization": f"Bearer {token}"}

def test_manifest_filters_by_version(client, session):
    _seed(session)
    h = _auth(client)
    resp = client.get("/api/v1/content/manifest?since_ver=1", headers=h)
    assert resp.status_code == 200
    body = resp.json()
    assert [p["name"] for p in body["packages"]] == ["pep-grade3-unit1"]  # version=1 的包不大于 since_ver=1
    assert body["latest_version"] == 2

def test_package_payload(client, session):
    _seed(session)
    h = _auth(client)
    resp = client.get("/api/v1/content/packages/pep-grade3-unit1", headers=h)
    assert resp.json()["words"][0]["word"] == "apple"
    assert client.get("/api/v1/content/packages/nope", headers=h).status_code == 404
```

- [ ] **Step 2: 运行确认失败**

Run: `cd backend && python -m pytest tests/test_content.py -v`
Expected: FAIL（路由不存在）

- [ ] **Step 3: 实现**

`backend/app/routers/content.py`:

```python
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
    q = db.query(ContentPackage).filter(ContentPackage.version > since_ver)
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
```

`backend/app/main.py` 挂载：

```python
from app.routers.content import router as content_router
app.include_router(content_router)
```

- [ ] **Step 4: 运行确认通过**

Run: `cd backend && python -m pytest tests/ -v`
Expected: 全部 passed

- [ ] **Step 5: Commit**

```bash
git add backend && git commit -m "feat(backend): content manifest and package download"
```

---

### Task 5: 语音编排——评测接口与厂商适配器

**Files:**
- Create: `backend/app/vendors/__init__.py`、`backend/app/vendors/base.py`、`backend/app/vendors/fake.py`、`backend/app/routers/speech.py`
- Test: `backend/tests/test_speech.py`

**Interfaces:**
- Produces:
  - `vendors.base.VendorEvaluator.evaluate(self, audio: bytes, word: str) -> dict`（抽象方法，返回 `{"score": float}`）
  - `vendors.fake.FakeVendorEvaluator`（空音频 0 分，否则 85.0）
  - `POST /api/v1/speech/evaluate`（multipart：`audio` 文件 + `word` 表单字段，Bearer 鉴权）→ `{"score": float, "stars": int}`；vendor 异常/超时 → `{"score": -1, "stars": 0, "degraded": true}`
  - `app.routers.speech.stars_for(score: float) -> int`（Global Constraints 星级规则）

- [ ] **Step 1: 写失败测试**

`backend/tests/test_speech.py`:

```python
from app.routers.speech import stars_for
from app.vendors.fake import FakeVendorEvaluator

def test_stars_mapping():
    assert stars_for(95) == 3
    assert stars_for(90) == 3
    assert stars_for(70) == 2
    assert stars_for(50) == 1
    assert stars_for(49) == 0

def test_fake_vendor():
    assert FakeVendorEvaluator().evaluate(b"x" * 100, "apple")["score"] == 85.0
    assert FakeVendorEvaluator().evaluate(b"", "apple")["score"] == 0.0

def test_evaluate_endpoint(client):
    token = client.post("/api/v1/devices/activate",
                        json={"serial": "SN300", "bind_code": "PEP2026"}).json()["device_token"]
    resp = client.post("/api/v1/speech/evaluate",
                       files={"audio": ("a.wav", b"RIFF-fake-audio", "audio/wav")},
                       data={"word": "apple"},
                       headers={"Authorization": f"Bearer {token}"})
    assert resp.status_code == 200
    assert resp.json() == {"score": 85.0, "stars": 2}

def test_evaluate_degraded_on_vendor_error(client, monkeypatch):
    def boom(self, audio, word):
        raise TimeoutError("vendor down")
    monkeypatch.setattr(FakeVendorEvaluator, "evaluate", boom)
    token = client.post("/api/v1/devices/activate",
                        json={"serial": "SN301", "bind_code": "PEP2026"}).json()["device_token"]
    resp = client.post("/api/v1/speech/evaluate",
                       files={"audio": ("a.wav", b"data", "audio/wav")},
                       data={"word": "apple"},
                       headers={"Authorization": f"Bearer {token}"})
    assert resp.json() == {"score": -1, "stars": 0, "degraded": True}
```

- [ ] **Step 2: 运行确认失败**

Run: `cd backend && python -m pytest tests/test_speech.py -v`
Expected: FAIL（模块不存在）

- [ ] **Step 3: 实现**

`backend/app/vendors/base.py`:

```python
from abc import ABC, abstractmethod

class VendorEvaluator(ABC):
    @abstractmethod
    def evaluate(self, audio: bytes, word: str) -> dict:
        """返回 {"score": float, ...厂商附加字段}"""
```

`backend/app/vendors/fake.py`:

```python
from app.vendors.base import VendorEvaluator

class FakeVendorEvaluator(VendorEvaluator):
    def evaluate(self, audio: bytes, word: str) -> dict:
        return {"score": 0.0 if not audio else 85.0}
```

`backend/app/routers/speech.py`:

```python
from fastapi import APIRouter, Depends, UploadFile, File, Form
from app.deps import current_device
from app.models import Device
from app.vendors.fake import FakeVendorEvaluator

router = APIRouter(prefix="/api/v1/speech", tags=["speech"])

def stars_for(score: float) -> int:
    if score >= 90: return 3
    if score >= 70: return 2
    if score >= 50: return 1
    return 0

@router.post("/evaluate")
async def evaluate(audio: UploadFile = File(...), word: str = Form(...),
                   device: Device = Depends(current_device)):
    data = await audio.read()
    try:
        result = FakeVendorEvaluator().evaluate(data, word)
        return {"score": result["score"], "stars": stars_for(result["score"])}
    except Exception:
        return {"score": -1, "stars": 0, "degraded": True}
```

（P1 接入真实厂商：新增 `vendors/<vendor>.py`，在 router 按 `settings` 选择 vendor 实例，接口不变。）

`backend/app/main.py` 挂载：

```python
from app.routers.speech import router as speech_router
app.include_router(speech_router)
```

- [ ] **Step 4: 运行确认通过**

Run: `cd backend && python -m pytest tests/ -v`
Expected: 全部 passed

- [ ] **Step 5: Commit**

```bash
git add backend && git commit -m "feat(backend): speech evaluate endpoint with vendor adapter"
```

---

### Task 6: 学情服务——事件上报（幂等）、错词本、学习概要

**Files:**
- Create: `backend/app/routers/learning.py`、`backend/app/services/__init__.py`、`backend/app/services/learning.py`
- Test: `backend/tests/test_learning.py`

**Interfaces:**
- Consumes: `models.LearningEvent`、`models.WrongWordEntry`、`deps.current_device`
- Produces:
  - `services.learning.apply_event(db: Session, device: Device, ev: dict) -> bool`（False=重复事件；规则：score<50 → wrong_count+1、streak=0；score>=70 且已有错词条目 → streak+1，streak>=3 删除条目；返回 True 后由调用方 commit）
  - `POST /api/v1/learning/events` body `{"events": [{"event_uuid", "word", "score", "stars"}]}` → `{"accepted": int, "duplicates": int}`
  - `GET /api/v1/learning/wrong-words` → `{"words": [{"word", "wrong_count"}]}`（当前设备）
  - `GET /api/v1/learning/summary?days=7` → `{"total": int, "avg_score": float, "practiced_words": int}`

- [ ] **Step 1: 写失败测试**

`backend/tests/test_learning.py`:

```python
import uuid

def _auth(client, serial="SN400"):
    token = client.post("/api/v1/devices/activate",
                        json={"serial": serial, "bind_code": "PEP2026"}).json()["device_token"]
    return {"Authorization": f"Bearer {token}"}

def _ev(word="apple", score=40.0):
    return {"event_uuid": str(uuid.uuid4()), "word": word, "score": score, "stars": 0}

def test_events_idempotent(client):
    h = _auth(client)
    body = {"events": [_ev()]}
    r1 = client.post("/api/v1/learning/events", json=body, headers=h).json()
    r2 = client.post("/api/v1/learning/events", json=body, headers=h).json()
    assert r1 == {"accepted": 1, "duplicates": 0}
    assert r2 == {"accepted": 0, "duplicates": 1}

def test_wrong_word_added_and_removed(client):
    h = _auth(client)
    for _ in range(3):  # 3 次低分 → 入错词本 wrong_count=3
        client.post("/api/v1/learning/events", json={"events": [_ev(score=30.0)]}, headers=h)
    ww = client.get("/api/v1/learning/wrong-words", headers=h).json()["words"]
    assert ww == [{"word": "apple", "wrong_count": 3}]
    for _ in range(3):  # 3 次高分 streak=3 → 出错词本
        client.post("/api/v1/learning/events", json={"events": [_ev(score=90.0)]}, headers=h)
    ww = client.get("/api/v1/learning/wrong-words", headers=h).json()["words"]
    assert ww == []

def test_summary(client):
    h = _auth(client)
    client.post("/api/v1/learning/events",
                json={"events": [_ev(score=80.0), _ev(word="dog", score=60.0)]}, headers=h)
    s = client.get("/api/v1/learning/summary?days=7", headers=h).json()
    assert s["total"] == 2
    assert s["avg_score"] == 70.0
    assert s["practiced_words"] == 2
```

- [ ] **Step 2: 运行确认失败**

Run: `cd backend && python -m pytest tests/test_learning.py -v`
Expected: FAIL（路由不存在）

- [ ] **Step 3: 实现服务层与路由**

`backend/app/services/learning.py`:

```python
from sqlalchemy.orm import Session
from app.models import Device, LearningEvent, WrongWordEntry

def apply_event(db: Session, device: Device, ev: dict) -> bool:
    """返回 False 表示重复事件（幂等去重）。调用方负责 commit。"""
    exists = db.query(LearningEvent).filter(LearningEvent.event_uuid == ev["event_uuid"]).first()
    if exists:
        return False
    db.add(LearningEvent(event_uuid=ev["event_uuid"], device_id=device.id,
                         word=ev["word"], score=ev["score"], stars=ev.get("stars", 0)))
    entry = db.query(WrongWordEntry).filter_by(device_id=device.id, word=ev["word"]).first()
    if ev["score"] < 50:
        if entry is None:
            entry = WrongWordEntry(device_id=device.id, word=ev["word"])
            db.add(entry)
        entry.wrong_count += 1
        entry.streak = 0
    elif ev["score"] >= 70 and entry is not None:
        entry.streak += 1
        if entry.streak >= 3:
            db.delete(entry)
    return True
```

`backend/app/routers/learning.py`:

```python
from datetime import datetime, timedelta, timezone
from fastapi import APIRouter, Depends
from pydantic import BaseModel
from sqlalchemy import func
from sqlalchemy.orm import Session
from app.db import get_session
from app.deps import current_device
from app.models import Device, LearningEvent, WrongWordEntry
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
```

`backend/app/main.py` 挂载：

```python
from app.routers.learning import router as learning_router
app.include_router(learning_router)
```

- [ ] **Step 4: 运行确认通过**

Run: `cd backend && python -m pytest tests/ -v`
Expected: 全部 passed

- [ ] **Step 5: Commit**

```bash
git add backend && git commit -m "feat(backend): learning events, wrong-word book, summary"
```

---

### Task 7: 端到端集成测试与 REST 契约文档

**Files:**
- Create: `backend/tests/test_e2e_contract.py`、`backend/CONTRACT.md`

**Interfaces:**
- Consumes: Task 3–6 的全部端点
- Produces: `backend/CONTRACT.md`——计划 B（固件）与计划 C（小程序）的唯一对接依据

- [ ] **Step 1: 写端到端测试（激活→拉课程→评测→上报→查错词本→查概要）**

`backend/tests/test_e2e_contract.py`:

```python
import uuid

def test_full_device_journey(client, session):
    from app.models import ContentPackage
    session.add(ContentPackage(
        name="pep-grade3-unit1", version=1, sha256="c" * 64,
        payload={"grade": 3, "unit": 1, "words": [
            {"word": "apple", "phonetic": "", "meaning": "苹果", "example": ""}]}))
    session.commit()

    token = client.post("/api/v1/devices/activate",
                        json={"serial": "SNE2E", "bind_code": "PEP2026"}).json()["device_token"]
    h = {"Authorization": f"Bearer {token}"}

    manifest = client.get("/api/v1/content/manifest?since_ver=0", headers=h).json()
    pkg = client.get(f"/api/v1/content/packages/{manifest['packages'][0]['name']}", headers=h).json()
    word = pkg["words"][0]["word"]

    score = client.post("/api/v1/speech/evaluate",
                        files={"audio": ("a.wav", b"data", "audio/wav")},
                        data={"word": word}, headers=h).json()["score"]

    ev = {"event_uuid": str(uuid.uuid4()), "word": word, "score": score, "stars": 2}
    r = client.post("/api/v1/learning/events", json={"events": [ev]}, headers=h).json()
    assert r == {"accepted": 1, "duplicates": 0}

    # score=85 不触发错词本写入
    ww = client.get("/api/v1/learning/wrong-words", headers=h).json()["words"]
    assert ww == []

    s = client.get("/api/v1/learning/summary?days=7", headers=h).json()
    assert s["total"] == 1 and s["avg_score"] == 85.0
```

- [ ] **Step 2: 运行确认通过**

Run: `cd backend && python -m pytest tests/test_e2e_contract.py -v`
Expected: 1 passed

- [ ] **Step 3: 写契约文档 `backend/CONTRACT.md`**

内容为逐端点表格（method / path / 鉴权 / 请求示例 / 响应示例），示例值直接摘自 Task 3–7 的测试用例；文件头注明："本文件是计划 B（固件）与计划 C（小程序）的唯一对接依据，任何改动需同步评审三份计划。"

- [ ] **Step 4: 全量回归**

Run: `cd backend && python -m pytest tests/ -v`
Expected: 全部 passed

- [ ] **Step 5: Commit**

```bash
git add backend && git commit -m "test(backend): end-to-end REST contract test and CONTRACT.md"
```

## 自评记录（Self-Review）

1. **Spec 覆盖**：§2.2 的 device-gateway（Task 3）、content-service（Task 4）、speech-orchestrator（Task 5）、learning-service（Task 6）均有任务；dialog-orchestrator 为 P1 预留，不实现（§7 YAGNI）。两处有意简化已记录：① 开发/测试用 SQLite，生产经 `DATABASE_URL` 切 PostgreSQL；② MVP 音频经 multipart 直传评测接口，不引入 OSS 依赖。
2. **占位符扫描**：无 TBD/TODO；所有代码步骤均含完整代码。
3. **类型一致性**：`current_device`（Task 3 定义，Task 4/5/6 消费）、`stars_for`（Task 5）、`apply_event(db, device, ev) -> bool`（Task 6）签名一致；错词本规则（score<50 入本、streak>=3 出本）在 Task 2 模型注释、Task 6 接口说明与实现三处一致。
