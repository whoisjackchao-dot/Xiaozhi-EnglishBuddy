#ifndef RLCD_UI_APPS_ENGLISH_TOOLS_H
#define RLCD_UI_APPS_ENGLISH_TOOLS_H

#include <functional>
#include <string>

#include "ui/apps/english_model.h"

namespace rlcd_ui {

// 英语打卡工具语义层（M2 契约：docs/contracts/M2-english-mcp.md）。
// 纯标准库：MCP 回调 / 串口命令只做薄适配，共用这里的 5 个工具方法与 JSON 输出。
// 只有 self.english.open/today/answer/next/progress 会被注册为 MCP 工具；
// grade/reset 仅经 SerialCommand() 本地调用，不暴露为 MCP。
class EnglishToolService {
public:
    using DayFn = std::function<int()>;          // 本地日序号；无效/未同步时返回 <= -1000000
    using SyncedFn = std::function<bool()>;      // 设备本地时间是否可信
    using OpenPageFn = std::function<void()>;    // 仅 open 成功后调用

    static constexpr const char* kToolNames[5] = {
        "self.english.open", "self.english.today", "self.english.answer",
        "self.english.next", "self.english.progress"};

    EnglishToolService(EnglishStore* store, DayFn day_fn, SyncedFn synced_fn,
                       OpenPageFn open_page_fn);

    std::string Open();
    std::string Today();
    std::string Answer(const std::string& raw_answer);
    std::string Next();
    std::string Progress();

    // 本地串口等价命令：open|today|answer <值>|next|progress|grade <3-6>|reset。
    // 无参数/空白 = today。grade/reset 不会经任何 MCP 方法暴露。
    std::string SerialCommand(const std::string& raw_args);

private:
    bool PrepareDay(int* day, std::string* error_json) const;
    std::string SnapshotJson(const EnglishSnapshot& s, bool opened, bool include_tasks,
                             bool just_completed) const;
    std::string ProgressJson(const EnglishProgress& p) const;

    EnglishStore* store_;
    DayFn day_fn_;
    SyncedFn synced_fn_;
    OpenPageFn open_page_fn_;
};

}  // namespace rlcd_ui

#endif  // RLCD_UI_APPS_ENGLISH_TOOLS_H
