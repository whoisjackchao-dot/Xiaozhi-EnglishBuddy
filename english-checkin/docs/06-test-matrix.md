# 测试用例规格与追踪矩阵

> 更新：2026-12-28。状态：**已执行并回填（宿主/模拟器范围）**。
> 下表保留初始设计文字；执行结果见本节摘要与 `07-evidence-log.md`。真机/云端/学习效果与设备 NVS 构建项仍为 `BLOCKED`，不混入通过数。

## 0. 执行结果摘要（2026-12-28）

| 范围 | 用例组 | 状态 | 证据 |
| --- | --- | --- | --- |
| 引擎/调度/打卡/序列化 | `ENG-ENGINE-01..14` | `PASS`（宿主） | `test_english` 7392 checks 0 failures（`evidence/M1/english_final_test.log`） |
| 工具语义/防泄露/导航 | `ENG-TOOL-01..08` | `PASS`（宿主，含 MCP 等价模拟） | `test_english` + `english_mcp_sim.py` 268 checks 0 failures（`evidence/M2/`） |
| 页面/键位/渲染 | `ENG-UI-01..09` | `PASS`（模拟器原生渲染） | `rlcd_sim_tests` 3508 checks 0 failures；6 张快照 `evidence/M1/english_screenshots/` |
| 存储 | `ENG-STORE-01..02`；`03` 仅 C++ 序列化/源码 | `PASS`（宿主）；**设备 NVS 未验证** | 序列化/损坏回退在 `test_english`；NVS 实机写入 `BLOCKED`（B01/B08） |
| 上游 EnglishBuddy | `UPG-01..04` | `PASS`（pytest） | `29 passed`（`evidence/M1/englishbuddy_final.log`） |
| 回归/审计 | `REG-01..04` | `PASS`（Linux 等价命令） | 四项审计 exit 0；宿主 10549 checks 0 failures；sim core 318 checks 0 failures |
| 真机/云端/学习效果 | `H-01..03` | `BLOCKED` | 无设备/服务端/伦理授权；未执行 |

> 环境说明：本机无可用 `pwsh`/完整 ESP-IDF 导出，使用等价 Linux 命令执行；`idf.py build` 未运行，**未验证设备端 `english_commands.cc` 编译与真机运行**。宿主/模拟器结果不可冒充设备验收。

## 1. 执行规则

- `G` 为前提，`W` 为动作，`T` 为**可观察断言**；不是用替身自行返回预期值。
- 层级：`T`=测试先行逻辑｜`C`=契约/集成｜`H`=真实系统/设备/人工｜`D`=文档/配置/资源审查。可叠层（如 `T+C`）。
- 仅 `T` 类先写断言并观察真实失败；`C`/`H`/`D` 不伪造 RED。
- 未执行只有 `NOT_RUN` / `BLOCKED`；`BLOCKED ≠ PASS`。不得批量勾 PASS。
- 参数化用例逐参数报告。执行记录追加到 `07-evidence-log.md` 或 `docs/evidence/<M>/`。

## 2. 用例

### 2.1 引擎与调度（`ENG-ENGINE`，T）

