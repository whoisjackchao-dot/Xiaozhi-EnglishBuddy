# 调研记录：记忆法、开源项目与目标约束

> 调研日期：2026-12-28（UTC+8）。
> 结论范围：公开文献、政策文件、GitHub 仓库元数据与 README/许可证的桌面调研，**不是**学习效果实验，也**不是**对这些项目的代码复用授权。
> 本文件服务于 `docs/superpowers/specs/2026-12-28-english-checkin-design.md`；设计选择以该设计文档的批准版本为准。

## 1. 目标人群与课程约束

| 事实 | 来源 | 对本项目的含义 |
| --- | --- | --- |
| 义务教育课程方案（2022 年版）规定小学英语起始年级一般为三年级，有条件的地区可在一至二年级开设并以听说为主。 | 教育部《义务教育课程方案（2022年版）》PDF：<http://www.moe.gov.cn/srcsite/A26/s8001/202204/W020220420582343217634.pdf>（2026-12-28 读取） | 首版聚焦 3–6 年级；低年级启蒙不作为本期范围。 |
| 教育部发布《义务教育英语课程标准（2022年版）》，含分学段目标、词汇表与听、说、读、写要求。 | 教育部通知：<http://www.moe.gov.cn/srcsite/A26/s8001/202204/t20220420_619921.html>；课标 PDF：<http://www.moe.gov.cn/srcsite/A26/s8001/202204/W020220420582349487953.pdf>（2026-12-28 读取） | 可按年级/主题分层；本期只用自编小词库做机制验证，不宣称覆盖官方词表或某套北京教材。 |
| 北京市小学教材版本存在差异（用户确认按“通用课标”而非单一教材）。 | 用户澄清（2026-12-28，Q03/Q04） | 不绑定“北京版”“人教版”等具体教材；在文档中明确“样本词库，非官方词表”。 |

**边界**：政策文件只决定内容方向，不证明本模块能提高考试成绩。

## 2. 主流记忆法证据与取舍

### 2.1 检索练习 / 练习性测试（retrieval practice / practice testing）

- **证据**：Roediger & Karpicke (2006) 的经典实验显示，学习后接受检索测试的学生在一周后的保持成绩优于重复阅读组；论文强调提取过程本身会改变记忆。来源：*Test-Enhanced Learning: Taking Memory Tests Improves Long-Term Retention*, Psychological Science, 17(3), 249–255，DOI `10.1111/j.1467-9280.2006.01693.x`；PubMed：<https://pubmed.ncbi.nlm.nih.gov/16507066/>（2026-12-28 读取摘要与公开 PDF）。
- **证据**：Dunlosky et al. (2013) 对 10 种常用学习法做效用评估，**练习性测试（practice testing）** 与 **分散练习（distributed practice）** 被评为高效用；反复阅读、划线、概括、关键词记忆术、文本想象被评为低效用。来源：*Improving Students' Learning With Effective Learning Techniques*, Psychological Science in the Public Interest, 14(1), 4–58；PubMed：<https://pubmed.ncbi.nlm.nih.gov/26173288/>；开放 PDF 镜像：<https://www.whz.de/fileadmin/lehre/hochschuldidaktik/docs/dunloskiimprovingstudentlearning.pdf>（2026-12-28 读取摘要/相关 section）。
- **采用**：每天先有简短的词卡呈现，再立即用低风险选择/语境填空题检索；不以反复阅读词表或单纯跟读作为主要学习活动。
- **不宣称**：本模块不声称复制了论文全部条件，也不声称对北京小学生已产生可测的学习增益。

### 2.2 分散练习 / 间隔重复（distributed practice / spaced repetition）

- **证据**：Cepeda et al. (2006) 的元分析覆盖 839 个效应量评估、317 个实验、184 篇文章，发现间隔长度与最终保持间隔共同影响长期保持，“最佳间隔随保持间隔变化”。来源：*Distributed Practice in Verbal Recall Tasks: A Review and Quantitative Synthesis*, Psychological Bulletin, 132(3), 354–380，DOI `10.1037/0033-2909.132.3.354`；PubMed：<https://pubmed.ncbi.nlm.nih.gov/16719566/>（2026-12-28 读取摘要）。
- **采用**：已学词按阶段安排 1、3、7、15、30、60 天间隔的复习；答错后回到更短间隔，并在当天插入一次不同题型的巩固；不按“连续打卡天数”替代记忆调度。
- **取舍**：不直接搬运 FSRS / SM-2 的训练参数。理由见 §3 与设计文档 ADR；轻量调度器更小、更确定、可单测。

### 2.3 交错练习（interleaving）与变式

- **证据**：Dunlosky et al. (2013) 给交错练习“中等效用”，证据不如练习性测试/分散练习稳定。来源同 §2.1。
- **采用**：在同一天的有限任务中轮换“词义—语境选词—拼写选择”题型，并把新词与到期复习混排；作为**可接受的变式**，不作为核心疗效论据。
- **不采用**：把不同学科强行混排；没有证据支持这种扩张。

