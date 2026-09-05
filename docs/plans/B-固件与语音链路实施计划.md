# 计划 B：设备固件与语音链路（口袋外教 × 小智AI）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 基于 xiaozhi-esp32 定制板级固件 + 本地 Docker 部署小智服务端 + 打卡 MCP 工具链，打通"语音唤醒→对话→打卡"与"跟读→自动打卡"全链路。

**Architecture:** 固件以 xiaozhi-esp32 为主干，新增自定义板级（ESP32-S3-WROOM-1-N16R8 + ES7210 AEC 麦克风阵列 + ES8311 codec + ST7305 RLCD 屏）；服务端用 xinnan-tech/xiaozhi-esp32-server（本地 Docker）；打卡通过服务端 MCP 工具回调计划 A 后端新端点实现；设备 UI 按已冻结的《P001-设备端UI设计.md》实现 8 屏状态机。

**Tech Stack:** ESP-IDF v6.0.2 / C++ (xiaozhi 主干) / Docker Compose / Python FastAPI（后端增量）

**Spec:** `docs/specs/P001-小智AI语音打卡设计方案.md`（架构与打卡规则）、`docs/specs/P001-设备端UI设计.md`（UI 冻结稿）、`backend/CONTRACT.md`（既有 REST 契约）

## Global Constraints

- 固件构建环境：本机 Windows + ESP-IDF v6.0.2（Export 脚本路径以下称 IDF_PATH）
- xiaozhi 主干仓库固定 clone 到 `D:\DSH\ESP-studyBuddy\firmware\xiaozhi-esp32`，自定义板级目录名 `pocket-tutor-rlcd`
- 唤醒词使用小智默认"你好小智"，不自定义
- 后端增量沿用计划 A 约束：接口前缀 `/api/v1`、Bearer 鉴权、pytest TDD、`cd backend && .venv\Scripts\python.exe -m pytest tests/ -v`
- 打卡幂等：同设备同自然日仅一条 checkin 记录，重复请求返回 `already: true`
- streak 计算：按连续自然日，今天或昨天有打卡则从今天/昨天向回数连续天数
- 服务端 MCP 工具名固定：`learning_checkin`、`checkin_status`
- 每任务结束必须 commit；涉及硬件验证的任务允许以"编译通过 + 静态自查"为最低门槛，真机验证项显式标注 `[真机验证]`

---

### Task 1: 后端打卡模块与 MAC 配对

**Files:**
- Modify: `backend/app/models.py`（Device 加 mac 列；新增 Checkin 模型）
- Create: `backend/app/services/checkin.py`
- Modify: `backend/app/routers/devices.py`、`backend/app/routers/learning.py`
- Test: `backend/tests/test_checkin.py`

**Interfaces:**
- Produces:
  - `Device.mac`（String(32) unique nullable）
  - `Checkin(id, device_id FK, date Date, created_at)`，`(device_id, date)` 唯一
  - `POST /api/v1/devices/activate` body 增加可选 `mac` 字段，写入设备
  - `POST /api/v1/learning/checkin` body `{"mac": str}`（MCP 工具经 mac 解析设备，不走 Bearer）→ `{"checked": true, "streak": int, "already": bool}`；未知 mac → 404
  - `GET /api/v1/learning/checkin/status?mac=XX` → `{"streak": int, "total": int, "today_checked": bool}`
  - `services.checkin.do_checkin(db, device) -> dict`、`services.checkin.get_status(db, device) -> dict`

- [ ] **Step 1: 写失败测试** `backend/tests/test_checkin.py`：

```python
def _activate(client, serial, mac=None):
    body = {"serial": serial, "bind_code": "PEP2026"}
    if mac: body["mac"] = mac
    return client.post("/api/v1/devices/activate", json=body)

def test_activate_with_mac(client):
    assert _activate(client, "SN500", mac="AA:BB:CC:DD:EE:01").status_code == 200

def test_checkin_idempotent(client, session):
    _activate(client, "SN501", mac="AA:BB:CC:DD:EE:02")
    r1 = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:02"}).json()
    r2 = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:02"}).json()
    assert r1["checked"] is True and r1["already"] is False and r1["streak"] == 1
    assert r2["already"] is True and r2["streak"] == 1

def test_checkin_unknown_mac(client):
    assert client.post("/api/v1/learning/checkin", json={"mac": "00:00:00:00:00:00"}).status_code == 404

def test_checkin_status_and_streak(client, session):
    from datetime import date, timedelta
    from app.models import Device, Checkin
    _activate(client, "SN502", mac="AA:BB:CC:DD:EE:03")
    d = session.query(Device).filter_by(mac="AA:BB:CC:DD:EE:03").one()
    today = date.today()
    session.add(Checkin(device_id=d.id, date=today - timedelta(days=1)))
    session.commit()
    s = client.get("/api/v1/learning/checkin/status", params={"mac": "AA:BB:CC:DD:EE:03"}).json()
    assert s["total"] == 1 and s["today_checked"] is False
    r = client.post("/api/v1/learning/checkin", json={"mac": "AA:BB:CC:DD:EE:03"}).json()
    assert r["streak"] == 2  # 昨天有打卡，今天打卡连续 2 天
```

