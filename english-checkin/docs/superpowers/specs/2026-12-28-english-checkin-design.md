# InkSlate 英语打卡单模块设计（供批准）

- 日期：2026-12-28
- 状态：**待用户批准（设计基线）**；批准前不编写产品代码。
- 依据：用户澄清 Q01–Q08（见 `docs/01-decisions.md`）、调研记录 `docs/research-notes.md`、上游固定提交 `Xiaozhi-EnglishBuddy@b36901c` 与 `inkslate@0abbace`。
- 结论范围：本设计定义将要实现的行为与验收方式；**不是**已实现说明，也**不是**真机/学习效果证明。

## 1. 意图：为什么做、为谁做

北京市 3–6 年级小学生在 InkSlate（Waveshare ESP32-S3-RLCD-4.2，400×300 单色反射屏、双键、无触摸）上完成每日英语微任务。用户希望：

1. **打开即开始学习**：小智 AI 或主菜单打开英语模块后，直接进入第一张学习/复习卡，不出现空的“开始”页。
2. **每日微任务闭环**：新词学习 → 低风险检索小测 → 即时反馈 → 错题当天再练 → 完成打卡与进度。
3. **小智可通过 MCP 调用与控制**：`open`、查询今日任务、提交答案、继续/完成打卡、查询进度；打开工具同时把设备页面切到英语模块。
4. **先做模块、再集成**：不改造无关 App 的出现逻辑或硬件驱动；不把整个 EnglishBuddy 云端服务或家长端搬进固件。

产品核心是**学习闭环 + 可审计的控制契约**，不是增加打卡天数或刷题数量。

## 2. 目标、非目标与反目标

### 2.1 目标

- G1：InkSlate 内新增独立 App `english`（中文名“英语打卡”），从主菜单、串口、MCP 均可进入。
- G2：3–6 年级按年级隔离的自编小词库；每日最多 5 个新词 + 最多 3 个到期复习词，最多 8 个初始任务。
- G3：实现轻量间隔检索调度、词义/语境选词/拼写选择三类题型、错题当天再练一次、完成全部任务后自动打卡。
- G4：本地持久化学习进度/当日会话/连续打卡；跨日、重复调用、非法输入、损坏状态可确定处理。
- G5：5 个设备端 MCP 工具 + 等价串口命令 + 可单测的纯逻辑工具层；小智通过 MCP 能控制且能打开页面。
- G6：上游 EnglishBuddy 做有依据、有测试的缺陷修复，并记录从上游到固件的设计继承关系。
- G7：提供工程证据、文献依据与明确限制；不把局部验证冒充真机/学习效果验收。

### 2.2 非目标（本期不做）

- 真实学生数据、真实账号、监护人同意流程、公网部署、学校/教师端、家长端小程序。
- 真实语音评测（发音打分）、ASR、TTS 合成、录音、音频文件存储或在线词库。
- 与某一套北京教材（北京版/人教版/外研版等）逐单元同步；官方课标词表全覆盖。
- 使用真实小智硬件/官方云端做端到端验收；真机烧录与内存/功耗测量。
- 完整 FSRS/SM-2 参数训练、学习效果 RCT、长期留存实验。
- MCP 管理能力：修改年级、重置进度、批量编辑词库、清空数据。

### 2.3 反目标（即使技术上可行也不做）

- 用“连续打卡天数”替代真实学习；允许不答题直接打卡。
- 在固件内保存或外发未成年人可识别信息；连接任何未批准第三方 API。
- 复制 AGPL（Anki）或 PolyForm Noncommercial（Echo-Loop）代码到 MIT 仓库。
- 为凑功能而加入无法测试的“AI 自适应”宣称；把轻量调度器称为 FSRS。

## 3. 已确认的用户决策