| ID | 层级 | G / W | T：可观察断言 |
| --- | --- | --- | --- |
| `ENG-ENGINE-01` | T | G 新引擎/固定日期，年级 3；W `StartOrResume(day)` | T：返回 5 个新词任务（无复习），任务词均来自 3 年级且互不重复；phase=study；无选项；`today_checked=false`、`streak=0`、`total_days=0`。 |
| `ENG-ENGINE-02` | T | G 新词任务；W `Advance` 进入小测→`SubmitAnswer(正确)` | T：`study`→`quiz`（3 个唯一选项）；答题后 phase=feedback、correct=true；该词 `introduced=true,stage=1,due=day+1,reps=1`；`next` 后下一任务；此词不再出现在当天任务中。 |
| `ENG-ENGINE-03` | T | G 新词任务；W 首次答错→`next`→走完其余任务→retry 正确 | T：首次答错后 phase=feedback、correct=false、feedback 含正确答案；不写打卡；当天任务总数 +1 且 retry 在末尾、题型不同于首次；retry 正确后 stage=0、due=day+1、introduced=true、lapses 不变；全部完成后才写入一次打卡。 |
| `ENG-ENGINE-04` | T | G 同 03；W retry 再次答错→`next` | T：stage=0、lapses=1、due=day+1；不再追加 retry；完成所有任务后仍只写一次打卡（task.done 全部为真）。 |
| `ENG-ENGINE-05` | T | G 固定时钟推进 day、day+1、day+2；W 完成每日计划并查询次日计划 | T：day2/day3 的到期复习词只取 `introduced && due<=today` 的前 3 个；新词最多 5 个且不重复已引入词；交错顺序符合契约；跨日未完成的新词仍可作为新词；3 年级计划不含 4 年级词。 |
| `ENG-ENGINE-06` | T | G 连续两天完成、然后跳过一天、再完成；W 每次查询快照 | T：第 1 天 `streak=1,total=1`；第 2 天 `streak=2,total=2`；第 3 天未完成时展示 `streak=0`；第 4 天完成后 `streak=1,total=3`；同一天重复完成/重复查询不增加 `streak/total_days`。 |
| `ENG-ENGINE-07` | T | G 完成任务后序列化→新引擎反序列化；W `View/StartOrResume` 同日及次日 | T：年级、进度、打卡、当日任务顺序与状态一致；同日已完成保持 done；次日生成新计划。 |
| `ENG-ENGINE-08` | T | G 空/截断/未知版本/非法数字状态串；W 反序列化 | T：返回失败或回退默认状态，不崩溃、不产生打卡；随后 `StartOrResume` 正常工作。 |
| `ENG-ENGINE-09` | T | G quiz 态；W `SubmitAnswer(-1)`、`SubmitAnswer(3)`；`study`/`feedback/done` 下 `SubmitAnswer`；quiz 态下 `Advance` | T：全部返回 false；快照（含任务状态/打卡/到期）在调用前后完全相同；无新任务/无打卡。 |
| `ENG-ENGINE-10` | T | G 3/4/5/6 年级；W `SetGrade` 后开始；W 非法年级；W 切级后切回 | T：每个年级计划只含对应年级词；跨年级进度保留、切回可恢复；非法值（2/7/非数字）返回 false，状态不变；切级不写打卡。 |
| `ENG-ENGINE-11` | T | G 80 词全部引入；W 序列化 | T：文本版本 `v1`、可往返，长度 ≤3500 字节；不写其他 NVS key。 |
| `ENG-ENGINE-12` | T | G 所有词均已引入且无到期；W 访问某日 | T：phase=no_tasks、total=0；不写打卡、不伪造完成、streak/total 不变。 |
| `ENG-ENGINE-13` | T | G 新词/到期复习首次答错后不完成 retry；W 同日重新打开；W 跨日重新打开 | T：首次答错后新词仍 `introduced=false`、复习词 `stage/due_day` 不变；同日重新打开仍恢复原任务与末尾 retry；跨日后新词仍可作为新词、未 finalize 的复习词仍到期；无提前打卡、无把词错误推迟。 |
| `ENG-ENGINE-14` | T | G 今天未打卡时切年级；G 今天已打卡时切年级；W `SetGrade` + `StartOrResume` | T：未打卡切级立即重建当天会话（已 finalized 进度保留），旧年级未提交任务丢弃；已打卡切级保留当天 done 与打卡字段，新年级次日生效；两种情形 `streak/total_days` 不变；进度统计只算当前年级。 |

### 2.2 工具语义（`ENG-TOOL`，T/C）

