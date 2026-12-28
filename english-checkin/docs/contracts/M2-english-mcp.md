# M2 小智 MCP 工具契约（待批准，未冻结；M2 开工前定稿）

> 状态：**M2 开工冻结（2026-12-28，随 Q09–Q11 批准；M1 完成后字段核对通过）**。
> 关联：设计文档 §8、Q06；用例 `ENG-MCP-*`、`ENG-TOOL-*`。

## 1. 冻结范围

| 冻结 | 不冻结（以后另行评审） |
| --- | --- |
| 5 个工具名称/参数/成功与错误语义、导航回调、时间未同步拒绝、JSON 顶层字段、无管理工具、串口等价命令 | 真实 WebSocket/MQTT 传输、真实小智服务端 LLM 提示词/工具选择、真机延迟/返回长度上限、发音/音频 |

## 2. 工具清单（唯一允许的 `self.english.*`）

| 工具 | 参数（JSON schema） | 前置 | 成功行为 | 失败 |
| --- | --- | --- | --- | --- |
| `self.english.open` | `{}` | 时间已同步 | `StartOrResume(today)`；调用导航回调（页面切到 `english`）；返回当前快照（`opened=true`） | 时间未同步/服务未绑定 → 错误 JSON；不导航、不改状态 |
| `self.english.today` | `{}` | 时间已同步 | 返回 `View(today)` 映射的今日任务/进度；不导航、不改打卡 | 时间未同步 → 错误 |
| `self.english.answer` | `{"answer": string}`（必填） | 时间已同步、phase=quiz | 解析为选项 0..2：`"1"/"2"/"3"`、`"A"/"B"/"C"`（大小写不敏感）或与 `options[i]` 完全匹配（英文大小写不敏感、中文精确）；`SubmitAnswer(i)`；返回反馈态 | `invalid_option` / `not_in_quiz` / `already_answered` / 时间未同步；**状态/打卡/导航不变** |
| `self.english.next` | `{}` | 时间已同步 | `study`→`Advance` 进小测；`feedback`→`Advance` 进下一任务或完成打卡；`done/no_tasks`→幂等返回当前快照；`quiz`→错误 | `not_ready`（quiz 态）/ 时间未同步；状态不变 |
| `self.english.progress` | `{}` | 时间已同步 | 返回进度摘要；不导航、不改状态 | 时间未同步 → 错误；服务未绑定 → 错误 |

- **禁止注册**：`self.english.set_grade`、`reset`、`clear`、`speak`、`grade` 等。
- 工具描述必须写清：中文触发语/英文关键词；`open` 会自动切页并开始/继续；若 phase=study 先调用 `next` 进小测；一次只答一题；`answer` 后先读反馈，再调用 `next`；`next` 才完成打卡；`speak_text` 用于朗读且必须遵守防泄露规则；不要跳过反馈；管理操作不支持。
- **`speak_text` 防泄露规则**（与 M1 契约一致）：study 可读完整词/释义/例句；quiz/meaning 只读英文词+问题（不读中文释义/选项）；quiz/cloze 读挖空句（目标词位置读“空格”）+问题，不读完整原句/目标词；quiz/spelling 只读中文释义+问题，不读英文词/选项；feedback 可读结果/正确答案/词/释义/完整例句；done 读完成与连续天数。测试必须断言 quiz 的 `speak_text` 不包含应保密的正确选项或目标词。
- 时间来源：注入的 `day_fn` + `synced_fn`（M2 设备端用 `DeviceClock()` 本地日期；`IsTimeSynced()==false` 或取不到合法日期 → `time_not_synced`）。
- 导航：`EnglishToolService` 注入 `open_page_fn`；设备端实现为 `Display()->NotifyUserActivity(); Router()->NavigateTo(EnglishPage::kPageId)`；`open` 成功时恰好调用一次。其他工具不调用导航。

## 3. JSON 形状（紧凑单行 UTF-8；字段顺序稳定）

### 3.1 错误

```json
{"ok":false,"error":"invalid_option","message":"答案无效：请使用 1-3、A-C 或选项原文"}
```

错误码集合：`time_not_synced`、`service_unavailable`、`not_in_quiz`、`invalid_option`、`not_ready`、`unknown_command`（串口）。错误响应不得泄露敏感/真实用户数据。

### 3.2 任务快照（`open`/`today`/`answer`/`next` 共用）

```json
{"ok":true,"page":"english","opened":true,"phase":"study|quiz|feedback|done|no_tasks","grade":3,"date":"2026-12-28","index":1,"total":5,"completed":0,"task":{"position":1,"type":"meaning","kind":"new|review|retry","word":"apple","meaning":"苹果","example":"I eat an apple every day.","prompt":"apple","options":[],"selected":-1,"answer":-1,"correct":false,"speak_text":"新词 apple，意思是苹果。例句：I eat an apple every day.","retry":false},"feedback":{"title":"","detail":""},"checkin":{"today_checked":false,"streak":0,"total_days":0,"just_completed":false},"tasks":[]}
```