| 编号 | 决策 | 边界 |
| --- | --- | --- |
| Q01 | 完成为“可运行集成 + 证据” | 不包含真实上线/真实学生试验 |
| Q02 | “打开功能”= 打开即开始学习 | 不改变其他 App 的打开流程 |
| Q03 | 3–6 年级通用课标、按年级分层 | 不绑定单一教材；不宣称官方词表 |
| Q04 | 每日 10–15 分钟微任务闭环 | 10–15 分钟是设计目标，不是已测时长 |
| Q05 | 小智侧用软件模拟 MCP 客户端验证 | 不包含真机/云服务端验证 |
| Q06 | MCP 控制范围：打开、获取任务、开始/继续、提交结果/完成打卡、查询进度 | 不含管理权限 |
| Q07 | 仅合成数据与本地/隔离演示 | 不接真实未成年人数据、不公网部署 |
| Q08 | 证据为工程证据 + 文献依据 | 不声称学习效果已被证明 |

## 4. 方案选择（ADR 摘要）

| 方案 | 结论 | 理由 |
| --- | --- | --- |
| A. InkSlate 固件内独立纯逻辑引擎 + 服务接口 + LVGL 页面 + 设备控制面/MCP 适配（**选定，待批准**） | 采用 | 复用现有 App 框架、PageChrome、NVS 服务、设备端 MCP 注册与模拟器；离线可用，不引入云依赖；算法小、确定、可单测。 |
| B. 在 EnglishBuddy 后端做完整学习服务，InkSlate 经 HTTP 调用 | 不采用 | 需要网络、账号/鉴权、配对、服务部署与隐私审批；当前用户只批准本地演示；范围显著扩大。EnglishBuddy 只做其现有缺陷修复。 |
| C. 直接移植 FSRS/Anki/TS 调度器 | 不采用 | 语言/运行时/内存不匹配；Anki AGPL 不能搬码；没有真实复习日志，完整 FSRS 的统计优势无法验证。 |
| D. 只做打卡记录，不承载学习内容 | 不采用 | 违背 Q04“每日微任务闭环”与检索练习设计。 |

**架构总览（拟定）**

```
主菜单/按键 ─┐
串口 english ─┼─> EnglishPage (LVGL, 400×300) ──┐
MCP self.english.* ─> 设备控制面 english_commands ─┼─> EnglishStore 接口 ─> EnglishEngine（纯 C++
                                                      │                      + 词库/调度/会话/打卡）
                                                      └─ NVS 持久化（真机） / 内存（模拟器）
小智 LLM ←─ MCP 返回 JSON（含 speak_text）─ 设备 McpServer
```

纯逻辑分层：`EnglishEngine`（不依赖 LVGL/ESP-IDF）→ `EnglishStore` 接口（服务注入）→ `EnglishToolService`（工具语义/JSON，不依赖 ESP-IDF）→ `english_page`（UI）与 `english_commands`（MCP/串口适配）。

## 5. 学习模型（拟定，待批准）

### 5.1 词库

- 自编样本词库：3、4、5、6 年级各 20 词，共 80 词；每词含 `word / meaning / example`。**不保存/不显示 IPA 音标**：现有 `font_uni16_global` 与 `alibaba_puhui_48` 字库缺 IPA 字符（如 `ə/æ/ɪ/ʃ/θ/ˈ`），新增音标字体子集超出首版范围；发音由小智朗读单词/例句，页面只呈现现有字体可显示的字符。
- 单词与例句为独立编写的短句；不使用受版权保护的教材原文或未授权音频。
- 不覆盖官方课标全部词汇；文档和界面不写“官方词表”。按年级隔离：三年级不抽取四年级词作干扰项。
- 默认年级 3；年级只能经串口 `english grade <3-6>` 或模拟器注入修改，**不提供 MCP 修改年级工具**。
- **年级作用域**：词进度按词库全局下标保存，跨年级保留（切回旧年级可恢复旧进度）。每日计划只使用**当前年级**的词（到期复习和新词都只取当前年级）。`progress` 的 `learned_words/mastered_words/grade_words` 只统计当前年级。`SetGrade(grade, today)`：
  - 非法值（非 3–6 整数）返回 false，状态不变；与当前年级相同则无变化；
  - 若当天**尚未打卡**：更新年级并立即按新年级重建当天会话（已 finalized 的词进度保留；未完成会话中的未提交任务丢弃）；
  - 若当天**已打卡**（`last_checkin_day==today`）：只更新年级，保留当天 `done` 小结与打卡字段，新年级从次日首次访问生效；
  - 切年级不清空打卡、连续天数或其他年级词进度；`SetGrade` 永远不写打卡。