| ID | 层级 | G / W | T：可观察断言 |
| --- | --- | --- | --- |
| `ENG-TOOL-01` | T | G 固定 `day_fn`、已同步、注入记录型 `open_page_fn` 的工具服务；W `Open` | T：返回 `ok=true` 且 `opened=true`；`open_page_fn` 恰好调用 1 次；store 当前 phase 与 JSON 一致；无打卡（未完成时）。 |
| `ENG-TOOL-02` | T | G 时间未同步/日期无效；W 调 `Open/Today/Answer/Next/Progress` | T：全部 `ok=false,error=time_not_synced`；store 快照哈希不变；`open_page_fn` 调用 0 次；无持久化写入。 |
| `ENG-TOOL-03` | T | G quiz 态；W `Answer("1")`、`Answer("B")`、`Answer(选项原文/大小写变体)` | T：三种解析均正确映射到选项下标并进入 feedback；结果与直接 `SubmitAnswer(i)` 等价；重复提交同一题返回错误且快照不变。 |
| `ENG-TOOL-04` | T | G study/feedback/done/no_tasks 或非法文本；W `Answer` | T：分别返回 `not_in_quiz`/`not_in_quiz`/`not_in_quiz`/`not_in_quiz` 或 `invalid_option`；快照/打卡/导航不变。 |
| `ENG-TOOL-05` | T | G study→quiz→answer→…→done；W 逐步 `Next` 并在 done/no_tasks/quiz 调用 | T：study 的 `Next` 变 quiz；feedback 的 `Next` 前进；仅最后完成时 `checkin.just_completed=true` 且 `today_checked=true`；done/no_tasks 再 `Next` 幂等 `ok=true`；quiz 的 `Next` 返回 `not_ready` 且快照不变。 |
| `ENG-TOOL-06` | T/C | G 完整工具序列（含一次答错/retry/完成）；W 调用 `Open`→必要时 `Next`→…→`Progress` | T：JSON 为单行紧凑文本且字段齐全；进度摘要与 store 一致；`Today`/`Progress` 不导航、不打卡；输出不含姓名/学校/麦克风/网络字段；单次返回 ≤1400 字节（若超限记录并修订契约）。 |
| `ENG-TOOL-07` | D | G 工具注册源（M2 实现后） | T/D：仅注册 `self.english.open/today/answer/next/progress` 5 个；不存在 `set_grade/reset/clear` 等 `self.english.*` 工具；串口 `grade/reset` 未映射为 MCP。 |
| `ENG-TOOL-08` | T | G 各阶段/题型快照；W 检查 `speak_text` | T：study 可含单词/例句；quiz/meaning 只含目标词+问题、不含正确中文释义或选项；quiz/cloze 不含完整目标词/完整原句、空位读作“空格”；quiz/spelling 不含英文目标词或选项；feedback 含正确答案/词/释义/完整例句；任意 JSON 不含 `phonetic` 字段。 |

### 2.3 页面/键位流（`ENG-UI`，T 纯逻辑 + C 渲染）

