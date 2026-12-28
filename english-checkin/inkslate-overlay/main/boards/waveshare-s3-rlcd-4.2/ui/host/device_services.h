#ifndef RLCD_UI_HOST_DEVICE_SERVICES_H
#define RLCD_UI_HOST_DEVICE_SERVICES_H

// 真机服务绑定（工单 02）。
//
// 本文件与 device_services.cc 是硬件无关层与真实子系统之间的"桥"，
// 允许依赖 ESP-IDF / xiaozhi 核心头；框架（ui/framework）与页面（ui/apps）
// 绝不 include 本头（include 审计脚本强制，见 ui/tests/audit_includes.py）。
//
// 每个函数返回进程生命周期有效的单例指针（惰性构造，无全局构造顺序问题）。
// 模拟器（工单 03）提供同接口的 Mock 绑定，页面代码零改动切换。
#include "ui/apps/english_model.h"  // EnglishStore（英语打卡 M1/M2 数据源）
#include "ui/apps/music_model.h"  // MusicSource / MusicFeed（工单 15 音乐页数据源）
#include "ui/apps/pomodoro_model.h"  // PomodoroSource（工单 13 番茄钟页数据源）
#include "ui/apps/recorder_model.h"  // RecorderSource（工单 16 录音机页数据源）
#include "ui/framework/log_sink.h"
#include "ui/framework/services.h"

class CustomLcdDisplay;  // 前置声明（SystemControl 绑定需要 rlcd() 对比度入口）

namespace rlcd_ui {

class PageRegistry;
class UiRouter;

namespace host {

LogSink* DeviceLog();              // → ESP_LOGx
SettingsStore* DeviceSettings();   // → NVS（main/settings.h 薄封装）
WeatherProvider* DeviceWeather();  // → QWeatherClient 缓存（和风直连，工单 12）
CalendarStore* DeviceCalendar();   // → NVS JSON 日程（工单 10：ns="calendar"，含旧 memo 一次性迁移）
MemoStore* DeviceMemo();           // → NVS JSON 备忘（工单 43：ns="memo"，轻量待办 ≤8 条）
EnglishStore* DeviceEnglish();     // → NVS 英语打卡状态（ns="english" key="state"）
AudioControl* DeviceAudio();       // → AudioCodec 音量 + Application 对话控制
ChatFeed* DeviceChatFeed();        // → Application 状态机 + SetChatMessage/SetEmotion 桥接（工单 06）
ClockProvider* DeviceClock();      // → esp_timer 单调钟 + time/TZ 墙钟
BatteryProvider* DeviceBattery();  // → Board::GetBatteryLevel（10s 缓存）
EnvSensorProvider* DeviceEnv();    // → SensorManager SHTC3（工单 35，5s 限频缓存）
PomodoroSource* DevicePomodoro();  // → PomodoroManager + SdcardManager（工单 13）
MusicSource* DeviceMusic();        // → MusicPlayer（本地 SD 播放，工单 15）
MusicFeed* DeviceMusicFeed();      // → Application 推流状态 + Display SetMusic* 桥接（工单 15）
RecorderSource* DeviceRecorder();  // → RecorderManager（工单 16：旁路采集/WAV 落盘/回放）
SystemControl* DeviceSystem();     // → 对比度 VCOM/时区/SD/WiFi/系统信息（工单 07）
WebConfigControl* DeviceWebConfig();  // → WebConfigServer HTTP 服务适配（工单 08）

// 注入显示/路由/注册表（ui_host::Initialize 调用一次）：DeviceSystem 的
// ApplySetting 需要它们把 UI 线程动作（对比度写 VCOM/菜单排布重载）经
// UiRouter::PostTask 投递过桥。Bind 前调用 ApplySetting 安全（对应动作跳过）。
void DeviceSystemBind(CustomLcdDisplay* display, UiRouter* router, PageRegistry* registry);

// ===== AI 对话数据流桥接（工单 06） =====
// custom_lcd_display.cc 的 SetChatMessage/SetEmotion/ClearChatMessages 调用
// 以下入口，把数据喂给框架对话页（ChatFeed）。
// 任意线程可调（内部互斥保护）；空 content 忽略（与历史行为一致）。
// 桥接只写 ChatFeedBridge 缓存，不碰任何 LVGL 对象。
void ChatFeedOnMessage(const char* role, const char* content);
void ChatFeedOnEmotion(const char* emotion);
void ChatFeedOnClear();

// ===== AI 推流音乐数据流桥接（工单 15，ChatFeed 同款模式） =====
// custom_lcd_display.cc 的 SetMusicInfo/SetMusicLyric/SetMusicProgress
//（application.cc PlayMusicFromUrl / MusicPlaybackTask 链路调用）经以下入口
// 喂给框架音乐页推流视图（MusicFeed）。任意线程可调（内部互斥）；
// 桥接只写 MusicFeedBridge 缓存，不碰任何 LVGL 对象。active 标志不走桥接，
// 由 GetStream() 直读 Application::IsMusicPlaying()（推流生命周期唯一事实源）。
void MusicFeedOnInfo(const char* title, const char* artist);
void MusicFeedOnLyric(const char* lyric);
void MusicFeedOnProgress(uint32_t position_ms, uint32_t duration_ms);

// ===== 启动阶段内存打点（工单 25 boot 基线归因表数据源） =====
// 在各子系统初始化边界调用：输出一行 internal free/minimal/largest + psram free。
// 与工单 19 的 "AFE created: internal free=…" 观测点同款模式（固定日志签名
// "HeapProbe <phase>"，串口抓取后按序做差 = 各阶段稳态增量归因）。
void LogHeapProbe(const char* phase);

}  // namespace host
}  // namespace rlcd_ui

#endif  // RLCD_UI_HOST_DEVICE_SERVICES_H