- `index` 为当前任务 1 起始（无当前任务时 `0`）；`total`=任务总数（含后续追加的 retry）；`completed`=已 done 的任务数。
- `phase=study`：`task.type="meaning"`、`options=[]`、`selected/answer=-1`；`task.word/meaning/example` 完整可见；`next` 后变 quiz 并生成 3 个选项。
- `phase=quiz`：`options` 3 项；`selected=0` 初始化（页面/工具可先选中第 1 项）；`answer=-1`。**防泄露字段隐藏**：quiz 阶段 `word/meaning/example` 中对答案有提示的字段置空字符串——`meaning` 题仅 `word` 可见（=prompt）；`cloze`/`spelling` 题 `word/meaning/example` 均为空（context 只放在 `prompt` 与 `speak_text`）；`prompt` 永远是可公开题干（cloze 用 `____` 挖空）。
- `phase=feedback`：`selected` 为所选下标（0..2）；`answer` 为正确下标；`correct` 布尔；`word/meaning/example` 恢复完整；`feedback.title` 为“回答正确”/“再想一想”；`detail` 含正确选项/词义/例句/retry 提示。`phase=study/done/no_tasks` 时 `selected/answer` 为 `-1`、`correct=false`。
- `phase=done`：无当前 task 或 task 为空对象；`checkin` 含最终值；`next` 调用首次完成打卡时 `just_completed=true`，其他查询为 false。
- `phase=no_tasks`：`total=0`，无 task；不打卡。
- `today` 额外包含 `tasks` 数组：每项**仅** `{position,type,kind,status}`，`status ∈ pending|current|done`；**不含 word/meaning/example**，避免提前泄露单词；`open/answer/next` 的 `tasks` 可为空数组以控制返回长度。
- `speak_text`：由引擎/工具层按阶段和题型生成的自然语言提示（防泄露规则见上），不包含真实用户信息；JSON 中**没有 `phonetic` 字段**（现有字体无 IPA 字形，本模块不采集/显示音标）。
- 返回长度预算：单次 JSON 目标 ≤ 1400 字节（设备 MCP/LLM 文本友好；实现后测试断言）；`today` 最多 8 项，超限则精简字段但不得删 `options`/`answer`/`status` 等必需信息，需更新契约。

### 3.3 进度快照（`progress`）

```json
{"ok":true,"page":"english","grade":3,"date":"2026-12-28","today_checked":false,"streak":0,"total_days":0,"today_total":5,"today_completed":0,"learned_words":0,"mastered_words":0,"grade_words":20,"phase":"study"}
```

- `learned_words`=当前年级 `introduced=true` 词数；`mastered_words`=当前年级 `stage>=4` 词数（内部口径“已巩固”，不宣称学习效果）；`today_total/completed` 当前会话口径。

## 4. 串口命令（本地，不是 MCP）

- `english open | today | answer <值> | next | progress` → 调用与 MCP 相同处理函数（`open` 同样导航）。
- `english grade <3-6>` → 设置年级（仅本地；按 M1 契约“年级作用域”：当天未打卡立即重建会话，已打卡则新年级次日生效；跨年级进度保留）；`english`（无参）或 `english today` → 今日任务/帮助；`english reset` → 清空英语模块本地状态（仅本地调试）。
- help 增加片段；命令注册顺序放在现有域之后（保持既有 help 片段/工具顺序前缀不变）。
- `tools/list` 顺序：5 个英语工具追加在现有 MCP 工具之后（不改变既有工具顺序）。

## 5. 测试/验收要点（M2）

- 工具名称清单恰好 5 个；无管理工具；描述含必需引导。
- `open` 成功时导航回调计数 +1；时间未同步时计数 0、状态哈希不变。
- `answer` 三种解析方式（数字/字母/文本）成功；非法/非 quiz/重复提交返回错误且快照哈希不变。
- `next` 在 study/feedback/done/no_tasks/quiz 各分支正确；仅最后任务完成时 `today_checked` 由 false→true、`just_completed=true`，再次 `next/open/progress` 不改变打卡计数。
- `today`/`progress` 不改变 store 状态（除日期变化的内存计划重建外，无持久化写入）；`open`/`answer`/`next` 经 store 保存（真机）。
- 模拟脚本 `tools/english_mcp_sim.py` 使用与工具层冻结的 JSON 样例校验完整序列；明确记录“不是真实 MCP 传输”。
- H 项（真机/云端）保持 `BLOCKED`，不得以 mock 结果替代。
