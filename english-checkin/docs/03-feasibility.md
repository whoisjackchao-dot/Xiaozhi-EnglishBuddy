# 可行性与证据基线

> 日期：2026-12-28
> **结论范围：文档／源码／本机隔离验证，不是端到端验收，不是真机验收，也不是学习效果证明。**
> 当前未编写产品代码；以下为调研与基线测试结果。

## 1. 证据等级

| 标记 | 含义 |
| --- | --- |
| 实测 | 本次实际运行命令、调用隔离服务或观察系统所得 |
| 类型或源码 | 读取了匹配版本的类型或固定提交的源码，但未运行对应功能 |
| 官方文档 | 厂商/机构明确提供的接口或约束，**不等于**账户/设备已验证 |
| 拟定设计 | 本项目新规则，**不能标成现成功能** |
| 未验证 | 尚需账号、设备或实现验证，明确列为门槛 |

每条结论填写：结论｜等级｜来源（文件/提交/实验 ID）｜日期与版本｜验证范围。

## 2. 环境基线

| 项 | 值 |
| --- | --- |
| 硬件 | WSL2 x86_64，12 逻辑核，15 GiB 可见内存；**无实体小智/ESP32 设备可见性声明** |
| 系统 | Ubuntu 26.04 LTS，Linux 6.18.58.1-microsoft-standard-WSL2 |
| 工具链 | `/usr/bin/g++` 15.2.0（sha256 `e6718f7e…`）；`/usr/bin/python3` 3.14.4（sha256 `52e0a13e…`）；`/home/shiwenc/.nvm/versions/node/v24.19.0/bin/node` v24.19.0（sha256 `bc17c508…`）；`/usr/bin/git`（sha256 `d568b97d…`）；完整值见 `docs/evidence/M0/tool_sha256.txt` |
| 其他工具 | `pwsh` 不在 PATH；`cmake`/`ninja` 不在 PATH，但发现于 `/home/shiwenc/.espressif/python_env/idf5.5_py3.12_env/bin`（cmake 4.4.3，ninja 1.13.2）；Emscripten/emcc 不在 PATH；ESP-IDF 位于 `/home/shiwenc/esp/esp-idf`（版本头 5.5.5），与仓库文档期望的 5.5.6 有补丁版本差异 |
| 依赖源 | inkslate 克隆缺少 `managed_components/lvgl__lvgl` 与 `78__xiaozhi-fonts`（gitignored）；Python 测试依赖通过 `python3 -m pip install --target .pydeps` 安装（`python3 -m venv` 因缺 ensurepip 失败） |
| 上游提交 | `Xiaozhi-EnglishBuddy@b36901c1e2c8fbd0fe3c226036886c7170bdf9c5`；`inkslate@0abbace5bec871254310fa74de018b6c5c4faa55` |

> **本基线不能证明**：真机屏幕/音频/按键行为、小智官方或自建服务端 MCP 往返、学习效果、真实网络时延、设备内存/功耗；**基线不构成任何性能承诺**。
> 工具链版本与上游要求不完全一致（IDF 5.5.5 vs 5.5.6，缺少 pwsh/emcc），因此本机结果不能外推为发布流水线结果。

## 3. 源码与外部依据核查

