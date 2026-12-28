# 证据日志（分层索引）

> 更新：2026-12-28。只追加，不涂改历史；修正以新增条目表达。
> 证据文件位于 `docs/evidence/<里程碑>/`；命令输出需脱敏（无 Key/SSID/个人信息）。

## 1. 阶段 0 基线（M0，已完成）

| 时间（UTC+8） | 对象 | 层级 | 状态 | 命令/操作 | 实际结果 | 证据路径 |
| --- | --- | --- | --- | --- | --- | --- |
| 2026-12-28 | EnglishBuddy 后端基线 | T | `PASS` | `PYTHONPATH=<project>/.pydeps python3 -m pytest -q`（在 `backend/`） | `25 passed, 1 warning in 0.54s` | `evidence/M0/englishbuddy_pytest_baseline.log` |
| 2026-12-28 | InkSlate 宿主测试基线（手动按 ps1 源列表） | T | `FAIL`（2 条既有平台差异） | g++ 15.2.0 `-std=c++17 -Wall -Wextra -Werror -I board -I main -I repo ...` → 运行 | 编译成功；`10549 checks, 2 failures`，失败 `test_framework.cc:2083-2084`（`volume=99999999999` 在 64 位 Linux 未饱和到 100）；WAV 样本缺失提示不计通过 | `evidence/M0/inkslate_host_test.log` |
| 2026-12-28 | InkSlate include 审计 | D | `PASS` | `python3 .../audit_includes.py` | 105 文件，0 处硬件依赖违规 | `evidence/M0/inkslate_includes_audit.log` |
| 2026-12-28 | InkSlate contract 审计 | D | `PASS` | `python3 .../audit_contract.py` | legacy 清零/15 页注册/按键单路径/webcfg token 闸门通过 | `evidence/M0/inkslate_contract_audit.log` |
| 2026-12-28 | InkSlate buildcfg 审计 | D | `PASS` | `python3 .../audit_build_config.py` | 6/6 通过 | `evidence/M0/inkslate_buildcfg_audit.log` |
| 2026-12-28 | InkSlate format 审计 | D | `PASS` | `python3 .../audit_format.py` | 180 文件 0 新增违例，12 行存量豁免 | `evidence/M0/inkslate_format_audit.log` |
| 2026-12-28 | 环境基线 | D | `PASS` | `uname`/版本/哈希记录 | 见 `03-feasibility.md` §2 与 `evidence/M0/tool_sha256.txt` | `evidence/M0/tool_sha256.txt` |

> 初次手动宿主编译漏 `-I .` 的失败是环境/命令问题，已在修正后重跑；不计入业务 RED。

## 2. M1/M2 实现与验证（2026-12-28）

