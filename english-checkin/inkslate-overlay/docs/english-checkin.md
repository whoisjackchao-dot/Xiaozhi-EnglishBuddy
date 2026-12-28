# 英语打卡 App（M1/M2）

> 范围：3–6 年级英语每日微任务打卡独立模块；小智 AI 可经设备端 MCP 调用/控制。
> 状态：源码与宿主/模拟器测试已实现；**真机烧录、真实小智服务端 MCP 往返、真实学生试用未执行**。
> 本模块为纯本地、合成词库原型：不联网、不存音频、不做发音评分、不采集真实未成年人数据。

## 1. 功能

- 主菜单新增第 13 项 **英语打卡**（页面 id `english`），BOOT 长按回主菜单走全局兜底。
- **打开即开始学习**：进入页面即 `StartOrResume(today)`，直接显示新词学习卡 / 复习题 / 完成小结；没有空“开始”页。
- 自编样本词库：3–6 年级各 20 词（共 80 词，`word/meaning/example`；不使用 IPA 音标）。
- 每天最多 **5 个新词 + 3 个到期复习词**（最多 8 个初始任务），按新词/复习交错排列。
- 新词先看学习卡，再进入 `meaning` 词义选择；复习按 stage 出 `meaning / cloze / spelling`（词义 / 语境选词 / 拼写选择）。
- 答题即时反馈；首次答错后当天末尾追加一次**不同题型**的再练（每词每天最多一次），不无限重试。
- 间隔调度：`1 / 3 / 7 / 15 / 30 / 60` 天（stage 1..6）；答错缩短间隔；不是完整 FSRS。
- 完成当日全部任务后自动打卡；同一天重复完成/查询幂等；连续自然日 `streak`，缺卡后重置。
- 设备时钟未同步时显示“时间未同步”，不读写进度/不打卡。

## 2. 目录与架构

| 文件 | 职责 |
| --- | --- |
| `ui/apps/english_model.h/.cc` | 纯逻辑引擎 `EnglishLearningEngine` + `EnglishStore` 接口：词库、日计划、题型/选项、调度、打卡、序列化 |
| `ui/apps/english_tools.h/.cc` | 纯逻辑 `EnglishToolService`：5 个 MCP 工具语义、JSON 输出、防泄露 `speak_text`、串口命令解析 |
| `ui/apps/english_page.h/.cc` | LVGL 400×300 页面（学习/答题/反馈/完成/无任务/时间未同步；PageChrome；250ms 轮询） |
| `ui/host/control/english_commands.h/.cc` | 设备端薄适配：注册 5 个 `self.english.*` MCP 工具 + 串口 `english` 命令 |
| `ui/host/device_services.cc` | `NvsEnglishStore`：`EnglishStore` 的真机 NVS 实现（ns `english` key `state`，互斥锁） |
| `ui/tests/test_english.cc` | 纯逻辑/MCP 语义目标测试（独立可执行，无需 LVGL） |
| `ui/tests/english_mcp_sim.cc` | 无真机时的 MCP 控制语义模拟驱动（与固件共用 model/tools） |
| `sim/core/mock_services.h` | `MockEnglish`（内存引擎）+ `MockServices::english` |
| `sim/tests/test_sim_render.cc` §25 | 页面渲染/按键/打卡/跨日/时间未同步快照断言（6 张 PNG） |

数据流：页面与工具层共享同一个 `EnglishStore`；真机 NVS 持久化状态串（`v1`，预算 ≤3500 字节）。页面从 `AppContext::english` 取服务；`EnglishPage` 的 `OnEnter` 负责“打开即学”。

## 3. MCP 工具（仅 5 个）

| 工具 | 参数 | 行为 |
| --- | --- | --- |
| `self.english.open` | 无 | 开始/继续今日会话并切到 `english` 页面（时间未同步时拒绝且不导航） |
| `self.english.today` | 无 | 只读今日任务/进度（`tasks[]` 仅 position/type/kind/status，不含单词） |
| `self.english.answer` | `answer` 字符串：`1-3` / `A-C` / 选项原文 | 仅 `quiz` 态有效；进入 `feedback`；非法/非 quiz/重复提交不改状态 |
| `self.english.next` | 无 | `study`→小测；`feedback`→下一题/最后完成打卡；`quiz`→`not_ready`；`done/no_tasks` 幂等 |
| `self.english.progress` | 无 | 只读今日/连续/累计/已学/已巩固/词数 |

返回为紧凑单行 JSON 字符串（MCP `text` 内容）。阶段/题型规则：

- `study`：`speak_text` 可读完整单词、释义、例句。
- `quiz/meaning`：只读单词 + 请选择中文意思（不读释义/选项）。
- `quiz/cloze`：读挖空句（目标词位置读“空格”），不读完整原句/目标词。
- `quiz/spelling`：只读中文释义 + 请选择拼写（不读英文词/选项）。
- `feedback`：可读结果、正确答案、释义、完整例句。
- `today` 与 quiz 阶段的 JSON 对可能泄露答案的字段置空；`answer` 字段仅在 `feedback` 后给出。