| ID | 层级 | G / W | T：可观察断言 |
| --- | --- | --- | --- |
| `ENG-UI-01` | T | G 有 `EnglishPage` 的纯逻辑键位可测接缝（M1 实现时确定）或渲染宿主；W 进入页面 | T：`OnEnter` 后处于 study（新词）或 quiz（复习）；不出现空白/开始页；不答题时无打卡。 |
| `ENG-UI-02` | T/C | G study；W KEY 长按 | T：进入同词 quiz；选项 3 个；无打卡。 |
| `ENG-UI-03` | T/C | G quiz；W BOOT 短按、KEY 短按多次 | T：选中项环绕变化，反白行跟随；未确认前无答题记录/无打卡。 |
| `ENG-UI-04` | T/C | G quiz 正确/错误；W KEY 长按 | T：进入 feedback；显示正确/错误、正确选项和例句；错误时提示当天稍后再练；打卡仍为 false（未全部完成时）。 |
| `ENG-UI-05` | T/C | G feedback；W KEY 长按至下一任务 | T：进入下一 study/quiz 或 done；仅在无未完成任务时写打卡；done 显示“今日完成/连续 N 天/累计 N 天”。 |
| `ENG-UI-06` | T/C | G done；W 再次 KEY 长按/BOOT 长按/重新进入 | T：KEY 长按不产生新题/不重复打卡；BOOT 长按回归主菜单（不消费）；重新进入仍为完成态。 |
| `ENG-UI-07` | REND | G 渲染环境与四个脚本状态；W 生成快照 | T/C：每张快照非空、尺寸 400×300、仅 0/255 两值；学习/答题/反馈/完成关键文本存在；选中反白区域存在；无越界/崩溃。无法构建则 `BLOCKED`。 |
| `ENG-UI-08` | D/T | G 页面/模拟器注册；W 构建/审计 | T/D：真机与模拟器均注册 `english`；主菜单可选中进入（13 项），原 12 项顺序不变；include/contract/format 审计通过。 |
| `ENG-UI-09` | T | G 时间未同步/服务为空；W 进入页面/按键 | T：显示错误/不可用态；不调用 store、不崩溃、不打卡。 |

### 2.4 Store 与持久化（`ENG-STORE`，T+C）

| ID | 层级 | G / W | T：可观察断言 |
| --- | --- | --- | --- |
| `ENG-STORE-01` | T/C | G 内存存储实现与序列化；W 操作后重建 | T：`View`/`StartOrResume` 同步当前状态；`SubmitAnswer/Advance/SetGrade` 写回；重建后状态一致。 |
| `ENG-STORE-02` | T/C | G 损坏状态串注入；W 首次读取 | T：不崩溃；日志记录；回退默认；无打卡。 |
| `ENG-STORE-03` | C | G 真机 NVS 命名空间/键（若构建验证可用） | T：仅写 `english/state`；长度预算满足；其他 App NVS key 不受影响（源码审计 + 序列化测试）。 |

### 2.5 上游修复（`UPG`，T）

| ID | 层级 | G / W | T：可观察断言 |
| --- | --- | --- | --- |
| `UPG-01` | T | G 注入“今天”为北京时间 2026-12-31 00:30（UTC 仍为 12-30 16:30）；W 打卡/查询 | T：记为北京时间当天；跨 UTC 日期不导致提前/延后一天；连续天数按北京自然日计算。 |
| `UPG-02` | T | G 注入固定日期；W 同一设备同日打卡两次 | T：第一次 `already=false`，第二次 `already=true`，`streak/total` 不增加。 |
| `UPG-03` | T | G 两台设备；W 用相同 `event_uuid` 分别上报一个事件 | T：两台设备各自 `accepted=1`；同一设备重复 UUID `duplicates=1`；错词本/概要各自隔离。 |
| `UPG-04` | T | G 基线功能；W `pytest -q` 全量 | T：0 failed（含新增用例）；FakeVendor 限制仍在文档中声明。 |

### 2.6 回归与审计（`REG`/`AUD`，D/T）

| ID | 层级 | G / W | T：可观察断言 |
| --- | --- | --- | --- |
| `REG-01` | D/T | G 修改后运行 include/contract/buildcfg/format 审计 | T/D：四项退出 0；新增纯逻辑文件无 LVGL/ESP 依赖；contract 要求页面注册完整。 |
| `REG-02` | T | G 修改后运行 InkSlate 全量宿主测试 | T：若 Q13 执行则 0 failures；否则新增用例 0 failures，原 2 条已记录基线失败不计入新增回归。 |
| `REG-03` | D | G 代码/许可证/隐私静态检查 | T/D：无 AGPL/PolyForm 代码/资产；无网络调用；无真实用户数据字段；无新增 MCP 管理工具。 |
| `REG-04` | D | G 文档核对 | T/D：设计/需求/契约/测试/证据/交付文档一致；未验证项（真机/云端/学习效果）均明示。 |

