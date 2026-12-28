# 验收记录

> 更新：2026-12-28。状态：**宿主/模拟器范围已验收；真机/云端/学习效果未验收（BLOCKED）**。
> 每条状态均指向原始证据；不再只写“通过”。

## 1. 门槛判定（按批准口径）

| 门槛 | 判定标准摘要 | 结果 | 证据/说明 |
| --- | --- | --- | --- |
| `G1` | 目标测试集必需用例 0 失败（失败不剔除） | **PASS（宿主/模拟器范围）** | `test_english` 7392 checks 0 failures；`english_mcp_sim.py` 268 checks；sim render 3508 checks；上游 pytest 29 passed；`07-evidence-log.md` §2 |
| `G2` | 单日闭环：open→study→quiz→答错→反馈→retry→完成，恰好 1 次打卡 | **PASS** | `TestToolQuizFlowAndCheckin`、`TestWrongOnceThenRetryCorrect`、sim render §25；`english_mcp_transcript.jsonl` 记录含 retry 的完整闭环（`total=6`，`just_completed=true`，`streak=1,total_days=1`） |
| `G3` | 工具清单恰 5 个；非法输入不变；open 导航回调 1 次 | **PASS** | `test_english` 工具测试；`english_mcp_sim.py` `audit_sources` + 非法 answer/time_not_synced 调用；`nav_count=1` 仅在首次 open 递增 |
| `G4` | 跨日/幂等/streak 重置 | **PASS** | `TestStreakAcrossDaysGapAndIdempotency`（Day1/2/跳过 Day3/Day4 重置为 1，total_days=3）；同日 done 幂等 + 模拟器跨日 §25 |
| `G5` | 序列化往返/损坏回退/长度 ≤3500 | **PASS（宿主机口径）** | `TestSerializationRoundTripAndCorruption`、`TestAllGradesSerializeWithinBudget`；真机 NVS 写入未验证（见 G6/缺口） |
| `G6` | 四项结构审计通过；宿主回归 0 失败（或明确基线）；渲染证据 | **PASS（Linux 等价命令）** | include/contract/buildcfg/format 全 exit 0；宿主 10549 checks 0 failures；sim core 318 checks；sim render 3508 checks + 6 张 PNG；PowerShell 入口与设备构建未直接执行 |
| `G7` | 上游 EnglishBuddy 修复后 pytest 全过 | **PASS** | `29 passed, 1 warning`（基线 25 + 新增 4 用例；UTC/北京跨日 2、设备级幂等 2） |
| `G8` | 至少 4 个状态渲染快照，1-bit 两值，关键文本/反白可见 | **PASS** | `sim_render_tests_final.log` + `evidence/M1/english_screenshots/`（study/quiz/feedback/done + time_unsynced/next_day）；CPU 画面人工目检通过；WASM 重建未执行 |
| `G9` | 文档/研究来源/许可证/限制/残余风险完整 | **PASS（待用户审阅）** | `research-notes.md`、设计/契约/`docs/english-checkin.md`、`07-evidence-log.md` §3、`working_tree_diff_stat.txt` |

## 2. 真实系统门槛（H，单独列出，不计入通过）

| 项 | 状态 | 说明/解除条件 |
| --- | --- | --- |
| 设备 `idf.py build`、烧录、按键/屏幕/内存/重启 NVS（`H-01`、`ENG-STORE-03` 真机部分） | `BLOCKED` | 本机无可用完整 ESP-IDF 导出（缺 libusb、Python venv 路径不匹配）且无设备；需在完整 IDF 5.5.6 环境构建并烧录 |
| 真实小智服务端 MCP 往返与 LLM 工具选择（`H-02`） | `BLOCKED` | `english_mcp_sim.py` 是 stdio 软件模拟驱动，仅证明与固件同源的 `EnglishToolService`/JSON 语义；真实 WebSocket/MQTT 与云端行为未验证 |
| 北京小学生可用性/学习效果/10–15 分钟时长（`H-03`） | `BLOCKED` | 无伦理/监护人同意/真实数据授权；不声称学习效果；文献只作设计依据 |

## 3. 验收结论与边界

- **可以说**：英语打卡独立模块的纯逻辑、MCP 工具语义、页面渲染/按键流、本地持久化（宿主机序列化）与上游两项修复已在本地环境实现并通过测试；模拟小智可完成“打开→学习→答题→再练→完成打卡→进度”的完整闭环。
- **不可以说**：设备固件已编译/烧录通过；真实小智云端已能控制设备；真实学生使用有效或提升了成绩；NVS 真机掉电安全已保证。
- 上述未验证项已进入 `03-feasibility.md` 缺口台账（B01/B02/B04/B08 等），不得在后续会话中被当作已闭环。
- 发布（公网部署/GitHub 推送/真机刷写/真实试点）均未授权，交付状态不等于发布授权。