### 2.4 反馈（corrective feedback）

- **证据**：练习性测试的收益在提供正确答案反馈时更稳定（Dunlosky et al., 2013 的 practice testing 章节；Roediger & Karpicke 的讨论也强调反馈对长期保持的作用）。来源同 §2.1。
- **采用**：每次作答立即给出对/错、正确答案、词义与例句；答错后当天追加一次不同题型的巩固，但最多一次，避免无限循环。
- **不采用**：只显示总分、不显示正确答案；用惩罚或公开排名制造焦虑。

### 2.5 自然拼读、关键词记忆术、图像记忆等

- **证据**：Dunlosky et al. (2013) 把关键词记忆术和文本想象评为低效用；自然拼读/语音意识对早期英语阅读重要，但其效果依赖系统教学与口语输入，不是本模块两周内能验证的。
- **采用**：词卡显示单词、中文释义与例句（**不显示 IPA 音标**：现有字库缺 IPA 字形，首版不扩字体），词库按主题/年级分层；把“听音”交给小智语音播报（MCP 返回 `speak_text`，并按题型防答案泄露），不在固件里伪造发音评测或语音识别。
- **不采用**：以关键词记忆术/联想故事为主；以未经授权的配音或外部音频作为词库资产。

### 2.6 工具型间隔算法：FSRS / SSP-MMC

- FSRS 把记忆拆成 difficulty / stability / retrievability，支持根据复习历史自适应调度；需要复习日志与参数优化才能发挥数据驱动优势。来源：`open-spaced-repetition/free-spaced-repetition-scheduler` README（2026-12-28 读取）、`open-spaced-repetition/ts-fsrs` README（FSRS 3–7；v6 默认 FSRS-7）。
- SSP-MMC 是面向单词记忆的随机最短路调度研究，发表于 KDD 2022，代码 MIT，数据/训练依赖较大。来源：`maimemo/SSP-MMC` README（2026-12-28 读取）。
- **决策**：首版采用“轻量间隔检索调度器（阶段 + 间隔表 + 当日再练）”，借鉴 DSR“失败会降低记忆状态”的思想，但**不是** FSRS 的简化版实现，也不使用 FSRS 权重。原因：当前没有真实学生复习日志；儿童设备只有 2 个按键；轻量算法可在纯 C++ 中做到确定、可测、低内存。等真实数据与授权到位后再评估是否升级到 FSRS。

## 3. GitHub 开源项目对比

> Star 数、许可证与最近推送时间来自 GitHub REST API（2026-12-28 查询）。许可证以仓库 `LICENSE` / API 的 SPDX 字段为准。**代码复用结论**不构成法律意见。

| 仓库 | Star / 许可证（查询日） | 与本任务相关的设计/代码 | 本项目的取舍 |
| --- | --- | --- | --- |
| `whoisjackchao-dot/Xiaozhi-EnglishBuddy` | 1 / MIT；最后推送 2026-09-06；commit `b36901c` | FastAPI 设备激活、课程包、语音评测 stub、学习事件幂等、错词本、打卡/streak；P001 设计写明“自动打卡 + 语音 MCP 工具”。后端仅约 10 个源文件且评测为 FakeVendor。 | **上游优化对象**。保留其概念；修复北京时间、(device_id, event_uuid) 作用域等可测缺陷；不直接复制 Python 代码到固件（运行时不同）。 |
| `Sheldo-G/inkslate` | 1 / MIT；最后推送 2026-12-27；commit `0abbace` | ESP32-S3 固件，LVGL 1-bit App 框架、设备端 MCP 工具、NVS 服务、模拟器与审计脚本。 | **集成目标**。按 `ui/README.md` 的 App 生命周期、PageChrome、控制面约定新增独立模块。 |
| `open-spaced-repetition/fsrs4anki` | 4177 / MIT | FSRS 的 Anki 自定义调度实现/研究资料。 | 算法思想参考；不嵌入。 |
| `open-spaced-repetition/free-spaced-repetition-scheduler` | 760 / MIT | FSRS 原理、DSR 变量、多种语言实现索引。 | 参考 DSR 概念；不移植。 |
| `open-spaced-repetition/ts-fsrs` | 933 / MIT | TypeScript FSRS 调度器（FSRS 3–7）。 | 不引入 TS 运行时；首版无复习日志，不值得为小样本上全套调度。 |
| `open-spaced-repetition/fsrs-rs` | 482 / BSD-3-Clause | Rust FSRS 调度器/优化器。 | 同上；不引入 Rust 到 ESP-IDF 构建。 |
| `maimemo/SSP-MMC` | 233 / MIT | KDD 2022 间隔调度研究，包含 C++ 策略代码与大型数据。 | 研究参考；不采用（需要训练数据、策略表与更复杂状态）。 |
| `ankitects/anki` | 33767 / **AGPL-3.0**（`LICENSE` 明示，部分 BSD-3） | 间隔重复卡片系统与调度器。 | **禁止搬码**到 MIT inkslate；仅作为产品/算法概念参考。 |
| `designfuchen/word-atlas` | 6299 / MIT | 雅思词书、插图、英美音频、FSRS 复习；MIT 应用 + CC BY 4.0 数据。 | 参考“词卡 + 音频 + 间隔复习”的产品组合；词库/音频不直接搬用（目标年龄/许可范围不同）。 |
| `VeteranXYZ/LuciaDictionary` | 118 / Apache-2.0 | 面向中文家庭的本地优先词典；每次 mission 最多 5 词，轮换听音/词义/cloze；三档熟悉度（会/不确定/忘记）；无账号、无学习历史外传。 | **最贴近的设计参考**：采用“5 个新词/天、词义/语境/拼写轮换、本地优先、低数据采集”的方向；独立实现，不复制其 Astro/JS 代码；Apache-2.0 代码如未来直接复用需保留 NOTICE。 |
| `baturyilmaz/wordpecker-app` | 2315 / MIT | 个性化词表 + Duolingo 式课程 + 互动测验。 | 参考“短课 + 即时测验”交互；不采用其 LLM 生成课程（本模块不发网络请求、不需要生成内容）。 |
| `echo-loop/Echo-Loop` | 5334 / **PolyForm Noncommercial 1.0.0** | 英语精听/跟读/盲听/复述/间隔复习 App。 | 产品思路参考（听—说—复习闭环）；**不得复制代码**到 MIT inkslate（非商业许可与 MIT 不兼容）。 |

