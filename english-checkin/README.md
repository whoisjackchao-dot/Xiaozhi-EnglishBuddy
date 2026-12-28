# 小智 AI × InkSlate 英语打卡单模块（english-checkin）

本目录是 2026-12-28 完成的项目交付包，随 `Xiaozhi-EnglishBuddy` 仓库一并分发。它包含：

1. **后端修复**（在本仓库原路径 `backend/` 内）：EnglishBuddy 打卡日期按北京时间、学习事件幂等按 `(device_id, event_uuid)` 隔离，并附新增测试。
2. **InkSlate 集成模块**：`inkslate-overlay/` + `inkslate-overlay.patch`，把独立英语打卡 App（页面/纯逻辑/MCP 工具/NVS store/模拟器/测试）覆盖到 [Sheldo-G/inkslate](https://github.com/Sheldo-G/inkslate)（基线提交 `0abbace5bec871254310fa74de018b6c5c4faa55`）。
3. **dayu 过程文档与调研**：`docs/`（需求、决策、可行性、ADR、契约、测试矩阵、证据日志、验收、交付、记忆法/课标/开源项目调研、设计文档与截图）。
4. **软件模拟小智 MCP 客户端**：`tools/english_mcp_sim.py`（仅标准库，自动编译并驱动 `inkslate-overlay/.../ui/tests/english_mcp_sim.cc`）。

> 范围与边界：本地、合成词库、软件模拟验证。**未验证**：设备 `idf.py build`/烧录、真实小智服务端 MCP 往返、真实北京小学生学习效果、NVS 真机掉电安全。详见 `docs/09-acceptance.md` 与 `docs/07-evidence-log.md`。

## 1. 后端改动（本仓库原路径）

| 文件 | 改动 |
| --- | --- |
| `backend/app/services/checkin.py` | 打卡自然日按北京时间（`Asia/Shanghai`）计算；“今天”可通过 `_now_utc`/`today_in_beijing` 测试注入 |
| `backend/app/models.py` | `LearningEvent` 唯一约束改为 `(device_id, event_uuid)` |
| `backend/app/services/learning.py` | 事件幂等查重按设备 + UUID |
| `backend/tests/test_checkin.py` | 新增 UTC/北京跨日边界与零点连续打卡测试 |
| `backend/tests/test_learning.py`、`test_models.py` | 新增两台设备复用同一 `event_uuid` 的隔离测试 |
| `backend/CONTRACT.md` | 记录北京时间口径与设备级幂等 |

验证：`pytest -q` → **29 passed**（基线 25 + 新增 4）。

## 2. InkSlate 覆盖层

- `inkslate-overlay/`：31 个新增/修改文件，路径与 inkslate 仓库根一致；包含新 App 源码、CMake/测试/模拟器接入、主菜单第 13 项及 3 项 Linux 宿主移植性修复。
- `inkslate-overlay.patch`：等价统一补丁（已用干净 checkout + `git apply --check` 验证；基线 `0abbace`）。

在干净的 inkslate 检出上应用（二选一）：

```bash
git checkout 0abbace5bec871254310fa74de018b6c5c4faa55
# 方式 A：应用补丁
git apply /path/to/english-checkin/inkslate-overlay.patch
# 方式 B：直接覆盖文件
cp -a /path/to/english-checkin/inkslate-overlay/. /path/to/inkslate/
```

模块说明（页面键位、MCP/串口契约、测试命令）见 `docs/english-checkin.md` 或 `inkslate-overlay/docs/english-checkin.md`。

## 3. 模块做了什么

- InkSlate 主菜单追加第 13 项 **英语打卡**（页面 `english`）；**打开即进入**当天第一张学习/复习卡或完成小结。
- 自编样本词库（3–6 年级各 20 词，共 80 词；无 IPA 音标）；每天最多 **5 新词 + 3 到期复习**，交错排列；间隔 **1/3/7/15/30/60 天**。
- 新词学习卡 → 词义选择小测；复习按 stage 出词义/语境选词/拼写选择；答错即时反馈，并在当天末尾追加一次**不同题型**的再练（每词每天最多一次）。
- 完成全部任务后自动打卡；同日幂等；连续自然日 streak，缺卡重置；本地日期未同步时拒绝学习/打卡。
- 设备端 MCP 工具（仅 5 个）：`self.english.open`、`today`、`answer`、`next`、`progress`。不暴露 `set_grade/reset/clear` 等管理工具；`open` 自动切页并开始/继续。
- `speak_text` 按阶段/题型防答案泄露；“听音”由小智朗读 `speak_text`，固件不存音频、不做发音评分。
- 真机状态存 NVS `english/state`（`NvsEnglishStore`，互斥锁）；模拟器用同源 `MockEnglish` 纯内存引擎；损坏状态回退默认并记日志。

## 4. 证据摘要（2026-12-28，Linux 宿主/模拟器）

| 验证 | 结果 |
| --- | --- |
| 英语引擎 + MCP 语义目标测试 | `7392 checks, 0 failures` |
| 模拟器核心测试 | `318 checks, 0 failures` |
| 模拟器渲染测试（含英语页 6 张 PNG） | `3508 checks, 0 failures` |
| InkSlate 全量既有宿主测试 | `10549 checks, 0 failures` |
| MCP 等价软件模拟 | `PASS (268 checks, 30 transcript records)` |
| EnglishBuddy 后端 pytest | `29 passed` |
| include/contract/format/buildcfg 审计 | 全部通过 |

原始日志、截图、transcript、失败（RED）记录见 `docs/evidence/`；索引见 `docs/07-evidence-log.md`、验收见 `docs/09-acceptance.md`。

## 5. 复跑 MCP 模拟（本目录内）

```bash
python3 tools/english_mcp_sim.py --out /tmp/english_mcp_transcript.jsonl
```

脚本会从当前目录下查找 `inkslate-overlay/...`（或设置 `--driver` 使用已编译的模拟驱动）。

## 6. 明确未完成 / 不宣称

- 未执行设备 `idf.py build`、烧录或真机 NVS/屏幕验证（本机 IDF 导出环境不完整、无设备）。
- 未联调真实小智云端/自建服务端；`tools/english_mcp_sim.py` 是 stdio 模拟客户端，不冒充真实 WebSocket/MQTT/LLM 行为。
- 未做真实学生可用性/学习效果/时长实验；文献仅作设计依据。
- 词库仅 80 词样本，未逐词核对官方课标附录；长期使用会出现“今日无任务”。
- 上游 EnglishBuddy 并发打卡竞态、数据库迁移、真实语音评测（仍 FakeVendor）未处理。