### 5.2 每日计划

- 到期复习词：已引入（`introduced=true`）且 `due_day <= today`，按 `due_day` 升序、再按词库顺序，最多 **3** 个。
- 新词：当前年级内 `introduced=false`，按词库顺序，最多 **5** 个。
- 合并后按“新词、复习、新词、复习…”交错排列；余量接在后面；初始任务数 = `min(到期复习,3) + min(新词,5)`，最多 8。
- 没有任何任务时进入 `no_tasks`：不自动打卡，不伪造完成。
- 同一天内 `today` 再次读取返回同一份计划；跨日（按设备本地日历日）生成新计划。未作答的新词不标记 `introduced`，次日可再次作为新词出现；未作答的到期复习词仍到期。
- **首次答错后未完成 retry 就跨日/退出**：首次答错只记录在当天会话里，不修改词进度（新词仍 `introduced=false`；复习词仍保持原 `stage/due_day`，其 `due_day<=次日`）。同一天重新打开仍恢复该会话与 retry；若跨日，会话按新日期重建：未引入的新词可再次作为新词出现，未 finalize 的复习词仍属于到期队列。不得因未提交的 retry 把新词标为已引入或把复习词推迟。首次答错时若持久化，必须保存 `first_wrong` 与 retry 任务，以保证同日恢复；跨日重建时丢弃旧会话任务但保留词进度/打卡。

### 5.3 任务与题型

- `meaning`（词义选择）：题干为英文词，选项为 3 个中文释义（同年级干扰项）。
- `cloze`（语境选词）：题干为例句挖空，选项为 3 个英文词；选项正确词来自当前词。
- `spelling`（拼写选择）：题干为中文释义，选项为 3 个英文拼写。
- 每题 3 个唯一选项，正确答案位置按词/题型/日期确定性变化；同年级干扰项不重复正确词。
- 新词任务先 `study` 卡（词、中文释义、例句），按“继续”后进入该词的 `meaning` 小测；复习任务直接进入小测：
  - `stage <= 1` → `meaning`
  - `stage 2–3` → `cloze`
  - `stage >= 4` → `spelling`
- 答错后的当天再练任务（retry）使用与首次不同的题型：`meaning→cloze`，`cloze→meaning`，`spelling→meaning`。每个词每天最多追加一次 retry。
- 不实现 `listening` 独立题型：听音由小智朗读 MCP 返回的 `speak_text` 提供；页面本身不播放音频、不评分口语。此边界写入工具描述和文档。
- **`speak_text` 防泄露规则（按阶段/题型）**：
  - `study`：可朗读完整单词、中文释义和完整例句（此时尚未测验）。
  - `quiz/meaning`：只朗读目标英文单词 + “请选择它的中文意思”；不读正确中文释义或选项。
  - `quiz/cloze`：朗读挖空后的句子（目标词位置读作“空格”）+ 提示，如“I eat an 空格 every day. 空格处应该选哪个单词？”；**不得**朗读完整原句或目标词。
  - `quiz/spelling`：只朗读中文释义 + “请选择正确拼写”；**不得**朗读英文单词或选项。
  - `feedback`：可朗读正确/错误结果、正确选项、目标词、释义与完整例句。
  - `done`：朗读完成与连续天数，不泄露/添加额外题目。
  - retry 任务按实际题型套用上述 quiz 规则（retry 的 `meaning` 只读单词；`cloze` 挖空；`spelling` 只读中文释义）。

### 5.4 间隔调度

词状态：`introduced, stage(0..6), due_day, reps, lapses`。间隔表（天，按 stage 1..6）：`1, 3, 7, 15, 30, 60`。日期用“自 1970-01-01 起的本地日序号”整数（由设备本地时间换算），不做 UTC 跨时区换算；无有效本地时间时不开始/不修改状态。

