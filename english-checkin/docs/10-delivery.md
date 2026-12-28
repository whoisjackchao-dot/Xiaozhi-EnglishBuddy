# 交付清单与完成定义

> 更新：2026-12-28。状态：**本地工作区交付（宿主/模拟器验证）；非设备/云端/真实用户发布**。
> 两种“完成”分开：文档交付完成（可审阅）≠ 产品完整交付（真机真实使用并满足批准需求）。

## 1. 交付物

| 交付物 | 位置 | 状态/判据 | 备注 |
| --- | --- | --- | --- |
| Dayu 文档集 | `docs/`（本工程） | 已回写决策/契约/测试/证据/验收/限制 | 设计已批准（Q09–Q14） |
| 调研记录（记忆法/课标/GitHub OSS/许可证） | `docs/research-notes.md` | 已交付 | 标明非系统综述、非学习效果实证 |
| InkSlate 英语模块源码 | `repos/inkslate/main/boards/waveshare-s3-rlcd-4.2/ui/apps/english_*`、`ui/host/control/english_commands.*`、`ui/host/device_services.*`、`ui/host/ui_host.cc`、`sim/...` | 已实现并接入菜单/模拟器 | 设备 NVS/命令适配未设备编译（BLOCKED） |
| InkSlate 模块说明 | `repos/inkslate/docs/english-checkin.md`（README 已加入口） | 已交付 | 含 MCP/串口契约、键位、测试命令、限制 |
| 上游 EnglishBuddy 修复与测试 | `repos/Xiaozhi-EnglishBuddy/backend/`（models/checkin/learning/测试/CONTRACT） | 已实现；pytest 29 passed | 仅两项有测试的修复 + 文档；未 commit/push |
| MCP 等价演示驱动/客户端/transcript | `repos/inkslate/.../ui/tests/english_mcp_sim.cc`、`tools/english_mcp_sim.py`、`docs/evidence/M2/english_mcp_transcript.jsonl` | 已运行 PASS（268 checks） | 明确为软件模拟，不是真实传输 |
| 证据清单/原始日志/截图 | `docs/evidence/M0/`、`M1/`、`M2/`、`07-evidence-log.md` | 已交付 | 含 RED/GREEN、失败日志、最终日志、6 张渲染 PNG、diff 统计 |
| 验收记录/剩余风险 | `09-acceptance.md`、`07-evidence-log.md` §3 | 已回填 | H-01..03 仍 BLOCKED |

## 2. 完成定义（DoD）核对

- [x] 用户已批准 Q09–Q14，批准边界有记录（见 `01-decisions.md`）。
- [x] M1/M2 在宿主/模拟器范围按出口判据完成；`G1–G9` 逐项有证据。
- [x] 本地测试/审计可复跑；未 commit/push/发布（符合未授权边界）。
- [x] 文档与代码一致；研究引用、许可证边界、词库来源与限制清楚。
- [x] 无真实未成年人数据、无新增网络调用、无 GPL/非商业代码搬运。
- [x] 交付清单含证据路径与本地 diff 记录；未提交状态用上游 commit + 工作区 diff 标识。
- [ ] **产品完整交付（非本期已达成）**：真机可构建/烧录运行、真实小智 MCP 往返、真实用户可用性/学习效果验证——均为 `BLOCKED`/未授权，不能声称已达成。

## 3. 明确不宣称（本期）

- 不宣称设备端已编译/烧录通过（`idf.py build` 未运行）；不宣称真实小智云端 MCP 已通过；不宣称学习效果、10–15 分钟实际时长、发音评测准确率；不宣称官方课标词库覆盖；不宣称生产可部署。

## 4. 发布授权

交付完成不等于发布授权。公网部署、真机烧录、推送 GitHub、真实学生试点均需另行明确授权；当前均未授权。本地修改保留在两仓库工作区，未 `git commit`/`git push`。
