# M1 英语打卡模型·存储·页面契约（待批准，未冻结）

> 状态：**M1 开工冻结（2026-12-28，随 Q09/Q14 用户批准）**。
> 依据：设计文档 §5–§7、§13；关联用例 `ENG-ENGINE-*`、`ENG-STORE-*`、`ENG-UI-*`。
> **本文件解除“设计未批准”的 M1 开工阻塞。**

## 1. 冻结范围

| 本节点冻结 | 不冻结（M2 前/以后） |
| --- | --- |
| 词库规模/字段、每日计划上限、题型/重试规则、阶段间隔、打卡/连续天数、状态机、序列化/预算、页面键位与阶段、store 接口 | MCP JSON 具体字段/工具描述（M2 契约）；完整课标词库；真实音频/发音评测；真实设备内存/功耗 |

## 2. 常量（拟定值，待 Q09/Q14 批准）

| 符号 | 值 | 单位/说明 |
| --- | --- | --- |
| `kWordsPerGrade` | 20 | 每个年级样本词数（3–6 共 80） |
| `kNewWordsPerDay` | 5 | 每日最多新词任务 |
| `kReviewWordsPerDay` | 3 | 每日最多到期复习任务 |
| `kMaxInitialTasks` | 8 | = 5 + 3 |
| `kIntervals` | `{1,3,7,15,30,60}` | stage 1..6 的间隔天数（stage 0 为当天学习/失败恢复态，不直接排间隔） |
| max retries per word per day | 1 | 当天最多追加一次 retry（不同题型） |
| `kStateVersion` | 1 | 序列化格式版本 |
| `kStateMaxBytes` | 3500 | 序列化文本预算（NVS 单条 <4000 字节） |

## 3. 数据与计划规则

- 词：`index, grade(3..6), word, meaning, example`；同年级内 `word`、`meaning` 唯一。**不含 IPA/`phonetic` 字段**（现有字库无 IPA 字形；不扩字体/资产）。
- 词状态：`introduced(bool), stage(0..6), due_day(day number), reps, lapses`。
- 任务：`word_index, type(meaning|cloze|spelling), is_new(bool), is_retry(bool), study_seen(bool), answer_index(-1..2), correct_index(-1..2), answered(bool), correct(bool), done(bool), first_wrong(bool)`。
- **年级作用域**：词进度按全局下标保存、跨年级保留；每日计划/到期复习/新词/进度统计均只针对当前年级。`SetGrade(grade, day)`：仅 3..6 合法；非法/same 无变化；当天未打卡则更新年级并立即重建当天会话（已 finalized 的词进度保留，未提交任务丢弃）；当天已打卡则只更新年级，保留当天 done 小结，新年级从次日首次访问生效；`SetGrade` 从不写打卡。
- 生成顺序：到期复习（当前年级且 `introduced && due_day<=today`，按 due_day, index 升序，最多 3）与新词（当前年级 `!introduced`，按 index 升序，最多 5）交错合并，新词在前；顺序：`N1,R1,N2,R2,...,余量`。
- 新词任务初始 `study` 阶段；`Advance` 后变 `quiz`（题型 `meaning`）。复习任务直接 `quiz`：`stage<=1→meaning`，`stage 2..3→cloze`，`stage>=4→spelling`。
- retry 只对“首次作答错误且该词当天无 retry”追加到队尾；类型：`meaning→cloze`、`cloze→meaning`、`spelling→meaning`。retry 再错不再追加。
- **首次答错后 retry 未完成即跨日**：首次答错不修改词进度；新词仍 `introduced=false`，复习词保持原 `stage/due_day`（`due_day<=次日` 时仍到期）。同一天重新打开仍恢复会话与 retry；跨日则按新日期重建计划：未引入新词可再次作为新词，未 finalize 复习词仍在到期队列。首次答错时的持久化必须保存 `first_wrong` 和末尾 retry，确保同日重启可恢复。
- 选项：每题 3 个唯一选项，来自当前年级；正确位置按 `(day + word_index + type_ordinal)` 哈希取模 3 确定性放置；页面不得硬编码正确项为第一个。
- **防泄露展示字段**：`EnglishTaskView` 仅承载当前阶段可公开文本。`study`/`feedback` 可用 `word/meaning/example` 完整信息；`quiz` 阶段 `meaning` 题只公开 `word`（=prompt），`cloze`/`spelling` 题的 `word/meaning/example` 必须为空，`prompt` 永远可公开（cloze 用 `____` 挖空）；`options` 在 quiz/feedback 提供。`correct_index` 仅内部/测试使用，M2 JSON 只能在 feedback 将其映射为 `answer`。`TodayTasks` 摘要仅含 `position/type/kind/status`，不含单词文本。

## 4. 调度/打卡转换表

