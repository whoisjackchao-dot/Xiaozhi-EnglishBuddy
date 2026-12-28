# 口袋外教 REST 契约（CONTRACT.md）

> **本文件是计划 B（固件）与计划 C（小程序）的唯一对接依据，任何改动需同步评审三份计划。**

- Base URL：`http://<host>/api/v1`
- 鉴权：除 `POST /devices/activate`、`GET /health`、`POST /learning/checkin`、`GET /learning/checkin/status` 外，所有端点要求 `Authorization: Bearer <device_token>`；无效/缺失 token 返回 `401`。
- mac 身份鉴权：`/learning/checkin` 两个端点的调用方为小智服务端 MCP 工具，设备身份即 mac，非 Bearer。
- 打卡自然日按北京时间（`Asia/Shanghai`）计算，不依赖服务器本地时区；`event_uuid` 幂等键按 `(device_id, event_uuid)` 隔离（不同设备可复用同一 UUID）。
- 示例中的 `device_token` 为激活接口返回的 token（长度 ≥ 32 的 URL-safe 字符串），下文以 `Bearer <token>` 表示。

## 端点总览

| Method | Path | 鉴权 | 说明 |
|---|---|---|---|
| GET | /api/v1/health | 无 | 健康检查 |
| POST | /api/v1/devices/activate | 无 | 设备激活，返回 device_token |
| GET | /api/v1/ota/check | Bearer | OTA 固件检查 |
| GET | /api/v1/content/manifest | Bearer | 课程包清单（按版本增量） |
| GET | /api/v1/content/packages/{name} | Bearer | 获取单个课程包内容 |
| POST | /api/v1/speech/evaluate | Bearer | 语音评测（multipart 直传音频） |
| POST | /api/v1/learning/events | Bearer | 批量上报学情事件（幂等） |
| GET | /api/v1/learning/wrong-words | Bearer | 查询错词本 |
| GET | /api/v1/learning/summary | Bearer | 查询学情概要 |
| POST | /api/v1/learning/checkin | mac | 语音打卡（幂等），返回 streak |
| GET | /api/v1/learning/checkin/status | mac | 查询打卡状态与连续天数 |

## 逐端点契约

### 1. GET /api/v1/health

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| GET | /api/v1/health | 无 | — | `{"status": "ok"}` |

### 2. POST /api/v1/devices/activate

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| POST | /api/v1/devices/activate | 无 | `{"serial": "SNE2E", "bind_code": "PEP2026"}` | `{"device_token": "Xk9...url-safe-token..."}` |

- Content-Type: `application/json`
- `bind_code` 错误 → `403 {"detail": "invalid bind code"}`
- 同一 serial 重复激活返回相同 token（幂等）。
- 可选字段 `mac`：设备 MAC（String(32)），非空时写入设备（小智语音打卡用它作设备身份）。

### 3. GET /api/v1/ota/check

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| GET | /api/v1/ota/check | Bearer | `/api/v1/ota/check?fw_ver=1.0.0` | `{"latest": "1.0.0", "url": null}` |

- Query: `fw_ver`（当前固件版本，必填）。
- 注意：OTA 路径不带 `/devices` 前缀（裁决：实际路径 `/api/v1/ota/check`）。

### 4. GET /api/v1/content/manifest

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| GET | /api/v1/content/manifest | Bearer | `/api/v1/content/manifest?since_ver=1` | `{"latest_version": 2, "packages": [{"name": "pep-grade3-unit1", "version": 2, "sha256": "aaaa...64位hex"}]}` |

- Query: `since_ver`（可选，默认 0）。仅返回 `version > since_ver` 的包，按 version 升序。
- 无任何包时：`{"latest_version": 0, "packages": []}`。