### 2.7 真机 / 云端 / 学习效果（H，不在本期通过范围）

| ID | 层级 | 内容 | 状态 |
| --- | --- | --- | --- |
| `H-01` | H | 真机烧录、按键、屏幕、内存、重启 NVS | 未开始；`BLOCKED`（无设备） |
| `H-02` | H | 真实小智服务端 `tools/list`/`tools/call` + 页面变化 | 未开始；`BLOCKED`（无服务端/配对） |
| `H-03` | H | 真实北京小学生可用性/学习效果/时长 | 未开始；`BLOCKED`（无伦理/数据授权） |

## 3. 错误变异敏感性（示例）

| 用例 | 错误变异 | 期望 |
| --- | --- | --- |
| `ENG-ENGINE-03` | 去掉“未完成任务不写打卡”的判断 | 测试必须失败（打卡提前写入） |
| `ENG-ENGINE-09` | 去掉选项范围校验 | 必须在非法选项断言失败 |
| `ENG-TOOL-02` | 去掉时间同步检查 | 必须出现打卡/导航副作用并被捕获 |
| `ENG-TOOL-03` | 去掉大小写不敏感/文本匹配 | 文本答案用例必须失败 |
| `ENG-ENGINE-06` | 把连续天数改成累计天数 | 跳一天后的 streak 断言必须失败 |
| `UPG-03` | 恢复全局 event_uuid 唯一/只按 UUID 查重 | 双设备同 UUID 用例必须失败 |

## 4. 追踪矩阵

| 需求 | 对应测试 ID | 节点 |
| --- | --- | --- |
| `R01` | `ENG-UI-08`, `REG-01`, `ENG-TOOL-07` | M1, M2 |
| `R02` | `ENG-UI-01`, `ENG-TOOL-01` | M1, M2 |
| `R03` | `ENG-ENGINE-05`, `ENG-ENGINE-10`, `ENG-ENGINE-14` | M1 |
| `R04` | `ENG-ENGINE-01..04`, `ENG-UI-01..05` | M1 |
| `R05` | `ENG-ENGINE-02..05`, `ENG-ENGINE-13`, `ENG-TOOL-06` | M1, M2 |
| `R06` | `ENG-ENGINE-03..06`, `ENG-UI-04..06`, `ENG-TOOL-05` | M1, M2 |
| `R07` | `ENG-ENGINE-07/08/11`, `ENG-STORE-01..03` | M1 |
| `R08` | `ENG-TOOL-01..07`, `ENG-MCP`（见 M2 契约） | M2 |
| `R09` | `ENG-UI-01..09`, `REG-01` | M1 |
| `R10` | `ENG-TOOL-02/06`, `REG-03` | M1, M2 |
| `R11` | `ENG-TOOL-06`, `ENG-TOOL-08`, `REG-03` | M2 |
| `R12` | `REG-04`, `H-01..03`（未验证说明） | M1, M2 |
| `R13` | `REG-03` | M1, M2 |

## 5. 执行记录

执行时每条记录填写：用例 ID/参数 · 需求/契约版本 · 层级 · 环境/固件/依赖版本 · fixture/命令 · 预期 · 实际结果 · 状态（`NOT_RUN`/`BLOCKED`/`FAIL`/`PASS`/`NOT_APPLICABLE_APPROVED`）· 证据路径/哈希 · 执行者/时间 · 未决 Q · 清理确认。详细执行追加到 `07-evidence-log.md` 与 `docs/evidence/<M>/`。

## 6. 自动化裁决者纪律

- 评分器自身必须有先失败的黄金测试；不得用 LLM 自评作为唯一裁判。
- 归一化不得吞掉实质差异；参考/期望值运行前冻结，不得看到输出后改参考。
- 删除失败测试/放宽断言以变绿一律禁止；环境问题（缺依赖/缺工具）记 `BLOCKED`，不伪造成业务 RED/PASS。