| 事件 | 状态变化 | 下次到期 |
| --- | --- | --- |
| 新词/复习首次作答正确 | `introduced=true; stage=min(stage+1,6); reps++` | `today + interval[stage]` |
| 首次答错 | 不立即推进 stage；追加一次 retry；不打卡 | 待 retry 结果决定 |
| retry 正确 | `introduced=true; stage=max(0,stage-1); reps++` | `today + 1` |
| retry 再次答错 | `introduced=true; stage=0; lapses++` | `today + 1` |
| 无任务 | 不改变词状态/打卡 | — |

- 不是 FSRS：不计算 difficulty/stability/retrievability，不训练参数；只实现可解释的阶段式间隔 + 失败缩短 + 当日变式再练。
- 词库耗尽后可能出现 `no_tasks`；这是样本词库限制，不自动补词。

### 5.5 打卡与连续天数

- 只有在 `next` 完成最后一个尚未完成的任务时，才原子地写入当日打卡；首次写入 `total_days++`。
- 若 `last_checkin_day == today`：幂等，返回 `today_checked=true`，不增加 `streak/total_days`。
- 若 `last_checkin_day == today-1`：`streak++`；否则 `streak=1`（断签重置）。
- 展示用 `streak`：当 `last_checkin_day == today` 或 `today-1` 时显示已保存值；否则显示 0（今天打卡后从 1 开始）。
- `no_tasks` 不写入打卡；`today`/`progress` 是只读查询，不产生打卡。

### 5.6 状态机

```
当天任务存在：
  [study（仅新词）] --K长按/next--> [quiz]
  [quiz] --提交合法答案--> [feedback]
  [feedback] --K长按/next--> 下一未完成任务（study/quiz）
                        └─ 无未完成任务 --> 写入打卡 --> [done]
无任务： [no_tasks]
```

- `study`：只显示词卡；不产生答题记录；不应答查询/提交（`answer` 返回 `not_in_quiz` 且无副作用）。
- `quiz`：`answer` 合法才迁移到 `feedback`；非法/非当前态不改变状态。
- `feedback`：再次 `answer` 返回错误且不重复调度；`next` 才推进。
- `done`：再次 `next` 幂等返回完成快照；重新 `open`/进入页面显示完成小结。
- `no_tasks`：`next` 幂等返回；不产生打卡。

## 6. 持久化与并发（拟定）

- 服务接口 `EnglishStore`（在 `ui/framework/services.h`，由 `AppContext` 注入）：
  - `View(day)`（只读快照；必要时在内存中生成当天计划，但不写打卡）
  - `StartOrResume(day)`（确保当天计划并返回快照）
  - `SetGrade(grade, day)`（仅串口/模拟器，不映射为 MCP）
  - `SubmitAnswer(option_index, day)`
  - `Advance(day)`（= 页面/工具的 next）
- 真机：`NvsEnglishStore`（`ui/host/device_services.cc`）包一个 `EnglishLearningEngine`；NVS namespace `english`，key `state`；首次使用时反序列化，失败则记录日志并回到默认状态；每次成功变更后保存。文本状态长度在测试中限制 ≤ 3500 字节（低于 NVS 单条 4000 字节上限的设计预算）。
- 模拟器：`MockEnglish` 继承/包同一引擎，纯内存；可重置与注入。
- 线程：真机 `NvsEnglishStore` 用互斥锁保护引擎读写；页面只经 store 访问，250ms 轮询 + 签名比较同步 MCP/串口变更；UI 线程不持锁进行硬件读取。工具层与引擎不直接触碰 LVGL。
- 状态损坏/版本不匹配：不崩溃，回退默认状态并在设备日志记录；不发送到网络。该回退会丢失旧进度（本地数据），文档明示。

## 7. 页面设计（拟定）