- [ ] **Step 2: 运行确认失败**：`cd backend && .venv\Scripts\python.exe -m pytest tests/test_checkin.py -v` → FAIL（路由/模型不存在）
- [ ] **Step 3: 实现**

`backend/app/models.py` 追加：

```python
from datetime import date as date_cls
from sqlalchemy import Date

class Device(...):  # 在既有类中追加一列
    mac: Mapped[str | None] = mapped_column(String(32), unique=True, nullable=True)

class Checkin(Base):
    __tablename__ = "checkins"
    __table_args__ = (UniqueConstraint("device_id", "date"),)
    id: Mapped[int] = mapped_column(primary_key=True)
    device_id: Mapped[int] = mapped_column(ForeignKey("devices.id"))
    date: Mapped[date_cls] = mapped_column(Date)
    created_at: Mapped[datetime] = mapped_column(DateTime(timezone=True), default=_now)
```

`backend/app/services/checkin.py`:

```python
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
```

路由：`devices.py` 的 ActivateBody 加 `mac: str | None = None`，activate 时若 mac 非空则写入；`learning.py` 追加：

```python
from fastapi import HTTPException
from app.models import Device as DeviceModel, Checkin as _  # noqa: 仅示意 import 位置
from app.services.checkin import do_checkin, get_status

class MacBody(BaseModel):
    mac: str

def _by_mac(db: Session, mac: str):
    d = db.query(DeviceModel).filter_by(mac=mac).first()
    if d is None:
        raise HTTPException(404, "unknown device mac")
    return d

@router.post("/checkin")
def checkin(body: MacBody, db: Session = Depends(get_session)):
    return do_checkin(db, _by_mac(db, body.mac))

@router.get("/checkin/status")
def checkin_status(mac: str, db: Session = Depends(get_session)):
    return get_status(db, _by_mac(db, mac))
```

（注意：`checkin` 两个端点用 mac 而非 Bearer 鉴权——调用方是小智服务端 MCP 工具，设备身份即 mac；CONTRACT.md 增补说明。）
- [ ] **Step 4: 运行确认通过**：全量 `pytest tests/ -v` → 25 passed
- [ ] **Step 5: CONTRACT.md 增补 checkin 两个端点 + mac 身份说明；Commit** `feat(backend): checkin module and mac pairing`

---

### Task 2: 本地 Docker 部署小智服务端

**Files:**
- Create: `server/docker-compose.yml`、`server/README.md`（部署与配置记录）

**Interfaces:**
- Produces: 本机可用的 xiaozhi-esp32-server（WebSocket 8000 / HTTP 8002 / 管理页 8003，以仓库实际 compose 为准）

- [ ] **Step 1: clone 服务端仓库**到 `D:\DSH\ESP-studyBuddy\server\xiaozhi-esp32-server`（xinnan-tech 版）
- [ ] **Step 2: 编写 `server/docker-compose.yml`**（按该仓库文档的 compose 模板裁剪：main + redis + mysql，端口映射 8000/8002/8003，数据卷持久化）
- [ ] **Step 3: 启动并验证**：`docker compose up -d` 后 (a) 管理页可登录；(b) `Test-NetConnection 127.0.0.1 -Port 8000` → TcpTestSucceeded True
- [ ] **Step 4: 管理页配置**：ASR/TTS/LLM 供应商 key；系统提示词加儿童护栏（"你是小学生英语陪练，只讨论英语学习与打卡，拒绝其他话题"）
- [ ] **Step 5: Commit** `chore(server): local xiaozhi server deployment`

### Task 3: 服务端注册打卡 MCP 工具

**Files:**
- Create: `server/mcp-tools/README.md`

**Interfaces:**
- Produces: 两个云端 MCP 工具（部署在服务端管理页的自定义工具入口）：
  - `learning_checkin`：回调 `POST http://host.docker.internal:8000/api/v1/learning/checkin`，body `{"mac": "{{device_mac}}"}`；播报模板"已打卡，连续 {{streak}} 天"；already=true 时播报"今天已经打过卡啦"
  - `checkin_status`：回调 `GET .../checkin/status?mac={{device_mac}}`；播报 streak/total
- 设备 mac 来源：xiaozhi 协议 WebSocket headers.deviceId 即设备唯一标识，配网配对时写入后端 Device.mac