| 结论 | 等级 | 来源 | 日期/版本 | 验证范围 |
| --- | --- | --- | --- | --- |
| EnglishBuddy 后端为小型 FastAPI + SQLAlchemy 服务，MIT；评测供应商为 FakeVendorEvaluator 固定 85 分路径；包含设备激活、课程包、学情事件、错词本、打卡/streak。 | 类型或源码 | `repos/Xiaozhi-EnglishBuddy/backend/**`、`CONTRACT.md`、`LICENSE`；GitHub API `license.spdx_id=MIT` | b36901c，2026-12-28 读取 | 只读源码，未把其声明当实测 |
| EnglishBuddy 打卡日期使用 `date.today()`，依赖服务器本地时区；目标用户在北京，存在跨日边界不一致风险。 | 类型或源码 | `backend/app/services/checkin.py` 第 10、22、32 行 | b36901c | 需要修复与测试（Q12） |
| EnglishBuddy `LearningEvent.event_uuid` 为全局唯一，`apply_event` 只按 UUID 查重，幂等键未按设备隔离。 | 类型或源码 | `backend/app/models.py` 第 29 行；`backend/app/services/learning.py` 第 6 行 | b36901c | 需要修复与测试（Q12） |
| inkSlate 为 Waveshare ESP32-S3-RLCD-4.2 固件，MIT；包含 LVGL 1-bit App 框架（Page 生命周期、PageChrome、破坏后重建）、控制面、设备端 MCP 工具注册、NVS 服务、模拟器与审计门禁。 | 类型或源码 | `repos/inkslate/README.md`、`main/boards/waveshare-s3-rlcd-4.2/ui/README.md`、`ui/host/control_plane.cc` | 0abbace，2026-12-28 读取 | 只读源码；未声称设备已运行 |
| inkSlate 当前 UI 源码未发现现成英语学习 App/英语模块（`english`/`英语` 搜索只命中城市名英文说明）。 | 类型或源码 | 对 `ui/`、`sim/` 的 grep 结果（0 个英语 App 命中） | 0abbace | 搜索范围不含上游 `main/application.cc` 等；不影响“需要新增独立模块”的结论 |
| inkSlate 现有 MCP 工具由设备端 `McpServer::AddTool` 注册，后台作为客户端经 WebSocket/MQTT 发送 JSON-RPC `initialize`/`tools/list`/`tools/call`。 | 官方文档/源码 | `docs/mcp-protocol.md`、`docs/mcp-usage.md`、`ui/host/control/nav_commands.cc` 等 | 0abbace | 协议文档与代码形状；未做真机/云端 MCP 往返 |
| 记忆法证据：练习性测试与分散练习高效用；检索练习可改善长期保持；间隔长度应随目标保持间隔变化。 | 外部文献（调研记录） | Dunlosky et al. 2013（PMID 26173288）、Cepeda et al. 2006（PMID 16719566）、Roediger & Karpicke 2006（PMID 16507066）；详见 `docs/research-notes.md` | 2026-12-28 读取摘要/公开 PDF | 文献结论不能当作本项目学习效果实测 |
| 教育部 2022 课程方案：小学英语起始年级一般为三年级；英语课标含 3–6 年级及听说读写要求。 | 官方文档 | 教育部 PDF/通知，URL 见 `docs/research-notes.md` §1 | 2026-12-28 读取 | 只决定内容方向，不证明教学效果 |
| 开源许可证边界：Anki 为 AGPL-3.0；Echo-Loop 为 PolyForm Noncommercial 1.0.0；fsrs4anki/ts-fsrs/SSP-MMC 为 MIT；fsrs-rs 为 BSD-3-Clause；LuciaDictionary 为 Apache-2.0。 | 官方文档/源码 | 各仓库 LICENSE/README 与 GitHub API；详见 `docs/research-notes.md` §3 | 2026-12-28 查询 | 未做法律意见；用于禁止/允许搬码的工程边界 |

## 4. 隔离实验

| ID | 操作 | 观察 | 可得结论 |
| --- | --- | --- | --- |
| `E01` | 在 EnglishBuddy 后端：`PYTHONPATH=<project>/.pydeps python3 -m pytest -q` | `25 passed, 1 warning in 0.54s`；日志 `evidence/M0/englishbuddy_pytest_baseline.log` | 基线后端测试通过；**不能**证明打卡时区或跨设备幂等正确（缺相应用例） |
| `E02` | 按 `ui/tests/run_tests.ps1` 源码列表用 g++ 手动编译并运行宿主测试（`-I board -I main -I repo`） | 编译成功；运行 `10549 checks, 2 failures`，失败在 `test_framework.cc:2083-2084`（`volume=99999999999` 在 64 位 Linux `long` 上被 `ParseIntStrict` 拒绝而非饱和到 100）；日志 `evidence/M0/inkslate_host_test.log` | 基线在 Linux 宿主存在 2 条平台相关失败；与本项目功能无关但影响全量绿；计划作为小修（Q13）并在修复后复测 |
| `E03` | 运行 `audit_includes.py`、`audit_contract.py`、`audit_build_config.py`、`audit_format.py` | 四者均退出 0；105 文件 0 硬件依赖违规；15 个页面注册；格式 180 文件 0 新增违例 | 现有结构审计可作为集成回归基线；新增页面/文件后需重跑 |
| `E04` | 读取 `ui/README.md`、`ui/framework/services.h`、`ui/apps/memo_*`、`ui/host/device_services.cc`、`sim/core/sim_app.cc`、`ui/host/control_plane.cc` | 存在“纯逻辑 model + AppContext 服务 + Page + NVS/内存 Mock + MCP/串口控制面”的现成扩展模式；菜单当前 12 个可见条目（9 槽位 + hello/memo/webcfg），网格支持按页偏移 | 新增 `english` 模块可沿用该模式；追加第 13 项会影响菜单计数/截图断言，需批准 Q10 并更新 |
| `E05` | 读取 `docs/mcp-protocol.md` 与 `ui/host/control/*_commands.cc` | MCP 工具是 JSON-RPC 2.0 `tools/call`；参数由 `PropertyList` 定义；现有工具在 `InitializeControlPlane` 中集中注册 | 可在设备控制面注册 `self.english.*`；但本机无真实传输/云端，需模拟工具层并标缺口 |
| `E06` | 查看渲染测试所需源：`ls managed_components` / 查找 `lvgl.h`、字体目录 | 新鲜克隆无 `managed_components`；未发现本机已有 `lvgl__lvgl`/`78__xiaozhi-fonts` 目录；cmake/ninja 存在于 `.espressif` Python 环境路径 | 渲染/WASM 测试当前未验证；需要拉取锁定版本源后运行，否则渲染证据标 `BLOCKED` |