- 页面 id `"english"`，标题 `"英语打卡"`；`400×300` 黑底白字；复用 `PageChrome`（反色状态栏 + 底部 5×7 键位提示）和现有字体（`font_uni16_global`、`alibaba_puhui_48`）。不新增字体/图片资产。
- 注册到真机 `ui_host.cc` 与模拟器 `sim_app.cc` 的末尾（主菜单追加顺序在 hello/memo/webcfg 之后；菜单条目从 12 变 13；网格第 2 页出现 1 项，验证可导航）。**不隐藏/移除**已有页面。
- 四个主要视图：
  1. **学习卡**：小字“新词学习 · 3年级 · 1/5”，大词（48px）、中文释义、例句（16px 自动换行）；不显示无法渲染的 IPA 音标；提示“K长按 进入测试”。
  2. **答题**：小字“词义选择 / 语境选词 / 拼写选择 · 1/5 · 新词/复习”；题干；三行选项（选中行反白）；BOOT 短按=下一选项，KEY 短按=上一选项（环绕），KEY 长按=确认。
  3. **反馈**：正确/再想一想；词、释义、例句；错误时显示所选与正确答案；答错显示“已加入今天稍后再练”；KEY 长按=继续。不显示 IPA 音标。
  4. **完成**：今日完成、连续 N 天、累计 N 天、正确题数/总题数；不再生成新题；BOOT 长按=回主菜单（全局兜底）。
  - 无任务：`今日无到期任务` + 当前连续天数/累计天数；不打卡。
  - 时间未同步：提示“时间未同步，稍后再试”，不调用引擎、不产生打卡。
- `OnEnter`：显示页面并立即调用 `StartOrResume(today)`，因此打开就是第一张卡/完成小结。`OnLeave` 隐藏，`Destroy()` 删除 root/定时器、清缓存，遵守可重入 Build。
- 页面只消费 `AppContext` 中的服务；不依赖 host/ESP-IDF 头（include 审计守门）。

**键位由阶段决定**（与现有设置/备忘页一致，使用 `KeySemantics` 单一事实源）：短按选选项，KEY 长按确认/继续，BOOT 长按回主菜单（全局兜底），BOOT 双击不做英语功能（未消费时由全局兜底处理 AI 对话）。

## 8. 设备端 MCP 与串口契约（拟定）

### 8.1 工具（名称固定）

| 工具名 | 参数 | 行为 | 成功返回核心字段 |
| --- | --- | --- | --- |
| `self.english.open` | 无 | 校验时间→`StartOrResume`→导航到 `english` 页→返回当前卡；已完成也打开并返回完成态 | `ok, page, phase, grade, index, total, completed, task, checkin, opened=true` |
| `self.english.today` | 无 | 只读返回今日任务列表与当前进度；不导航、不答题、不打卡 | `ok, phase, grade, index, total, completed, tasks[], checkin` |
| `self.english.answer` | `answer` (string，必填)：`1/2/3`、`A/B/C` 或与选项完全匹配的文本（英文大小写不敏感） | 仅 `quiz` 态接受；按选项提交并进入 `feedback`；非法输入/非 quiz 返回错误且不改变状态 | `ok, phase=feedback, correct, task, feedback, checkin` |
| `self.english.next` | 无 | `study`→进入该词小测；`feedback`→下一任务或完成并（仅此时）写打卡；`quiz` 返回错误且不变；`done/no_tasks` 幂等 | 下一卡 JSON，或 `phase=done` + `checkin.just_completed` |
| `self.english.progress` | 无 | 只读今日/连续/累计/已学/已巩固/到期词数 | `ok, grade, today_checked, streak, total_days, today_total, today_completed, learned_words, mastered_words, grade_words` |