- [ ] **Step 1: 管理页注册两个工具**（Docker 内回调本机用 `host.docker.internal`）
- [ ] **Step 2: 验证回调链路**：`Invoke-RestMethod -Method Post -Uri http://127.0.0.1:8000/api/v1/learning/checkin -Body '{"mac":"AA:BB:CC:DD:EE:02"}' -ContentType 'application/json'` → 返回 checked/streak
- [ ] **Step 3: Commit** `chore(server): register checkin mcp tools`

### Task 4: 固件构建环境与首次构建

**Files:**
- Create: `firmware/README.md`、`firmware/xiaozhi-esp32/`（clone 主干；主干代码 git-ignore，仅我们的板级目录入库）

- [ ] **Step 1: 安装 ESP-IDF v6.0.2**（Windows Installer 或 VSCode 扩展），IDF_PATH 记录到 README
- [ ] **Step 2: clone 主干**：`git clone https://github.com/78/xiaozhi-esp32 firmware/xiaozhi-esp32`
- [ ] **Step 3: 首次构建验证**（主干自带 S3 板型 esp-box-3）：`idf.py set-target esp32s3 && idf.py build` → 编译通过
- [ ] **Step 4: Commit** `chore(firmware): esp-idf env and upstream baseline`

### Task 5: 自定义板级骨架 pocket-tutor-rlcd

**Files:**
- Create: `firmware/xiaozhi-esp32/main/boards/pocket-tutor-rlcd/`：`config.h`、`CMakeLists.txt`、`Kconfig.projbuild`、`pocket_tutor_board.h`、`pocket_tutor_board.cc`
- 参考: 主干 `main/boards/esp-box-3/` 范式 + 官方 `docs/custom-board.md`

**Interfaces:**
- Produces: `PocketTutorBoard : public WifiBoard`，注册 ES8311(codec/PA=46) + ES7210(双麦+NR/AEC) 音频链路（I2C 13/14；I2S MCLK16/SCLK9/LRCK45/DSDIN8/ASOUT10）、Display 占位（Task 6 替换）、电量 ADC GPIO1

- [ ] **Step 1: 写 config.h 引脚宏**（全部来自《硬件参数文档.md》引脚映射）：

```c
#define AUDIO_I2C_GPIO_SDA  GPIO_NUM_13
#define AUDIO_I2C_GPIO_SCL  GPIO_NUM_14
#define AUDIO_I2S_GPIO_MCLK GPIO_NUM_16
#define AUDIO_I2S_GPIO_SCLK GPIO_NUM_9
#define AUDIO_I2S_GPIO_LRCK GPIO_NUM_45
#define AUDIO_I2S_GPIO_DSDIN GPIO_NUM_8
#define AUDIO_I2S_GPIO_ASOUT GPIO_NUM_10
#define AUDIO_PA_CONTROL_GPIO GPIO_NUM_46
#define AUDIO_ES7210_INPUT  DUAL_MIC_NR   // 双麦阵列 + AEC
#define DISPLAY_ST7305_CS   GPIO_NUM_40
#define DISPLAY_ST7305_DC   GPIO_NUM_5    // RLCD_DS
#define DISPLAY_ST7305_RST  GPIO_NUM_41
#define DISPLAY_ST7305_SCK  GPIO_NUM_11
#define DISPLAY_ST7305_MOSI GPIO_NUM_12
#define DISPLAY_TE_GPIO     GPIO_NUM_6
#define BATTERY_ADC_GPIO    GPIO_NUM_1    // ADC1_CH0，分压系数按实机校准
```

- [ ] **Step 2: 写 pocket_tutor_board.cc**：仿 esp-box-3 顺序注册 I2C → codec → Display 占位 → 电池采样；GetAudioCodec 返回 ES8311 播放 + ES7210 双麦采集
- [ ] **Step 3: CMakeLists/Kconfig 注册板型**，选 pocket-tutor-rlcd 后 `idf.py build` → 编译通过
- [ ] **Step 4: [真机验证] 烧录后上线本地小智服务端（WebSocket 日志出现设备上线），唤醒后 TTS 出声**
- [ ] **Step 5: Commit** `feat(firmware): pocket-tutor-rlcd board skeleton`

---

### Task 6: ST7305 显示驱动组件

**Files:**
- Create: `firmware/xiaozhi-esp32/components/esp_lcd__st7305/`：`include/esp_lcd_st7305.h`、`src/esp_lcd_st7305.c`、`CMakeLists.txt`

**Interfaces:**
- Produces: `esp_err_t st7305_panel_create(const st7305_config_t *cfg, esp_lcd_panel_handle_t *out)`，实现 esp_lcd_panel API（init / draw_bitmap 局部矩形 / display_off）；1bpp 单色帧缓冲，横屏 400×300；行地址按门阵 (x/2 对齐) 打包，TE 引脚同步