> 隔离实验是**历史特征证据**，不得冒充产品测试。E01/E02/E03 的结果只对应各自命令和日期。

## 5. 已知缺口与下一阶段证据要求

| ID | 缺口 | 需要的证据 | 当前处理 |
| --- | --- | --- | --- |
| `B01` | 无实体小智设备/ESP32-S3，未验证屏幕、按键、音频、内存、功耗 | 取得设备后烧录固件，按用例执行按键/页面/内存 H 证据并记录串口日志 | 本期不做真机验收；不得声称真机通过 |
| `B02` | 未验证真实小智服务端与设备端 MCP 的 `tools/list`/`tools/call` 往返及 LLM 选工具 | 在自建/官方小智服务端配对设备，抓取 JSON-RPC 请求/响应并人工确认页面变化 | 只用同源 `EnglishToolService` 模拟客户端 + 源码/构建证据；真实往返标 `BLOCKED` |
| `B03` | 未验证对北京小学生的可用性、学习效果、10–15 分钟时长 | 伦理/监护人同意后的小范围试点，或先做非儿童可用性测试（另行批准） | 不声称学习效果；文献仅作设计依据 |
| `B04` | 渲染/WASM 测试依赖未就绪：LVGL 9.4、xiaozhi-fonts 1.6.0、Emscripten 缺失 | 拉取锁定版本源，用 `.espressif` 环境 cmake/ninja 构建 `rlcd_sim_tests`；能运行则记录快照，失败则记录错误 | 当前 `NOT_RUN`；取得依赖后补；否则最终标 `BLOCKED` |
| `B05` | 现有 Linux 宿主测试基线 2 条失败（64 位 long 与 Windows MinGW 差异） | 最小修复 `ParseIntStrict` 平台一致性后重跑全量宿主测试 | 待 Q13 批准；不批准则保留为已知基线失败 |
| `B06` | 词库仅计划 80 词样本，未核对官方课标词表；长时间使用会出现无新词/无任务 | 逐词对照课标附录/教研审核，扩充词库并加数据审计 | 文档与 UI 标注样本；不宣称官方词表；`no_tasks` 不伪造打卡 |
| `B07` | 新模块加入使主菜单从 12 项变为 13 项，网格第 2 页/截图基线可能变化 | 运行菜单模型/渲染测试，确认第 13 项可见可达且既有条目不变；更新受影响的计数/截图断言 | 待 Q10 批准；若分页/渲染失败，重新提交设计，不静默破坏既有菜单 |
| `B08` | 真机 NVS 写入失败/ Flash 寿命/序列化长度边界未实测 | 设备上做写入/重启/损坏状态测试并记录；宿主机先验证 ≤3500 字节序列化预算 | 当前只做宿主机预算与回退测试；不承诺掉电一致性 |
| `B09` | EnglishBuddy 并发打卡竞态、数据库迁移、真实语音评测未修复 | 并发测试 + 事务/锁方案；如要真实评测需供应商接入与费用授权 | 明示不在本期；只修 Q12 两项 |
| `B10` | 真实小智 MCP 传输对 JSON 文本长度的限制未验证 | 在服务端抓包并检查工具返回长度；超限则压缩 JSON/字段 | 当前按紧凑单行 JSON 设计并预算长度；不承诺所有服务端兼容 |