- **不注册** `set_grade`、`reset`、`clear`、`speak` 等额外 MCP 工具；工具列表审计断言只有以上 5 个 `self.english.*`。
- 所有工具描述用中文+英文关键词写明触发语、顺序（`open`→必要时 `next`→`answer`→`next`…）、不得跳过 `next`、不得把 `speak_text` 忽略，并写明答题阶段不得读出选项/答案；一次只答一题。
- 返回文本是**紧凑 UTF-8 JSON 字符串**（MCP `text` 内容），由纯逻辑 `EnglishToolService` 生成；字段顺序稳定。错误统一为 `{"ok":false,"error":"...","message":"..."}`，不包含学生个人信息。
- 页面与工具共享同一个 store；`open` 的导航回调在设备上调用 `Display()->NotifyUserActivity()` + `Router()->NavigateTo(EnglishPage::kPageId)`；工具层本身只调用注入的回调（单测可记录）。
- 当前任务 JSON 至少含：`phase, index, total, completed, task{type, kind, word, meaning, example, prompt, options[], selected, answer, correct, speak_text}`；**不含 `phonetic`**；quiz 阶段对答案有提示的 `word/meaning/example` 字段置空（meaning 题只留 `word`=prompt；cloze/spelling 三者全空，仅 `prompt` 可公开）；feedback 后恢复完整。`selected/answer` 在反馈态才有意义，未作答时 `-1`。`today` 的 `tasks[]` 仅 `{position,type,kind,status}`，不含单词/释义/例句，避免提前泄露。`checkin{today_checked, streak, total_days, just_completed}`。`speak_text` 按 §5.3 防泄露规则生成，并在测试中断言答题阶段不包含应保密的目标词或正确选项文本。
- 时间未同步：`{"ok":false,"error":"time_not_synced",...}`，不调用 store、不导航、不打卡。
- 串口等价命令（本地控制面，不是 MCP）：`english open|today|answer <值>|next|progress` 调用同一组处理函数；`english grade <3-6>` 与 `english reset` 仅本地调试/配置用途，不注册为 MCP；`help` 增加片段。

### 8.2 模拟小智客户端验证方式

- 设备端传输（WebSocket/MQTT）不在本机复现；我们用与设备完全同源的 `EnglishToolService` 做“MCP 客户端等价调用”测试：按 `tools/list` 顺序断言工具清单、逐个调用并验证 JSON/状态/副作用。
- 另提供只依赖标准库的 Python 模拟器 `tools/english_mcp_sim.py`（或等价脚本）读取冻结的 JSON 样例并校验工具序列/期望结果，用于展示“小智会怎么调”；它**不冒充**真实 MCP 传输。
- 真机/云端的实际 `tools/list`、`tools/call`、LLM 选工具行为列为 `BLOCKED` 缺口（需设备和自建/官方服务端）。

## 9. 上游 EnglishBuddy 优化（前期来源迭代，拟定）

仅做有测试覆盖、与目标直接相关的修复；保留 MIT 许可证；不扩大为云服务重写。

1. **打卡日期用北京时间**：`services/checkin.py` 现用 `date.today()`（服务器本地时区）。引入可注入的“今天”来源，默认 `Asia/Shanghai`；测试覆盖 UTC 日期与北京时间不同的边界，确保北京时间零点后算新一天。
2. **事件幂等按设备隔离**：`LearningEvent.event_uuid` 现为全局唯一，`apply_event` 只按 `event_uuid` 查重；不同设备复用同一 UUID 会误判重复。改为 `(device_id, event_uuid)` 唯一约束 + 按两者查询；测试覆盖两台设备同 UUID 各自 accepted。
3. **不修复/不声称的部分**：发音评测仍为 FakeVendor（原生限制，不作为成果）；并发打卡竞态、数据库迁移、全词表、家长端不在本期；如保留现状，文档明示。
4. 迭代原则：先补失败测试 → 修实现 → 回归；在 EnglishBuddy 仓库保留独立提交/工作区变更，证据记录命令与结果。C++ 词库/调度器为新实现，不把 Python 代码机械翻译当“复用”。

## 10. 测试与证据计划

- T（先红后绿）：`EnglishEngine` 调度/交互/打卡/序列化、`EnglishToolService` JSON/非法输入/导航回调/权限边界、上游两项修复。
- C（契约等价）：MCP 工具服务脚本序列、JSON 字段、工具清单；模拟器/模拟器宿主的同一 store 行为；同源页面键位流与渲染快照（若 CMake/LVGL 依赖可取得）。
- D：include 审计（无硬件依赖泄漏）、contract 审计（页面注册、legacy 清零、按键单路径）、format 审计、构建源列表、许可证/隐私边界、文档引用核对。
- H（真实系统）：真机烧录、真实小智云端 MCP 往返、真实学生可用性/学习效果——**本期 `BLOCKED`/未执行**，不写成 PASS。
- 回归：现有 InkSlate 审计保持通过；现有宿主测试若在 Linux 上有环境特异失败，记录基线并提供修复或明确未覆盖，不隐瞒。当前已知基线：现有宿主测试 10549 checks 中 2 条因 64 位 `long` 与 Windows MinGW 差异失败（`volume` 超 int 输入），计划作为平台一致性小修并复测。