- [ ] **Step 1: 实现 SPI panel io + 初始化序列**（0x01 软复位 → 0x38 高压 → 0xB9 TE 使能 → 0xB1/0xB2/0xB3/0xC7/0xBB/0xD0 面板参数 → 0x11 Sleep Out → 0x29 Display On；参数对照 ST7305 datasheet 与屏厂起手代码，逐条注释寄存器含义）
- [ ] **Step 2: 实现 draw_bitmap 局部刷新**（0x2A/0x2B/0x2C 设地址，2-dot 打包，脏区外不动——RLCD 防残影关键）
- [ ] **Step 3: [真机验证] 白屏→黑屏→棋盘格测试图案：无残影、无错行、TE 同步生效**
- [ ] **Step 4: Commit** `feat(firmware): st7305 display driver component`

### Task 7: UI 状态机模块（按冻结设计）

**Files:**
- Create: `firmware/xiaozhi-esp32/main/boards/pocket-tutor-rlcd/ui/`：`ui_state_machine.h/.cc`、`icons.h`、`fonts.h`
- 依据: `docs/specs/P001-设备端UI设计.md`（冻结稿）

**Interfaces:**
- Consumes: Task 6 的 panel handle
- Produces: `UiStateMachine`：`SetState(S1..S8)`、`Render()`（1bpp 帧缓冲 + 脏区局部刷新）、`OnKey()/OnKeyDouble()/OnPower()`；8 屏按冻结稿（S1 状态栏雷达 wifi 左/日期中/电量%右 + 标语 + 唤醒提示；S8 对话三态 聆听◉/思考…/播放）；字体梯度 64/48/24/18/14px（ASCII + 常用汉字子集，assets 工具打包）

- [ ] **Step 1: 1bpp 帧缓冲与绘制原语**（文本、雷达波纹图标、斜纹进度条、反色块、星级）
- [ ] **Step 2: 状态机与 8 屏渲染；按键事件接入（KEY 单击/连按、PWR 短按）**
- [ ] **Step 3: [真机验证] S1→S6 全流程 + S7 横幅 + S8 三态，对照冻结稿逐屏核对**
- [ ] **Step 4: Commit** `feat(firmware): ui state machine per frozen design`

### Task 8: 跟读自动打卡 + 端到端验收

**Files:**
- Modify: `firmware/.../pocket_tutor_board.cc`（S6 进入时 HTTP POST checkin）、`backend/CONTRACT.md`、`server/mcp-tools/README.md`、`firmware/README.md`

- [ ] **Step 1: S6 事件触发 `POST /api/v1/learning/checkin`（mac 身份，服务地址运行时配置）→ 成功弹 S7"打卡成功 ✓ 连续X天"**
- [ ] **Step 2: [真机验证·端到端清单]（逐项记录 firmware/README.md）**：
  1. 说"你好小智"唤醒 → S8 聆听→思考→TTS 应答
  2. 说"帮我打卡" → TTS"已打卡，连续X天" + S7 横幅
  3. 重复"帮我打卡" → TTS"今天已经打过卡啦"（幂等）
  4. 说"我打卡几天了" → TTS 报 streak/total
  5. 完成 10 词跟读 → 自动打卡 + 横幅 + 后端 checkins 表新增 1 行
  6. 断网跟读 → S7 离线横幅，跟读不计分
- [ ] **Step 3: CONTRACT.md 收口增补 checkin 端点与 mac 身份说明**
- [ ] **Step 4: 全量回归**：`cd backend && .venv\Scripts\python.exe -m pytest tests/ -v` → 全绿
- [ ] **Step 5: Commit** `feat(firmware): auto checkin and end-to-end acceptance`

---

## 自评记录（Self-Review）

1. **Spec 覆盖**：设计方案 §1 架构（Task 2/4/5）、§2.1 三种打卡（Task 1 自动+幂等、Task 3 语音补卡/查询、Task 8 闭环）、§2.2 MCP 工具（Task 3）、§2.3 后端增量（Task 1）、§3 UI 变更（Task 7 + S8/横幅/待机提示）、§4 风险（ST7305 驱动 Task 6、儿童护栏 Task 2 Step 4）均有对应任务。
2. **占位符扫描**：ST7305 初始化序列给出寄存器级要点，详细时序对照 datasheet 属硬件驱动常规做法，非占位；其余任务均有完整代码或可执行步骤与验收判据。
3. **类型一致性**：`do_checkin/get_status`（Task 1 定义，Task 3 消费）、`st7305_panel_create`（Task 6 定义，Task 7 消费）、`UiStateMachine`（Task 7 定义，Task 8 消费）；mac 身份语义在 Task 1（后端）与 Task 3（MCP device_mac）两侧一致。
