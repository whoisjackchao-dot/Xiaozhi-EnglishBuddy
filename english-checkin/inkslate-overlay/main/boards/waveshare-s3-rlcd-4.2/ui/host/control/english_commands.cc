// 英语打卡控制面（M1/M2）：MCP 工具与串口命令都只做薄适配，语义/JSON 全在
// ui/apps/english_tools.*（纯逻辑，有宿主测试）。grade/reset 仅串口本地，不注册 MCP。
#include "ui/host/control/english_commands.h"

#include <esp_log.h>

#include <ctime>
#include <string>

#include "custom_lcd_display.h"  // NotifyUserActivity
#include "mcp_server.h"          // McpServer::AddTool / PropertyList
#include "ui/apps/english_model.h"
#include "ui/apps/english_page.h"
#include "ui/apps/english_tools.h"
#include "ui/framework/ui_router.h"
#include "ui/host/control/command_registry.h"
#include "ui/host/control/control_context.h"
#include "ui/host/device_services.h"  // DeviceEnglish / DeviceClock

#define TAG "ControlPlane"

namespace rlcd_ui {
namespace host {
namespace control {
namespace {

constexpr int kEnglishNoDay = -1000000;

int EnglishTodayDay() {
    ClockProvider* clock = DeviceClock();
    if (clock == nullptr || !clock->IsTimeSynced()) return kEnglishNoDay;
    struct tm t {};
    if (!clock->GetLocalTime(&t)) return kEnglishNoDay;
    const int day = EnglishLearningEngine::DayNumber(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
    return day <= kEnglishNoDay ? kEnglishNoDay : day;
}

bool EnglishTimeSynced() {
    ClockProvider* clock = DeviceClock();
    return clock != nullptr && clock->IsTimeSynced();
}

void EnglishOpenPage() {
    if (Display() != nullptr) {
        Display()->NotifyUserActivity();
    }
    if (Router() != nullptr) {
        Router()->NavigateTo(rlcd_ui::EnglishPage::kPageId);
    }
}

EnglishToolService MakeEnglishTools() {
    return EnglishToolService(DeviceEnglish(), &EnglishTodayDay, &EnglishTimeSynced,
                              &EnglishOpenPage);
}

std::string HandleEnglishSerial(const std::string& raw_arg) {
    EnglishToolService tools = MakeEnglishTools();
    const std::string result = tools.SerialCommand(raw_arg);
    ESP_LOGI(TAG, "english %s -> %u chars", raw_arg.c_str(),
             static_cast<unsigned>(result.size()));
    return result;
}

const char* EnglishHelpFragment() {
    return " | english open|today|answer <值>|next|progress|grade <3-6>|reset"
           "（英语打卡；grade/reset 仅本地，不暴露为 MCP）";
}

}  // namespace

void RegisterEnglishCommands() {
    RegisterCommand("english", HandleEnglishSerial, true);  // 保留答案大小写
    RegisterHelpFragment(EnglishHelpFragment());
}

void RegisterEnglishMcpTools() {
    auto& mcp_server = McpServer::GetInstance();

    mcp_server.AddTool("self.english.open",
        "Open the English check-in app on the device screen and START/RESUME today's "
        "micro-session immediately (no empty start page). Use when user says: '打开英语打卡', "
        "'开始背单词', '继续英语学习', 'open English check-in', 'start my English practice'. "
        "After this call, if phase is study, read task.speak_text and call self.english.next "
        "to show the quiz; if phase is quiz, read prompt/speak_text and ask the user to "
        "choose; if phase is done or no_tasks, tell the user. Never read out quiz answers "
        "or options not meant to be spoken. Returns compact JSON text.",
        PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            std::string result = MakeEnglishTools().Open();
            ESP_LOGI(TAG, "MCP self.english.open -> %u chars",
                     static_cast<unsigned>(result.size()));
            return result;
        });

    mcp_server.AddTool("self.english.today",
        "List today's English check-in tasks and progress WITHOUT navigating or writing a "
        "check-in. Use when user asks: '今天英语学什么', '今日任务', '英语打卡进度', "
        "'what is my English task today'. Returns compact JSON text; tasks[] contains only "
        "position/type/kind/status (no words, to avoid spoiling quizzes). Call "
        "self.english.open to actually open/start the module.",
        PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            std::string result = MakeEnglishTools().Today();
            ESP_LOGI(TAG, "MCP self.english.today -> %u chars",
                     static_cast<unsigned>(result.size()));
            return result;
        });

    mcp_server.AddTool("self.english.answer",
        "Submit ONE answer for the current English quiz task (only valid while phase is "
        "quiz). Use when the student answers. Pass `answer` as '1'/'2'/'3', 'A'/'B'/'C', or "
        "the exact option text from the current task.options. After this call, read the "
        "returned feedback/speak_text to the student, then call self.english.next. Do NOT "
        "submit twice; repeated calls return already_answered. Invalid input changes nothing.",
        PropertyList({
            Property("answer", kPropertyTypeString),
        }),
        [](const PropertyList& properties) -> ReturnValue {
            std::string answer;
            try {
                answer = properties["answer"].value<std::string>();
            } catch (...) {
                answer = "";
            }
            std::string result = MakeEnglishTools().Answer(answer);
            ESP_LOGI(TAG, "MCP self.english.answer(len=%u) -> %u chars",
                     static_cast<unsigned>(answer.size()),
                     static_cast<unsigned>(result.size()));
            return result;
        });

    mcp_server.AddTool("self.english.next",
        "Advance the English session: from phase=study (after reading the new-word card) "
        "show the quiz; from phase=feedback (after reading the result) go to the next task, "
        "and when it is the last task COMPLETE THE CHECK-IN. In phase=quiz this returns "
        "not_ready (answer first). In phase=done/no_tasks it is idempotent. Use when user "
        "says: '下一题', '继续', '记住了', 'next', 'continue'. Read speak_text as needed "
        "and never leak hidden quiz answers.",
        PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            std::string result = MakeEnglishTools().Next();
            ESP_LOGI(TAG, "MCP self.english.next -> %u chars",
                     static_cast<unsigned>(result.size()));
            return result;
        });

    mcp_server.AddTool("self.english.progress",
        "Query English check-in progress WITHOUT changing state: today_checked, streak, "
        "total_days, today_total/today_completed, learned_words, mastered_words, grade_words. "
        "Use when user asks: '我打卡几天了', '英语进度', 'how many days have I checked in'. "
        "Does not write a check-in or navigate.",
        PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            std::string result = MakeEnglishTools().Progress();
            ESP_LOGI(TAG, "MCP self.english.progress -> %u chars",
                     static_cast<unsigned>(result.size()));
            return result;
        });
}

}  // namespace control
}  // namespace host
}  // namespace rlcd_ui
