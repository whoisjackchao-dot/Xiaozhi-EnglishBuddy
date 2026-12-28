// 控制面门面（工单 04 首版；工单 34 按域拆分）：命令注册表 + 各域命令模块在
// ui/host/control/ 下（nav/settings/webcfg/clock/weather/calendar/pomodoro/music/
// recorder/diag + control_context/command_registry），本文件只保留公开 API 的
// 装配与委托。对外行为（命令名/MCP 工具名/description/回执文案/日志格式串）与
// 拆分前逐字节一致；help 片段按域注册顺序拼接（= 原 HelpText 字面量顺序），
// MCP 工具按原 RegisterMcpTools 内 AddTool 调用顺序注册（= tools/list 顺序，
// McpServer::tools_ 为 vector 追加语义）。等价性取证见 evidence/t34。
//
// 架构注释（三通道同一分发 / 串口静默监听策略 / 线程契约）见 control_plane.h。
#include "ui/host/control_plane.h"

#include <esp_log.h>

#include <string>

#include "ui/host/control/calendar_commands.h"
#include "ui/host/control/clock_commands.h"
#include "ui/host/control/command_registry.h"
#include "ui/host/control/control_context.h"
#include "ui/host/control/diag_commands.h"
#include "ui/host/control/english_commands.h"
#include "ui/host/control/memo_commands.h"
#include "ui/host/control/music_commands.h"
#include "ui/host/control/nav_commands.h"
#include "ui/host/control/pomodoro_commands.h"
#include "ui/host/control/recorder_commands.h"
#include "ui/host/control/settings_commands.h"
#include "ui/host/control/weather_commands.h"
#include "ui/host/control/webcfg_commands.h"

#define TAG "ControlPlane"

namespace rlcd_ui {
namespace host {

// 文本命令分发（串口监听调用；预留 Web 配置页动作等未来文本通道复用）：
// 实现 = control/command_registry.cc 的注册表分发（语义与原 if 链逐字节一致）。
std::string DispatchTextCommand(const char* line) {
    return control::Dispatch(line);
}

// ApplySettingKeyValue / ReadSettingValue 的实现见 control/settings_commands.cc
//（Web 配置页 HTTP 端点与串口 `settings set` / MCP self.settings.set 三通道
// 同一函数，spec 用户故事 43；公开声明见 control_plane.h）。

void InitializeControlPlane(CustomLcdDisplay* display, UiRouter* router,
                            PageRegistry* registry) {
    static bool initialized = false;
    if (initialized) {
        ESP_LOGW(TAG, "InitializeControlPlane 重复调用，忽略");
        return;
    }
    control::SetContext(display, router, registry);
    initialized = true;

    // ---- 串口命令注册（注册顺序 = help 片段拼接顺序，与拆分前 HelpText 一致）----
    control::RegisterCoreCommands();      // help
    control::RegisterNavCommands();       // screen/navigate/back/home/menuview/status
    control::RegisterPomodoroCommands();  // pomo/pomodoro
    control::RegisterRecorderCommands();  // rec/recorder
    control::RegisterMusicCommands();     // music（本地 + AI 推流）
    control::RegisterSettingsCommands();  // settings
    control::RegisterWebCfgCommands();    // webcfg
    control::RegisterCalendarCommands();  // cal/calendar
    control::RegisterMemoCommands();      // memo（工单 43：备忘待办）
    control::RegisterClockCommands();     // clock
    control::RegisterWeatherCommands();   // weather
    control::RegisterDiagCommands();      // key/voicetrig/qstat/micmap/refgain/heapstat/heapdump
    control::RegisterEnglishCommands();   // english（M2：串口本地等价命令）

    // ---- MCP 工具注册（顺序 = tools/list 顺序，与拆分前 RegisterMcpTools 一致）----
    control::RegisterNavMcpTools();       // self.ui.navigate / self.ui.home / self.ui.back
    control::RegisterSettingsMcpTools();  // self.settings.get / self.settings.set
    control::RegisterWebCfgMcpTools();    // self.webconfig.open
    control::RegisterCalendarMcpTools();  // self.calendar.add/list/remove/clear
    control::RegisterMemoMcpTools();      // self.memo.add/list/done/clear（工单 43）
    control::RegisterClockMcpTools();     // self.clock.set_cities
    control::RegisterWeatherMcpTools();   // self.weather.refresh/set_city/update
    control::RegisterEnglishMcpTools();   // self.english.open/today/answer/next/progress

    control::StartSerialConsole();
    ESP_LOGI(TAG, "控制面就绪：MCP self.ui.navigate/home/back + self.settings.get/set + "
                  "self.webconfig.open + self.calendar.add/list/remove/clear + "
                  "self.memo.add/list/done/clear + "
                  "self.weather.refresh/set_city/update + "
                  "self.english.open/today/answer/next/progress + "
                  "串口 screen/home/back/settings/webcfg/cal/memo/clock/weather/english/"
                  "status/help（页面: %s）",
             control::PageIdList().c_str());
}

}  // namespace host
}  // namespace rlcd_ui