| 当前 | 动作 | 前置 | 结果 |
| --- | --- | --- | --- |
| `study` | `Advance` | 当前任务 study | 同任务 `study_seen=true`，进入 `quiz`；不改变词状态/打卡 |
| `quiz` | `SubmitAnswer(i)` | `i∈{0,1,2}` | 记录答案；进入 `feedback`；若正确且首次：`introduced=true, stage=min(stage+1,6), reps++, due=today+interval[stage]`；若错误且无 retry：追加 retry，不推进 stage；若 retry 错误：`stage=0,lapses++,due=today+1`；若 retry 正确：`stage=max(0,stage-1),reps++,introduced=true,due=today+1` |
| `quiz` | `SubmitAnswer` 非法 | i 越界 | 返回 false；状态/打卡不变 |
| `feedback` | `Advance` | 当前任务已答 | `task.done=true`；找下一未完成任务；否则写打卡并进入 `done` |
| `feedback` | `SubmitAnswer` | — | 返回 false；不重复调度 |
| `quiz` | `Advance` | — | 返回 false；不改变状态/打卡 |
| `done` / `no_tasks` | `Advance` | — | 返回 false 或幂等无变化（M1 定义为 false，不改变状态）；M2 工具层将其映射为幂等成功快照 |
| 任意有任务态 | 新一天首次访问 | `day != session.day` | 重新生成当天计划（上文规则），保留词进度/打卡字段 |
| `done` 后同日重新 `StartOrResume` | — | `last_checkin_day==today` 且原计划已完成 | 返回 `done` 快照，不再生成新任务/不重复打卡 |

**打卡写入条件**：`Advance` 时不存在任何 `!done` 任务，且此前当天未打卡。写入：`total_days++`；`last_checkin_day==today-1 ? streak++ : streak=1`（若 `last_checkin_day==today` 则仅幂等，不递增）；`last_checkin_day=today`。

**展示 streak**：若 `last_checkin_day==today || last_checkin_day==today-1` → 已存 `streak`；否则 0。

## 5. 快照字段（C++ `EnglishSnapshot`，页面/工具共享）

`phase`（`study|quiz|feedback|done|no_tasks`）、`grade`、`day_number`、`today_checked`、`streak`、`total_days`、`current_index`（0-based；无当前任务为 `-1`）、`total_tasks`、`completed_tasks`、当前 `task`（无则空/默认）、`speak_text`（M2 格式可由工具层生成，但引擎应提供词/例句/题型/阶段原料；不含 `phonetic`）。

> 字段具体命名在实现前由 `english_model.h` 固定并同步本契约；M2 JSON 以此为基础映射。

## 6. Store 接口与持久化

```cpp
class EnglishStore {
public:
    virtual ~EnglishStore() = default;
    virtual EnglishSnapshot View(int day_number) = 0;             // 只读快照；日期变化仅在内存重建计划，不写打卡
    virtual EnglishSnapshot StartOrResume(int day_number) = 0;    // 确保当天计划并返回快照；持久化实现保存
    virtual bool SetGrade(int grade, int day_number) = 0;         // 3..6；按 §3 年级作用域执行；仅本地
    virtual bool SubmitAnswer(int option_index, int day_number) = 0;
    virtual bool Advance(int day_number) = 0;
};
```

- 真机 NVS：namespace `english`（≤15 字符），key `state`；只新增此键，不改其他 ns/key。加载失败/损坏/未知版本：记录错误日志并回退默认状态；之后首次成功变更覆盖保存。
- 序列化：纯文本、行式、版本化（`v1`），包含年级、打卡汇总、仅已引入词的词状态、当前会话/任务状态；空/完整状态往返等价；总长度预算 ≤3500 字节（80 词全部引入后测试）。
- Mock：同引擎纯内存；可 `ResetForDemo()`，其操作不写 NVS。

## 7. 页面契约

- id `"english"`，Title `"英语打卡"`；400×300 黑底白字；`Build` 可重入；`Destroy` 释放对象树/定时器/缓存并返回 true；所有服务指针判空。
- `OnEnter`：显示 root；若 `ClockProvider::IsTimeSynced()` 为 false 或取不到本地日期 → 显示时间未同步态，不调用 store；否则调用 `StartOrResume(today_day)` 并渲染。若服务为 nullptr → 显示不可用态，不崩溃。
- `OnKey`（仅当前页面消费的键；BOOT 长按/双击不消费以保留全局兜底）：
  - `study`：KEY 长按 → `Advance`（进入 quiz）；短按不消费；KEY 双击不消费。
  - `quiz`：BOOT 短按=选项 +1（环绕）；KEY 短按=选项 -1（环绕）；KEY 长按=`SubmitAnswer(selected)`；BOOT 长按/双击不消费。
  - `feedback`：KEY 长按=`Advance`；短按/KEY 双击不消费。
  - `done` / `no_tasks` / 时间未同步 / 不可用：不消费任何键（BOOT 长按仍回主菜单）。
- 渲染文本：学习卡/答题/反馈/完成分别明确显示阶段名、词/题干、选项或反馈信息；选中选项反白；完成态显示 `今日完成`、`连续 N 天`、`累计 N 天`。提示行通过 `PageChrome::SetKeySemantics` 与 `KeySemantics` 常量/`KeySemanticsBoard` 同源（语义标签与文字牌一致）。
- 轮询：`OnEnter` 启动 250ms 页面定时器（或等价）、`OnLeave` 暂停、`Destroy` 删除；签名变化才重绘；`OnRedraw` 刷新 PageChrome。不得在页面代码里加显示锁/阻塞硬件读。
- 注册顺序：真机与模拟器均在现有页面之后追加注册 `EnglishPage`；主菜单追加段顺序 = 注册序（预期在 hello、memo、webcfg 之后成为第 13 项）。

## 8. 明确不做（本契约）

- 不出厂 MCP 工具/JSON（M2）；不修改其他 App 的页面/NVS 键；不保存音频；不提供真实发音评分；不改词库外内容；不实现 FSRS 参数；不做年级/重置的 MCP 接口。

## 9. 批准项（待用户）

待 Q09–Q14 批准后填写批准日期与值；**批准设计不等于实现/验证完成**。