详细用例/追踪/证据见 `docs/06-test-matrix.md`、`docs/07-evidence-log.md`、`docs/09-acceptance.md`（批准后随实现补全）。

## 11. 里程碑（无工期承诺）

- **M0**：需求/决策/调研/设计基线（本文件待批准；不产软件）。
- **M1**：InkSlate 英语打卡竖向切片：词库+引擎+store+页面+主菜单注册+本地持久化；打开即学、完整每日闭环、打卡；上游 EnglishBuddy 两项修复及测试。
- **M2**：小智 MCP 控制与模拟证据：5 个 `self.english.*` 工具、串口等价命令、`EnglishToolService` 测试、MCP 等价演示脚本、工具边界/隐私审计、验收整理。
- M1/M2 的 MEC、DoR、演示脚本与失败场景见 `docs/05-plan.md`；批准后先完成 M1，再进入 M2。

## 12. 主要风险与限制

| 风险/限制 | 处理 |
| --- | --- |
| 无真实小智设备/云服务；LLM 是否按描述调用工具未知 | 首版限制为模拟 MCP 客户端 + 设备构建/源码审查；B 缺口明示，不用 mock 结果冒充真机。 |
| 页面 13 个菜单项破坏原 4×3 单页布局/渲染基线 | 菜单页网格本已支持按页偏移；实现后更新计数类断言与截图基线；若渲染/翻页失败，先修主菜单分页或退回“菜单隐藏、仅 MCP/串口可达”需重新设计批准，不静默破坏布局。 |
| 无 Emscripten/WASM 重新构建，或 LVGL/fonts 源缺失 | 优先取得锁定版本源并跑原生渲染测试；若无法取得，只能标 `BLOCKED`，不以宿主逻辑测试替代渲染证据。 |
| 词库仅 80 词样本，后期会出现 `no_tasks` | 明示为样本限制；不自动缩减间隔或伪造任务；后续内容扩展另立需求。 |
| 状态损坏/版本迁移可能导致本机进度丢失 | 回退默认并日志；无云端备份；文档明示。 |
| 上游既有宿主测试 Linux 平台差异 | 记录基线并提供最小平台一致性修复与复测；若修复超出批准范围，保留为已知未通过项。 |

## 13. 实现者已定的小决策（如无异议按此执行）

1. 使用 5 新词 + 3 到期复习、8 任务封顶；间隔表 1/3/7/15/30/60 天。
2. 页面/工具采用“短按选项、KEY 长按确认/继续”键位，与现有设置页/备忘页一致。
3. 只加资源在已有固件字体与 PageChrome；不引入新图片/字体/第三方库。
4. 主菜单追加第 13 项而非替换/隐藏已有页面；同步更新菜单计数与渲染测试。
5. 听音/口语跟读只由小智朗读 `speak_text`，固件不存音频、不做发音评分。
6. 上游 EnglishBuddy 只修北京时间与设备级幂等两项，不做数据库迁移/并发/真实评测。
7. 本设计中的本地调试命令 `english grade/reset` 不暴露为 MCP 工具。
8. 词库/UI/JSON 不使用 IPA 音标（现有字体缺字；不扩字体）；页面/JSON 不含 `phonetic` 字段。
9. `speak_text` 按 §5.3 的防泄露规则分阶段生成；答题阶段绝不读出正确选项或（拼写/语境题的）目标词。
10. 首次答错后 retry 未完成即跨日：词进度保持未 finalize（新词未引入、复习词仍到期），次日按进度重新生成计划；同日恢复旧会话与 retry。
11. `SetGrade` 按 §5.1 “年级作用域”执行：仅当前年级排计划/统计；跨年级进度保留；今日未打卡则立即重建会话，已打卡则新年级次日生效。

## 14. 批准请求

请用户确认：**是否批准按本设计进入 M1/M2 实现与测试**（包括第 13 节的实现者默认值），或指出需要修改的条目。未获批准前不写产品代码；批准记录将写入 `docs/01-decisions.md`，并明确“批准设计 ≠ 真机/学习效果已验证”。