| 对象 | 用例/范围 | 层级 | 状态 | 命令/操作 | 实际结果 | 证据路径 |
| --- | --- | --- | --- | --- | --- | --- |
| 英语引擎 TDD RED | 词库/计划/调度/打卡/序列化骨架 | T | `FAIL`（预期） | 编译 `english_model.cc`（stub）+ `test_english.cc` | `13 checks, 13 failures`（词库/行为缺失） | `evidence/M1/english_model_red.log` |
| 英语工具 TDD RED | `EnglishToolService` 语义 | T | `FAIL`（预期） | 编译 stub `english_tools.cc` + `test_english.cc` | 断言失败/因空输出中止（行为缺失） | `evidence/M1/english_tools_red.log` |
| 英语引擎 + 工具 GREEN | `ENG-ENGINE-01..14`、`ENG-TOOL-01..08`、`ENG-STORE-01..02` | T | `PASS` | g++ `-std=c++17 -Wall -Wextra -Werror -I board english_model.cc english_tools.cc test_english.cc -o /tmp/opencode/rlcd_english_test` → 运行 | `7392 checks, 0 failures` | `evidence/M1/english_final_test.log` |
| 上游 EnglishBuddy RED | 北京时间/设备级幂等新增用例 | T | `FAIL`（预期） | `PYTHONPATH=<project>/.pydeps python3 -m pytest -q` | `4 failed, 25 passed`（时区 2、幂等 2） | `evidence/M1/englishbuddy_red.log` |
| 上游 EnglishBuddy GREEN | 两项修复 + 回归 | T | `PASS` | 同上（修复后） | `29 passed, 1 warning in 0.45s`；最终复跑 `29 passed` | `evidence/M1/englishbuddy_green.log`、`evidence/M1/englishbuddy_final.log` |
| Linux 宿主平台一致性（Q13） | `ParseIntStrict` + 现有全量宿主测试 | T | `PASS` | 按 `ui/tests/run_tests.ps1` 源列表 g++ 手动编译并运行 | `10549 checks, 0 failures`（修复前为 10549/2 failures） | `evidence/M1/inkslate_host_test_after_q13.log`、`evidence/M1/host_final_test.log` |
| 模拟器核心阶段 1（含新模型/工具） | `sim/tests/test_sim_core.cc` + 新源 | T/D | `PASS` | g++ 手动按 `run_sim_tests.ps1` 源列表（含 english_model/tools）编译运行 | `318 checks, 0 failures`（修复 test_sim_core 反斜杠路径的 Linux 移植性后） | `evidence/M1/sim_core_final_test.log` |
| 模拟器渲染快照（含英语页 §25） | `ENG-UI-01..09` | C + 渲染 | `PASS` | `.espressif` cmake/ninja 构建 `rlcd_sim_tests`；`RLCD_ENGLISH_SHOT_DIR=/tmp/opencode/english_shots ...` | 构建 exit 0；`3508 checks, 0 failures`；生成 6 张 400×300 PNG | `evidence/M1/sim_build_final.log`、`evidence/M1/sim_render_tests_final.log`、`evidence/M1/english_screenshots/` |
| 结构审计（修改后） | include/contract/buildcfg/format | D | `PASS` | 四个 `audit_*.py` | 全部 exit 0；include 111 文件 0 违规；contract 16 页；format 0 新增违例 | `evidence/M1/audit_*_final.log` |
| MCP 等价模拟（小智控制） | 5 工具序列/错误/权限/时间未同步/幂等 | T/C | `PASS` | `python3 tools/english_mcp_sim.py --out docs/evidence/M2/english_mcp_transcript.jsonl`（脚本自动 g++ 编译 `english_mcp_sim.cc`） | `ENGLISH MCP SIM: PASS (268 checks, 0 failures; 30 transcript records)` | `evidence/M2/english_mcp_sim.log`、`english_mcp_transcript.jsonl` |
| 工作区变更记录 | 两仓库修改/新增清单 | D | 已记录 | `git status --short` / `git diff --stat` | 见文件（未 commit/push；保留上游 commit + 本地 diff） | `evidence/M2/working_tree_diff_stat.txt` |
| 设备构建/真机/云 MCP/学习效果 | `H-01..03`、`ENG-STORE-03` 真机部分 | H | `BLOCKED` | 未执行 | 本机无可用完整 ESP-IDF 导出（缺 libusb/venv 版本不匹配）且无设备/服务端；**未编译/烧录/联调** | 见 `03-feasibility.md` 缺口 `B01/B02/B04` |

### 2.1 测试环境与依赖取证

- LVGL 9.4.0 与 xiaozhi-fonts 1.6.0 已拉取到 gitignored `managed_components/`（不进入提交）；渲染测试依赖就绪（`B04` 部分解除，WASM/Emscripten 重建仍未执行）。
- CMake/Ninja 使用 `/home/shiwenc/.espressif/python_env/idf5.5_py3.12_env/bin`（cmake 4.4.3 / ninja 1.13.2）；`pwsh` 不在本机，PowerShell 入口未直接执行，采用等价 Linux 命令。
- 修复的宿主移植性问题（除功能本身外）：`ParseIntStrict` 64 位 long 饱和一致性（Q13 已批准）；`mock_services.cc` 中 C 链接 emoji 声明移出匿名命名空间；`test_sim_core.cc` capture 路径分隔符按平台选择。均为让 Linux 宿主能复跑既有测试；未改变 Windows 语义。