### 5. GET /api/v1/content/packages/{name}

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| GET | /api/v1/content/packages/{name} | Bearer | `/api/v1/content/packages/pep-grade3-unit1` | `{"name": "pep-grade3-unit1", "version": 2, "sha256": "aaaa...64位hex", "grade": 3, "unit": 1, "words": [{"word": "apple", "phonetic": "/ˈæpl/", "meaning": "苹果", "example": "I like apples."}]}` |

- 响应 = 包元数据（name/version/sha256）+ payload 逐字段展开（grade/unit/words…）。
- 包不存在 → `404 {"detail": "package not found"}`。

### 6. POST /api/v1/speech/evaluate

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| POST | /api/v1/speech/evaluate | Bearer | multipart/form-data：`audio`=("a.wav", 文件字节, "audio/wav")，`word`="apple" | `{"score": 85.0, "stars": 2}` |

- Content-Type: `multipart/form-data`
- 星级映射：score ≥ 90 → 3；≥ 70 → 2；≥ 50 → 1；否则 0。
- 评测服务异常时降级返回 `{"score": -1, "stars": 0, "degraded": true}`。

### 7. POST /api/v1/learning/events

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| POST | /api/v1/learning/events | Bearer | `{"events": [{"event_uuid": "3f2a...", "word": "apple", "score": 85.0, "stars": 2}]}` | `{"accepted": 1, "duplicates": 0}` |

- Content-Type: `application/json`
- 事件字段：`event_uuid`（客户端生成 UUID，幂等键）、`word`、`score`（float）、`stars`（int，默认 0）。
- 同一设备的重复 `event_uuid` 计入 `duplicates`，不重复写入。
- 错词本规则：score < 50 入本（wrong_count +1）；连续 ≥ 3 次高分（score ≥ 70）出本。

### 8. GET /api/v1/learning/wrong-words

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| GET | /api/v1/learning/wrong-words | Bearer | — | `{"words": [{"word": "apple", "wrong_count": 3}]}` |

- 仅返回当前设备的错词；无错词时 `{"words": []}`。

### 9. GET /api/v1/learning/summary

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| GET | /api/v1/learning/summary | Bearer | `/api/v1/learning/summary?days=7` | `{"total": 2, "avg_score": 70.0, "practiced_words": 2}` |

- Query: `days`（可选，默认 7），统计近 N 天内当前设备的事件。
- 无数据时 `avg_score` 为 0.0。

### 10. POST /api/v1/learning/checkin

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| POST | /api/v1/learning/checkin | mac | `{"mac": "AA:BB:CC:DD:EE:01"}` | `{"checked": true, "streak": 1, "already": false}` |

- Content-Type: `application/json`
- mac 身份鉴权：调用方为小智服务端 MCP 工具，设备身份即 mac，非 Bearer。
- 幂等：同一设备同一天重复打卡返回 `already: true`，不重复写入。
- streak：连续自然日打卡天数；今天或昨天有打卡才起算，向回数连续天数。
- 未知 mac → `404 {"detail": "unknown device mac"}`。

### 11. GET /api/v1/learning/checkin/status

| Method | Path | 鉴权 | 请求示例 | 响应示例 |
|---|---|---|---|---|
| GET | /api/v1/learning/checkin/status | mac | `/api/v1/learning/checkin/status?mac=AA:BB:CC:DD:EE:01` | `{"streak": 2, "total": 5, "today_checked": false}` |

- Query: `mac`（设备 MAC，必填）。
- `today_checked`：该设备今天是否已打卡。
- 未知 mac → `404 {"detail": "unknown device mac"}`。

## 已知实现约束

- 开发/测试环境使用 SQLite；生产经 `DATABASE_URL` 切 PostgreSQL。
- MVP 音频经 multipart 直传评测接口（不引入 OSS 依赖）。
- 评测供应商当前为 FakeVendorEvaluator（固定 85.0 分路径），接入真实供应商仅替换内部实现，契约不变。
- `GET /ota/check` 的 `latest` 恒等于请求的 `fw_ver`（MVP stub，无版本管理），灰度/版本管理 P1 落地；固件对接时勿据 latest 判断升级。