**不注册** `set_grade` / `reset` / `clear` 等管理类 MCP 工具。`open` 成功时恰好调用一次导航回调。

### 串口（本地，不是 MCP）

- `english open | today | answer <值> | next | progress`
- `english grade <3-6>`：本地设置年级（当天未打卡立即重建会话；当天已打卡则次日生效；跨年级进度保留）
- `english reset`：本地调试清空英语模块状态（不暴露为 MCP）

MCP 返回示例（节选真实格式；完整样例见工程证据 transcript）：

```json
{"ok":true,"page":"english","opened":true,"phase":"study","grade":3,"date":"2026-12-28","index":1,"total":5,"completed":0,"task":{"position":1,"type":"meaning","kind":"new","word":"apple","meaning":"苹果","example":"I eat an apple every day.","prompt":"apple","options":[],"selected":-1,"answer":-1,"correct":false,"speak_text":"新词 apple，意思是苹果。例句：I eat an apple every day.","retry":false},"feedback":{"title":"","detail":""},"checkin":{"today_checked":false,"streak":0,"total_days":0,"just_completed":false},"tasks":[]}
```

## 4. 页面与键位

- 状态栏中区“英语打卡”；底部 5×7 提示行与 `KeySemanticsBoard` 同源。
- 学习卡：`B/K` 无动作；**KEY 长按** 进入该词小测。
- 答题：**BOOT 短按**下一选项 / **KEY 短按**上一选项（环绕）；**KEY 长按**提交当前选项。
- 反馈：**KEY 长按**继续；最后一条反馈后继续会完成打卡并显示完成小结。
- 完成/无任务/时间未同步：不消费按键；BOOT 长按按全局兜底回主菜单。
- 不显示 IPA 音标（现有 `font_uni16_global` / `alibaba_puhui_48` 字库无 IPA 字形；不新增字体资产）。
- 页面 `Destroy()` 释放对象树/定时器/文本缓存，支持重建；不持显示锁、不做阻塞硬件读。

## 5. 构建与测试（Linux 等价命令）

依赖：`g++`（C++17）；渲染测试需 LVGL 9.4 + xiaozhi-fonts 1.6.0（`managed_components/`，可用 `idf.py` 或手动放置）与 CMake/Ninja。

```bash
# 纯逻辑 + MCP 语义目标测试（无需 LVGL）
g++ -std=c++17 -Wall -Wextra -Werror -I main/boards/waveshare-s3-rlcd-4.2 \
  main/boards/waveshare-s3-rlcd-4.2/ui/apps/english_model.cc \
  main/boards/waveshare-s3-rlcd-4.2/ui/apps/english_tools.cc \
  main/boards/waveshare-s3-rlcd-4.2/ui/tests/test_english.cc -o /tmp/rlcd_english_test
/tmp/rlcd_english_test

# 渲染快照测试（原生，需 CMake/Ninja + 依赖源）
cmake -S main/boards/waveshare-s3-rlcd-4.2/sim -B main/boards/waveshare-s3-rlcd-4.2/sim/build/native \
  -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build main/boards/waveshare-s3-rlcd-4.2/sim/build/native --target rlcd_sim_tests
RLCD_ENGLISH_SHOT_DIR=/tmp/english_shots \
  ./main/boards/waveshare-s3-rlcd-4.2/sim/build/native/rlcd_sim_tests

# 审计
python3 main/boards/waveshare-s3-rlcd-4.2/ui/tests/audit_includes.py
python3 main/boards/waveshare-s3-rlcd-4.2/ui/tests/audit_contract.py
python3 main/boards/waveshare-s3-rlcd-4.2/ui/tests/audit_format.py
```

Windows/PowerShell 入口已更新：`ui/tests/run_tests.ps1` 会追加编译运行 `test_english.cc`；`scripts/check_all.ps1` 通过它和模拟器测试覆盖本模块。

本地证据（2026-12-28）：`test_english` 7392 checks 0 failures；sim core 318 checks 0 failures；sim render 3508 checks 0 failures；四项审计通过；上游 EnglishBuddy pytest 29 passed。**设备构建（`idf.py build`）与真机/真实 MCP 通联因环境无可用 IDF 导出/无设备未执行**，不应把上述宿主/模拟器证据当作设备验收。

## 6. 明确限制

- 仅样本词库（80 词），未逐词核对官方课标附录；长期使用会出现 `no_tasks`（不伪造打卡）。
- 不是 FSRS；无真实学生复习日志/参数训练。
- 不含听写/发音评测/录音/音频资产；“听音”由小智朗读 `speak_text` 提供。
- 不接真实小智服务端；`EnglishToolService` 测试和 `english_mcp_sim` 只证明同源工具语义与 JSON，不证明真实 WebSocket/MQTT 传输或云端 LLM 选工具行为。
- 状态损坏时回退默认并记录日志（本机进度丢失，无云备份）。
- 不提供 MCP 管理工具；`grade/reset` 只经本地串口/调试使用。