## 3. 残余风险与未验证项（截至交付）

- **设备端未编译/烧录**：`english_commands.cc`、`device_services.cc` 的 NVS 实现、`ui_host.cc` 设备注册仅经源码审查与模拟器同源页面/控制语义测试；`idf.py build` 未成功运行，不宣称设备可构建/可运行。
- **真实 MCP 传输与云端 LLM 行为未验证**：`english_mcp_sim.py` 是软件模拟驱动（stdio 简单命令 + JSON-RPC 形状包装），与真实小智服务端 `tools/list`/`tools/call`/LLM 选工具不同；`H-02` 仍 `BLOCKED`。
- **学习效果/时长未验证**：无真实北京小学生数据/伦理审批；文献只作设计依据。
- **NVS 写入失败/掉电一致性/Flash 寿命**：仅宿主机序列化预算与回退测试；真机 `B01/B08`。
- **原有测试路径**：渲染测试运行时若未设置 `TEMP`，既有测试仍会在当前目录生成带反斜杠的旧脚手架 PNG（本次已清理）；不影响模块代码，属既有测试跨平台路径习惯。
- **词库**：80 词自编样本，未逐词核对官方课标附录；长期出现 `no_tasks`。
- **上游 EnglishBuddy**：并发打卡竞态/DB 迁移/真实语音评测未修，仍为 FakeVendor；仅在文档与代码中保留并声明。
- **工作区**：未 git commit / 未 push；交付为本地工作区 diff + 证据文件。

## 4. 工作审视报告（本轮收尾）

**原定目标**：按批准的 M1/M2 契约实现 InkSlate 独立英语打卡模块、上游两项修复、页面渲染与 MCP 模拟证据；不接真机/云/真实用户。

**完成情况**：
- [x] 引擎/工具/页面/store/控制面适配/模拟器接入与主菜单第 13 项。
- [x] 上游 EnglishBuddy 两项修复 + 测试；Linux 宿主平台一致性修复（Q13）。
- [x] 目标测试、既有宿主回归、模拟器核心/渲染、四项审计、MCP 等价模拟全部通过并留证。
- [x] 文档/契约/证据/限制回写。
- [ ] 设备 `idf.py build`、真机烧录、真实小智云端 MCP、真实学生学习效果：未执行（`BLOCKED`，无环境/设备/授权）。

**发现的问题与修正**：

| 严重程度 | 具体问题 | 原因 | 本次修正 |
| --- | --- | --- | --- |
| 必须改正 | `speak_text`/JSON 原设计可能在 spelling/cloze quiz 泄露答案 | 初稿只定义“听音”，未按题型定义可公开字段 | 引擎/契约/实现改为字段按阶段隐藏、`speak_text` 分阶段防泄露，并以 `ENG-TOOL-08`/长循环测试断言 |
| 必须改正 | Linux 下模拟器链接不到 emoji 符号 | `extern "C"` 声明放在匿名命名空间导致名字修饰/内部链接（Windows 基线未暴露） | 将 C 链接声明移到匿名命名空间外；渲染测试可运行 |
| 应当改正 | 模拟器 capture 测试在 Linux 用反斜杠路径失败 | 测试按 Windows 路径分隔符写死 | 测试按平台选择 `/`/`\\`；sim core 318 checks 通过 |
| 应当改正 | 反馈页错误时重复显示中文释义 | 页面把“正确答案”和“释义”都无条件输出 | 词义题省略重复释义行，并复跑渲染快照通过 |
| 应当改正 | 交付证据路径前需清理模拟器测试在仓库根生成的 `.\rlcd_sim_*` 残留 | 既有测试在未设置 TEMP 的 Linux 上把反斜杠当普通字符写当前目录 | 已删除本轮生成的残留文件，工作区只保留源码/文档变更 |

**下次重点关注**：在有完整 ESP-IDF 环境时先跑 `idf.py build` 并修复设备编译问题；在有设备/自建小智服务端时按 `H-01/H-02` 做真机联调；在另行批准后评估词库扩展与真实小规模试点。