> “需要的证据”写成可执行动作；“当前处理”写口径限制，不写“待补充”。

**后续状态补记（2026-12-28，实现后，不涂改上表基线）**：
- `B04` 部分解除：已取得 LVGL 9.4.0 + xiaozhi-fonts 1.6.0 并运行原生 `rlcd_sim_tests`（3508 checks 0 failures，6 张英语页 PNG）；WASM/Emscripten 重建仍未执行。
- `B05` 已解除（Q13 批准）：`ParseIntStrict` 平台一致性修复后宿主测试 10549 checks 0 failures；另修 `mock_services.cc` C 链接声明与 `test_sim_core.cc` 路径分隔符两项 Linux 宿主移植性问题。
- `B07` 已处理：主菜单追加第 13 项 `english`，更新 4 处菜单计数断言并通过渲染测试；原 12 项顺序未变。
- 仍开放：`B01`（设备未编译/烧录）、`B02`（真实 MCP 传输/云端未联调）、`B03`（学习效果未验证）、`B06`（样本词库）、`B08`（真机 NVS 未验证）、`B09`（上游并发/迁移/真实评测）、`B10`（真实返回长度限制）。

## 6. 工作审视报告

**原定目标（本轮）**：完成澄清后调研、拉取两仓库、建立阶段 0/1 基线、写设计供批准。**不写产品代码、不部署、不刷机、不接真实用户。**

**完成情况**：
- [x] 两仓库克隆并记录 commit；GitHub 元数据/许可证核对。
- [x] 记忆法与课程政策调研，写入 `docs/research-notes.md`（含限制）。
- [x] 基线测试：EnglishBuddy 25 passed；InkSlate 四项审计通过；宿主测试发现 2 条 Linux 平台相关基线失败并留证。
- [x] 设计文档（待批准）、决策登记、需求、可行性/缺口台账。
- [ ] 设计审查子 agent 结果（进行中；回填后处理“需用户回答”项）。
- [ ] 渲染测试依赖评估/拉取（下一轮，仅在需要时做，不冒充已运行）。

**发现的问题与修正**：

| 严重程度 | 具体问题 | 原因 | 本次修正 |
| --- | --- | --- | --- |
| 必须改正 | EnglishBuddy 打卡日期依赖服务器本地时区、事件幂等未按设备隔离 | 原实现按单机/单时区假设编写；测试未覆盖跨时区与多设备 | 纳入上游修复范围（Q12 待批准）并设计测试 |
| 必须改正 | 现有 InkSlate 宿主测试在 Linux 上有 2 条失败，README 基线是 Windows/MinGW | 测试/实现依赖 `long` 为 32 位时 `strtol` 饱和；Linux 64 位 `long` 行为不同 | 记录真实基线；提出最小平台一致性修复（Q13 待批准） |
| 应当改正 | 初次手动宿主编译漏 `-I .` 导致 `main/ota_server_time.h` 找不到 | 照抄 ps1 路径分隔时漏掉仓库根 include | 修正命令后编译成功；基线结果基于修正后的命令 |
| 应当改正 | 设计初稿引用了未核实的“Peterson”表述 | 把常识性设计判断写成文献依据 | 调研记录已改为“设计判断，不作为实证结论” |
| 必须改正 | 独立设计审查指出 4 处实现歧义：现有字库无 IPA 字形；答题阶段 `speak_text` 可能泄露答案；首次答错后 retry 未完成即跨日状态未定义；切年级的作用范围/生效时机未定义 | 初稿把“音标上屏”当作现成能力而未核对字库；`speak_text` 只写了用途未写防泄露；跨日/切级边界没有写成状态规则 | 设计/契约已改为：不保存/不显示 IPA；按阶段/题型规定 `speak_text` 防泄露；明确 retry 未完成跨日按词进度重建；明确 `SetGrade` 跨年级保留、未打卡立即重建/已打卡次日生效；补充 `ENG-ENGINE-13/14`、`ENG-TOOL-08` 用例 |

**下次重点关注**：等待独立审查意见并修正设计；获得用户对 Q09–Q14 的批准后，按 `docs/05-plan.md`/`docs/06-test-matrix.md` 先写失败测试，再实施 M1。