**搜索方式**：GitHub Search API 查询了 `spaced repetition scheduler`、`FSRS`、`背单词`、`英语 学习`、`vocabulary spaced repetition english`、`vocabulary learning app` 等关键词；对噪声较大的查询只保留与任务直接相关的项目，并逐一查 `repos/{owner}/{repo}` 元数据与相关 README/LICENSE。

## 4. 从调研到设计的映射

| 设计决定 | 依据 |
| --- | --- |
| 打开模块即进入当日第一张卡（新词学习卡或到期复习题），不设“开始”空页 | 用户 Q02；减少启动层级的设计判断，不作为实证结论。 |
| 每天最多 5 个新词 + 最多 3 个到期复习词 | 参考 LuciaDictionary 的 5 词 mission；用 8 个任务封顶，配合 10–15 分钟定位；属于工程拟定值，批准后可调。 |
| 新词先学后测；复习直接测；题型含词义/语境/拼写 | Dunlosky 检索练习 + 交错变式；低风险选择适合 2 键设备。 |
| 答错 → 反馈 → 当天末尾用不同题型再练一次；不再无限循环 | 反馈 + 间隔提取；避免无限重试。 |
| 1/3/7/15/30/60 天间隔；答错缩短 | Cepeda 间距效应 + DSR 思想；不声称是 FSRS。 |
| 只有完成全部任务才自动打卡；同一天重复查询/调用幂等 | 用户 Q06/Q07；EnglishBuddy P001 的自动打卡规则；避免“空打卡”。 |
| 本地合成词库、无网络、无真实儿童数据 | 用户 Q07；LuciaDictionary 的本地优先边界；减少合规风险。 |
| 听音/跟读通过小智语音播报 `speak_text`，固件不存音频、不伪造评分 | 用户 Q05/Q06；EnglishBuddy 的 FakeVendor 评测只是 stub，不拿来冒充发音评测。 |

## 5. 明确不做（反目标）

- 不宣称提升北京小学生考试成绩或“已验证记忆效果”。
- 不使用真实学生姓名、学校、账号、语音、照片或任何未成年人可识别数据。
- 不接入外部 LLM/ASR/TTS/评测 API；不发送学习内容或答案到公网。
- 不提供 MCP 管理权限（修改年级、清空进度、批量导入词库等）。
- 不将 AGPL（Anki）或 PolyForm Noncommercial（Echo-Loop）代码带入 MIT 仓库。
- 不把“打卡天数”当作学习质量指标；打卡只是完成信号。

## 6. 待进一步确认 / 已知不足

1. 本调研不是系统综述，未逐篇核对 Dunlosky 2013 全文中的效应量；设计只引用其总体效用结论与综述性描述。
2. 没有做真实儿童可用性/学习效果实验；不能给出效果量、保持率或可接受性结论。
3. 词库为自编样本，未逐词核对《义务教育英语课程标准（2022年版）》附录词汇表；不能声称“课标词库全覆盖”。
4. 未验证小智官方/自建服务端对设备端 MCP 工具调用的具体传输与 LLM 工具选择行为；首版以软件模拟 MCP 客户端 + 设备端注册代码/构建验证为限。
