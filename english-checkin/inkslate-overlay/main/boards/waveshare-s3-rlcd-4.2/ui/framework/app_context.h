#ifndef RLCD_UI_FRAMEWORK_APP_CONTEXT_H
#define RLCD_UI_FRAMEWORK_APP_CONTEXT_H

#include "ui/framework/log_sink.h"
#include "ui/framework/services.h"

namespace rlcd_ui {

// 服务束：页面构造时一次性注入（页面保存副本）。
// 所有指针进程生命周期有效（真机 = 静态实例；模拟器 = 宿主壳持有）。
// 字段允许为 nullptr（对应服务尚未绑定/桩），页面使用前须判空。
struct AppContext {
    NavRouter* nav = nullptr;
    SettingsStore* settings = nullptr;
    WeatherProvider* weather = nullptr;
    CalendarStore* calendar = nullptr;
    AudioControl* audio = nullptr;
    ChatFeed* chat = nullptr;  // 工单 06：AI 对话数据流（对话页数据源）
    ClockProvider* clock = nullptr;
    BatteryProvider* battery = nullptr;
    EnvSensorProvider* env = nullptr;  // 工单 35：环境温湿度（主菜单状态栏）
    SystemControl* system = nullptr;  // 工单 07：对比度/时区/SD/WiFi/系统信息
    WebConfigControl* webcfg = nullptr;  // 工单 08：Web 配置服务开关/URL/倒计时
    PicsProvider* pics = nullptr;  // 工单 17：图片浏览（SD JPEG 列表 + 解码）
    MemoStore* memo = nullptr;     // 工单 43：备忘（轻量待办清单）
    EnglishStore* english = nullptr;  // 英语打卡：英文词库/调度/打卡（english_model.h）
    LogSink* log = nullptr;
};

}  // namespace rlcd_ui

#endif  // RLCD_UI_FRAMEWORK_APP_CONTEXT_H
