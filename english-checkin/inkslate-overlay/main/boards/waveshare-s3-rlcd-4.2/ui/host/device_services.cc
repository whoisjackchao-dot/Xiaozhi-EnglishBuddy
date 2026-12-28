// 真机服务绑定实现（工单 02；工单 07 增加 SystemControl）。
// 依赖 ESP-IDF / xiaozhi 核心头，仅设备目标编译。
#include "ui/host/device_services.h"

#include <esp_app_desc.h>  // esp_app_get_description（固件版本）
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>  // DeviceEnvSensor 后台采样任务（工单 35 round5）
#include <freertos/idf_additions.h>  // 工单 33：xTaskCreateWithCaps（PSRAM 任务栈）
#include <freertos/task.h>
#include <soc/rtc.h>  // rtc_clk_cpu_freq_get_config（CPU 频率）
#include <wifi_manager.h>

#include <cJSON.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <utility>

#include "application.h"  // Application / DeviceState / AbortReason
#include "board.h"        // Board::GetInstance / GetAudioCodec / GetBatteryLevel
#include "custom_lcd_display.h"  // rlcd()（对比度 VCOM 入口）
#include "lvgl_theme.h"  // LvglTheme / EmojiCollection / LvglImage（表情图管线，工单 06）
#include "managers/pomodoro_manager.h"  // 番茄钟业务内核（工单 13 保留复用）
#include "managers/music_player.h"      // 本地音乐播放内核（工单 15）
#include "managers/recorder_manager.h"  // 录音机业务内核（工单 16：旁路采集/WAV 落盘/回放）
#include "managers/sdcard_manager.h"    // 白噪音 SD 可用性判据 / SD 重挂载（工单 07/13）
#include "managers/time_sync.h"         // 时间同步单一职责点（工单 20，IsTimeSynced 数据源）
#include "managers/sensor_manager.h"    // SHTC3 温湿度（工单 35 状态栏，既有采样路径）
#include "managers/timezone_config.h"  // 时区 NVS 优先应用（工单 07）
#include "ui/host/qweather_client.h"  // QWeatherClient（工单 12 天气直连单例）
#include "settings.h"  // NVS 包装
#include "ui/apps/calendar_model.h"  // 日程排序/校验/迁移日解析（工单 10，契约唯一实现）
#include "ui/apps/english_model.h"   // 英语打卡引擎/序列化（M1，纯逻辑）
#include "ui/apps/memo_model.h"      // 备忘校验/格式化（工单 43，契约唯一实现）
#include "ui/apps/menu_model.h"
#include "ui/apps/menu_page.h"
#include "ui/apps/settings_model.h"
#include "ui/framework/page_registry.h"
#include "ui/framework/ui_router.h"
#include "ui/host/web_config_server.h"  // WebConfigControl 适配（工单 08）
#include "wifi_board.h"  // EnterWifiConfigMode（热点配网，线程安全）

#define TAG "DeviceServices"

// DevicePomodoro 桥接的 static_cast 前提：两侧状态枚举数值逐一对齐
static_assert(static_cast<int>(rlcd_ui::PomodoroState::kIdle) ==
              static_cast<int>(PomodoroManager::IDLE), "pomodoro state enum mismatch");
static_assert(static_cast<int>(rlcd_ui::PomodoroState::kCounting) ==
              static_cast<int>(PomodoroManager::COUNTING), "pomodoro state enum mismatch");
static_assert(static_cast<int>(rlcd_ui::PomodoroState::kPaused) ==
              static_cast<int>(PomodoroManager::PAUSED), "pomodoro state enum mismatch");

// DeviceRecorder 桥接的 static_cast 前提（工单 16，recorder_manager.h 同款断言）
static_assert(static_cast<int>(rlcd_ui::RecorderState::kIdle) ==
              static_cast<int>(RecorderManager::IDLE), "recorder state enum mismatch");
static_assert(static_cast<int>(rlcd_ui::RecorderState::kRecording) ==
              static_cast<int>(RecorderManager::RECORDING), "recorder state enum mismatch");
static_assert(static_cast<int>(rlcd_ui::RecorderState::kPaused) ==
              static_cast<int>(RecorderManager::PAUSED), "recorder state enum mismatch");
static_assert(static_cast<int>(rlcd_ui::RecorderState::kPlaying) ==
              static_cast<int>(RecorderManager::PLAYING), "recorder state enum mismatch");

namespace rlcd_ui {
namespace host {
namespace {

// ---------- 日志 → ESP_LOGx ----------
class EspLogSink : public LogSink {
public:
    void Write(LogLevel level, const char* tag, const char* message) override {
        switch (level) {
            case LogLevel::kDebug: ESP_LOGD(tag, "%s", message); break;
            case LogLevel::kInfo:  ESP_LOGI(tag, "%s", message); break;
            case LogLevel::kWarn:  ESP_LOGW(tag, "%s", message); break;
            case LogLevel::kError: ESP_LOGE(tag, "%s", message); break;
        }
    }
};

// ---------- 设置 → NVS ----------
// SettingsStore 的 ns/key 是运行时字符串，而 xiaozhi 的 Settings 每次构造打开一个
// namespace；这里按需构造 Settings 实例（NVS 句柄开销小，析构自动 commit）。
class NvsSettingsStore : public SettingsStore {
public:
    std::string GetString(const char* ns, const char* key, const std::string& def) override {
        Settings s(ns, /*read_write=*/false);
        return s.GetString(key, def);
    }
    void SetString(const char* ns, const char* key, const std::string& value) override {
        Settings s(ns, /*read_write=*/true);
        s.SetString(key, value);
    }
    int32_t GetInt(const char* ns, const char* key, int32_t def) override {
        Settings s(ns, false);
        return s.GetInt(key, def);
    }
    void SetInt(const char* ns, const char* key, int32_t value) override {
        Settings s(ns, true);
        s.SetInt(key, value);
    }
    bool GetBool(const char* ns, const char* key, bool def) override {
        Settings s(ns, false);
        return s.GetBool(key, def);
    }
    void SetBool(const char* ns, const char* key, bool value) override {
        Settings s(ns, true);
        s.SetBool(key, value);
    }
};

// ---------- 天气 → QWeatherClient（工单 12 和风直连；单例含后台拉取任务） ----------
// 工单 02 的天气缓存映射桩由 QWeatherClient 取代：实况/预报/城市/配置态全字段
// 接通（数据源统一决策见工单 12 Comments；工单 14 起旧镜像缓存已随 legacy
// 天气站拆除，QWeatherClient 缓存是唯一数据源）。工厂见文件尾 DeviceWeather()。

// ---------- 日程 → NVS JSON（工单 10 正式化，替换工单 02 的桩） ----------
//
// 存储契约（板级 README"数据存储"记录）：
// - ns "calendar"，key "items"：JSON 数组
//   [{"d":"2026-12-05","t":"15:00","c":"开会"}, {"d":"2026-12-07","t":"","c":"全天条目"}]
//   "t" 空串 = 全天条目；容量 CalendarModel::kMaxEvents（20）条；
//   key "migrated"（int 1）= 旧 memo 一次性迁移完成标志。
// - 排序/校验/格式化全部走 CalendarModel（与页面/模拟器/控制面同一契约实现）。
//
// 旧 memo 迁移（工单 10 决策，Comments 记录）：首次访问时执行一次，且要求时间
// 已同步（年份 >= 2024，迁移日=当天才有意义；未同步则推迟到下次访问重试）。
// - 带 HH:MM 的旧条目 → 迁移日当天该时刻的定时日程（延续旧"当日提醒"语义，
//   当天晚些时刻的条目仍会到点提醒）；
// - 无时间/无内容条目 → 丢弃（无日期无法落到日历，旧数据里也无其它可推断信息）；
// - 迁移后写 calendar/migrated=1 并 EraseKey 旧 memo/items（旧命名空间清空）。
//
// 线程：MCP 协议线程 / data_update_task / UI 线程都会调用；互斥锁串行化
// 读改写（host 层允许加锁）。锁内绝不触显示锁（防 AB-BA；调用方
// NotifyCalendarChanged 在 store 方法返回后才刷 UI）。
//
// 工单 25（内存水位）：解析结果缓存 cache_。List() 的真机调用方每分钟至少
// 3 次（data_update_task 日程卡 + 到点提醒 + 月历页分钟 tick），每次都走
// NVS 读 + cJSON 建树（每节点 <2048B 全落内部 SRAM，工单 23 实测单次瞬态
// −1.5~6.1KB，是 soak 最坏窗口 19548B 破线的直接叠加项）。写路径全部收敛在
// 本类（Add/RemoveAt/Clear/迁移，同一互斥锁），因此进程内缓存即可保证一致：
// 变更后置 cache_valid_=false，下次 List() 重建。常驻代价 = 一份解析结果
// （≤20 条 ≈ 1.5KB，典型 3 条 ≈ 0.3KB），换取分钟 tick 的 JSON/NVS 瞬态归零。
class NvsCalendarStore : public CalendarStore {
public:
    std::vector<CalendarEvent> List() override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureMigratedLocked();
        if (!cache_valid_) {
            cache_ = LoadEventsLocked();
            CalendarModel::SortEvents(&cache_);  // List() 契约：日期+时间升序
            cache_valid_ = true;
        }
        return cache_;
    }

    bool Add(const CalendarEvent& event) override {
        if (!ValidEvent(event)) {
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureMigratedLocked();
        cJSON* arr = LoadJsonLocked();
        if (cJSON_GetArraySize(arr) >= static_cast<int>(CalendarModel::kMaxEvents)) {
            cJSON_Delete(arr);
            return false;
        }
        AppendItem(arr, event);
        SaveJsonLocked(arr);
        cJSON_Delete(arr);
        cache_valid_ = false;
        return true;
    }

    bool RemoveAt(size_t index) override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureMigratedLocked();
        cJSON* arr = LoadJsonLocked();
        // 带原始下标排序：List() 顺序下标 → raw 数组下标（重复条目也确定性删除；
        // 解析失败的坏条目不参与编号，与 List() 输出一致）
        std::vector<std::pair<int, CalendarEvent>> indexed;
        const int n = cJSON_GetArraySize(arr);
        for (int i = 0; i < n; ++i) {
            CalendarEvent e;
            if (ParseItem(cJSON_GetArrayItem(arr, i), &e)) {
                indexed.push_back({i, e});
            }
        }
        std::stable_sort(indexed.begin(), indexed.end(),
                         [](const std::pair<int, CalendarEvent>& a,
                            const std::pair<int, CalendarEvent>& b) {
                             if (CalendarModel::EventLess(a.second, b.second)) return true;
                             if (CalendarModel::EventLess(b.second, a.second)) return false;
                             return a.first < b.first;  // 同条目按原始顺序（与 List() 稳定排序一致）
                         });
        if (index >= indexed.size()) {
            cJSON_Delete(arr);
            return false;
        }
        cJSON_DeleteItemFromArray(arr, indexed[index].first);
        SaveJsonLocked(arr);
        cJSON_Delete(arr);
        cache_valid_ = false;
        return true;
    }

    void Clear() override {
        std::lock_guard<std::mutex> lock(mutex_);
        Settings cal("calendar", true);
        cal.EraseKey("items");  // 保留 migrated 标志（迁移只发生一次）
        cache_valid_ = false;
    }

private:
    // ---- JSON 读写（调用方持锁） ----
    cJSON* LoadJsonLocked() {
        Settings cal("calendar", false);
        const std::string s = cal.GetString("items", "");
        cJSON* arr = s.empty() ? nullptr : cJSON_Parse(s.c_str());
        if (arr == nullptr || !cJSON_IsArray(arr)) {
            if (arr != nullptr) cJSON_Delete(arr);
            arr = cJSON_CreateArray();
        }
        return arr;
    }

    void SaveJsonLocked(cJSON* arr) {
        char* s = cJSON_PrintUnformatted(arr);
        if (s == nullptr) {
            return;
        }
        {
            Settings cal("calendar", true);
            cal.SetString("items", s);
        }
        cJSON_free(s);
    }

    std::vector<CalendarEvent> LoadEventsLocked() {
        std::vector<CalendarEvent> events;
        cJSON* arr = LoadJsonLocked();
        const int n = cJSON_GetArraySize(arr);
        events.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            CalendarEvent e;
            if (ParseItem(cJSON_GetArrayItem(arr, i), &e)) {
                events.push_back(std::move(e));
            }
        }
        cJSON_Delete(arr);
        return events;
    }

    static bool ParseItem(const cJSON* item, CalendarEvent* out) {
        if (item == nullptr || !cJSON_IsObject(item)) {
            return false;
        }
        const cJSON* jd = cJSON_GetObjectItem(item, "d");
        const cJSON* jt = cJSON_GetObjectItem(item, "t");
        const cJSON* jc = cJSON_GetObjectItem(item, "c");
        if (jd == nullptr || !cJSON_IsString(jd)) {
            return false;
        }
        int y = 0, m = 0, d = 0;
        if (!CalendarModel::ParseDate(jd->valuestring, &y, &m, &d)) {
            return false;
        }
        int hh = -1, mi = -1;
        if (jt != nullptr && cJSON_IsString(jt) && jt->valuestring[0] != '\0') {
            if (!CalendarModel::ParseTime(jt->valuestring, &hh, &mi)) {
                return false;
            }
        }
        if (jc == nullptr || !cJSON_IsString(jc) || jc->valuestring[0] == '\0') {
            return false;
        }
        out->year = y;
        out->month = m;
        out->day = d;
        out->hour = hh;
        out->minute = mi;
        out->content = jc->valuestring;
        return true;
    }

    static void AppendItem(cJSON* arr, const CalendarEvent& e) {
        cJSON* item = cJSON_CreateObject();
        // 缓冲区按 gcc VRP 的 int 最坏位数取（-Werror=format-truncation）；
        // 实际值域经 ValidEvent 保证为 YYYY-MM-DD / HH:MM
        char d[40];
        std::snprintf(d, sizeof(d), "%04d-%02d-%02d", e.year, e.month, e.day);
        cJSON_AddStringToObject(item, "d", d);
        char t[24] = "";
        if (e.hour >= 0) {
            std::snprintf(t, sizeof(t), "%02d:%02d", e.hour, e.minute < 0 ? 0 : e.minute);
        }
        cJSON_AddStringToObject(item, "t", t);
        cJSON_AddStringToObject(item, "c", e.content.c_str());
        cJSON_AddItemToArray(arr, item);
    }

    static bool ValidEvent(const CalendarEvent& e) {
        char d[40];
        std::snprintf(d, sizeof(d), "%04d-%02d-%02d", e.year, e.month, e.day);
        int y = 0, m = 0, day = 0;
        if (!CalendarModel::ParseDate(d, &y, &m, &day)) {
            return false;
        }
        if (e.hour >= 0 && (e.hour > 23 || e.minute < 0 || e.minute > 59)) {
            return false;
        }
        return CalendarModel::ValidateContent(e.content.c_str());
    }

    // ---- 旧 memo 一次性迁移（调用方持锁） ----
    void EnsureMigratedLocked() {
        if (migrated_done_) {
            return;
        }
        {
            Settings cal("calendar", false);
            if (cal.GetInt("migrated", 0) != 0) {
                migrated_done_ = true;
                return;
            }
        }
        // 迁移日 = 当天：时间未同步（年份异常）时推迟，避免把条目落到 1970
        struct tm t;
        const time_t now = time(nullptr);
        localtime_r(&now, &t);
        if (t.tm_year + 1900 < 2024) {
            return;  // 下次访问重试（List/Add/Remove 都会走到这里）
        }

        int kept = 0, dropped = 0;
        cJSON* arr = LoadJsonLocked();
        {
            Settings memo("memo", false);
            const std::string json = memo.GetString("items", "");
            cJSON* old = json.empty() ? nullptr : cJSON_Parse(json.c_str());
            if (old != nullptr && cJSON_IsArray(old)) {
                const int n = cJSON_GetArraySize(old);
                for (int i = 0; i < n; ++i) {
                    const cJSON* item = cJSON_GetArrayItem(old, i);
                    const cJSON* jt = cJSON_GetObjectItem(item, "t");
                    const cJSON* jc = cJSON_GetObjectItem(item, "c");
                    const char* tstr = (jt && cJSON_IsString(jt)) ? jt->valuestring : "";
                    const char* cstr = (jc && cJSON_IsString(jc)) ? jc->valuestring : "";
                    int hh = -1, mi = -1;
                    if (tstr[0] != '\0' && cstr[0] != '\0' &&
                        CalendarModel::ParseTime(tstr, &hh, &mi) && hh >= 0 &&
                        cJSON_GetArraySize(arr) < static_cast<int>(CalendarModel::kMaxEvents)) {
                        CalendarEvent e;
                        e.year = t.tm_year + 1900;
                        e.month = t.tm_mon + 1;
                        e.day = t.tm_mday;
                        e.hour = hh;
                        e.minute = mi;
                        e.content = cstr;
                        AppendItem(arr, e);
                        ++kept;
                    } else {
                        ++dropped;  // 无时间/无内容：无法落到日历，丢弃（决策见头注释）
                    }
                }
            }
            if (old != nullptr) {
                cJSON_Delete(old);
            }
        }
        SaveJsonLocked(arr);  // 无旧数据时也写一次（幂等，省一次分支）
        cJSON_Delete(arr);
        {
            Settings cal("calendar", true);
            cal.SetInt("migrated", 1);
        }
        {
            Settings memo("memo", true);
            memo.EraseKey("items");  // 旧 memo 数据清除（此后无任何旧格式读写）
        }
        cache_valid_ = false;  // 迁移写入了 items：缓存失效（下次 List 重建）
        migrated_done_ = true;
        ESP_LOGI(TAG, "memo→calendar 迁移完成：保留 %d 条（定时→迁移日），丢弃 %d 条（无时间/内容）",
                 kept, dropped);
    }

    std::mutex mutex_;
    bool migrated_done_ = false;  // 进程内缓存（NVS migrated 标志的只读快照）
    // 工单 25：List() 解析结果缓存（写路径全在本类内，变更后失效重建）
    std::vector<CalendarEvent> cache_;
    bool cache_valid_ = false;
};

// ---------- 音频 / AI 对话 → AudioCodec + Application ----------
class DeviceAudioControl : public AudioControl {
public:
    int GetVolume() override {
        auto* codec = Board::GetInstance().GetAudioCodec();
        return codec ? codec->output_volume() : 0;
    }
    void SetVolume(int volume) override {
        if (volume < 0) volume = 0;
        if (volume > 100) volume = 100;
        auto* codec = Board::GetInstance().GetAudioCodec();
        if (codec) codec->SetOutputVolume(volume);
    }
    void ToggleChat() override {
        // Application::ToggleChatState 只置事件位，线程安全（真正逻辑在主循环）
        Application::GetInstance().ToggleChatState();
    }
    void AbortSpeaking() override {
        Application::GetInstance().AbortSpeaking(kAbortReasonNone);
    }
    bool IsChatActive() override {
        auto s = Application::GetInstance().GetDeviceState();
        return s == kDeviceStateConnecting || s == kDeviceStateListening ||
               s == kDeviceStateSpeaking;
    }
};

// ---------- AI 对话数据流（工单 06）→ Application 状态机 + Display 桥接 ----------
// 数据来源两条：
// 1. 状态：直读 Application::GetDeviceState()（原子读，任意线程安全）；
//    "思考中"为派生态 = Listening + 服务器推送的 thinking 情绪（xiaozhi 无独立
//    thinking 设备状态，等待 LLM 回复期间保持 Listening）。
// 2. 转录/情绪：custom_lcd_display.cc 的 SetChatMessage/SetEmotion/
//    ClearChatMessages 桥接推入（ChatFeedOn* 入口，见 device_services.h）。
// 表情图：走 legacy 同一条资产管线——theme emoji_collection（assets 分区
// twemoji，运行时 mmap，零固件体积增量）。
class ChatFeedBridge : public ChatFeed {
public:
    ChatState GetState() override {
        switch (Application::GetInstance().GetDeviceState()) {
            case kDeviceStateConnecting:
                return ChatState::kConnecting;
            case kDeviceStateListening: {
                std::lock_guard<std::mutex> lock(mutex_);
                return emotion_ == "thinking" ? ChatState::kThinking : ChatState::kListening;
            }
            case kDeviceStateSpeaking:
                return ChatState::kSpeaking;
            // 工单 14 contract：开机期状态（配网/激活/升级）视同"对话活跃"。
            // legacy 天气站 AI 卡片曾承担这些状态的 Alert 文案可见性（配网指引/
            // 激活码/升级进度），拆除后由 chat flow 自动进对话页呈现；状态回
            // idle 后宽限期满自动退回主菜单（ChatFlowPolicy，工单 06 机制）。
            case kDeviceStateWifiConfiguring:
            case kDeviceStateActivating:
            case kDeviceStateUpgrading:
                return ChatState::kConnecting;
            default:
                return ChatState::kIdle;
        }
    }

    std::string GetEmotion() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return emotion_;
    }

    std::vector<ChatMessage> GetMessages() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return {messages_.begin(), messages_.end()};
    }

    const void* GetEmotionImage(const char* emotion) override {
        if (emotion == nullptr || emotion[0] == '\0') {
            return nullptr;
        }
        auto* display = Board::GetInstance().GetDisplay();
        auto* theme = display ? static_cast<LvglTheme*>(display->GetTheme()) : nullptr;
        auto collection = theme ? theme->emoji_collection() : nullptr;
        if (collection == nullptr) {
            return nullptr;
        }
        const LvglImage* image = collection->GetEmojiImage(emotion);
        return (image != nullptr && !image->IsGif()) ? image->image_dsc() : nullptr;
    }

    // ===== 桥接入口（custom_lcd_display.cc 调用；任意线程，互斥保护） =====
    void OnMessage(const char* role, const char* content) {
        if (role == nullptr || content == nullptr || content[0] == '\0') {
            return;  // 与 legacy SetChatMessage 的空内容短路语义一致
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const std::string role_str = role;
        // 流式 STT：连续 user 消息且新文本是旧文本的延长 → 视为同一句的识别
        // 精化，替换而非追加（服务器可能对同一句话多次推送 stt）。
        if (role_str == "user" && !messages_.empty() && messages_.back().role == "user") {
            const std::string& prev = messages_.back().text;
            if (std::strncmp(content, prev.c_str(), prev.size()) == 0) {
                messages_.back().text = content;
                return;
            }
        }
        messages_.push_back(ChatMessage{role_str, content});
        while (messages_.size() > kMaxMessages) {
            messages_.pop_front();  // 容量截断：对话页只消费尾部窗口
        }
    }

    void OnEmotion(const char* emotion) {
        std::lock_guard<std::mutex> lock(mutex_);
        emotion_ = (emotion != nullptr && emotion[0] != '\0') ? emotion : "neutral";
    }

    void OnClear() {
        std::lock_guard<std::mutex> lock(mutex_);
        messages_.clear();
    }

private:
    static constexpr size_t kMaxMessages = 12;
    std::mutex mutex_;
    std::deque<ChatMessage> messages_;
    std::string emotion_ = "neutral";
};

// ---------- 时钟 → esp_timer + time/TZ ----------
class DeviceClockProvider : public ClockProvider {
public:
    uint32_t Millis() override {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000);
    }
    int64_t UnixSeconds() override {
        return static_cast<int64_t>(std::time(nullptr));
    }
    bool GetLocalTime(struct tm* out) override {
        if (out == nullptr) return false;
        std::time_t t = std::time(nullptr);
        localtime_r(&t, out) ;
        return true;
    }
    bool IsTimeSynced() override {
        // 数据源指向时间同步职责点单一判据（工单 20）：time_sync::IsTimeValid =
        // IsWallClockValid(当前墙钟)，与 DataUpdateTask 门控/结果日志同一事实来源，
        // 取代本类原手写的年份启发式（判据一致，行为零回归）。
        return rlcd_board::time_sync::IsTimeValid();
    }
};

// ---------- 电池 → Board::GetBatteryLevel（后台 10s 采样 + 缓存读） ----------
// 工单 35 round5 真机实测：ADC 采样（adc_oneshot + curve-fitting cali）不得在调用方
// （UI）线程执行——主菜单 Build 的状态栏首刷挂死在 battery 段（持显示锁上下文）。
// 改独立后台任务采样进 atomic 缓存：getter 零开销纯读（services.h "getter 永不阻塞"
// 契约），顺带消除 music/pomodoro/settings 页 UI 线程 ADC 调用点。
class DeviceBatteryProvider : public BatteryProvider {
public:
    int GetLevelPercent() override {
        EnsureSampler();
        return level_.load();
    }
    bool IsCharging() override {
        EnsureSampler();
        return charging_.load();
    }

private:
    void EnsureSampler() {
        if (started_.exchange(true)) return;
        // 工单 33：常驻采样任务栈迁 PSRAM（WithCaps，失败回退内部栈）——3KB
        // 内部栈移出平台期水位；纯 ADC 轮询，无 flash/NVS 写、无 DMA 直写栈。
        // SampleTask 为常驻循环，无删除路径。
        if (xTaskCreateWithCaps(&DeviceBatteryProvider::SampleTask, "batt_cache", 3072,
                                nullptr, 5, nullptr,
                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            xTaskCreate(&DeviceBatteryProvider::SampleTask, "batt_cache", 3072,
                        nullptr, 5, nullptr);
        }
    }
    static void SampleTask(void*) {
        for (;;) {
            int level = 0;
            bool charging = false, discharging = false;
            if (Board::GetInstance().GetBatteryLevel(level, charging, discharging)) {
                level_.store(level);
                charging_.store(charging);
            }
            vTaskDelay(pdMS_TO_TICKS(10000));
        }
    }
    static std::atomic<int> level_;       // -1 = 尚无采样（页面显示空/--）
    static std::atomic<bool> charging_;
    std::atomic<bool> started_{false};
};

std::atomic<int> DeviceBatteryProvider::level_{-1};
std::atomic<bool> DeviceBatteryProvider::charging_{false};

// ---------- 环境温湿度 → SensorManager SHTC3（工单 35 状态栏） ----------
// 数据源与 legacy 状态栏同款（SensorManager::getTempHumidity）。**采样在独立后台
// 任务**（5s 周期）：UI 线程持显示锁调 I2C 会与 DataUpdateTask（持显示锁读 RTC/
// 同 I2C 总线）锁序反转死锁（round5 真机首烧实测卡死 menu Build；模拟器单线程
// 不复现）。getter 只读缓存快照（services.h "getter 永不阻塞" 契约）；
// 读数失败保留上一次成功值；从未成功 → 返回 false。
class DeviceEnvSensor : public EnvSensorProvider {
public:
    bool GetTempHumidity(float* temp_c, float* humidity_percent) override {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!got_) return false;
        if (temp_c != nullptr) *temp_c = temp_;
        if (humidity_percent != nullptr) *humidity_percent = humidity_;
        return true;
    }

    // 工厂调用一次：起后台采样任务（I2C 只持总线锁，不碰显示锁 → 无锁序反转）
    void Start() {
        if (started_.exchange(true)) return;
        // 工单 33：常驻采样任务栈迁 PSRAM（WithCaps，失败回退内部栈）——3KB
        // 内部栈移出平台期水位；纯 I2C 轮询，无 flash/NVS 写、无 DMA 直写栈。
        // SampleTask 为常驻循环，无删除路径。
        if (xTaskCreateWithCaps(&DeviceEnvSensor::SampleTask, "env_sensor", 3072, this, 5,
                                nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            xTaskCreate(&DeviceEnvSensor::SampleTask, "env_sensor", 3072, this, 5, nullptr);
        }
    }

private:
    static void SampleTask(void* arg) {
        auto* self = static_cast<DeviceEnvSensor*>(arg);
        bool logged = false;
        for (;;) {
            const SensorData d = SensorManager::getInstance().getTempHumidity();
            if (d.valid) {
                std::lock_guard<std::mutex> lk(self->mtx_);
                self->temp_ = d.temperature;
                self->humidity_ = d.humidity;
                self->got_ = true;
                if (!logged) {
                    logged = true;  // 串口侧 SHTC3 后台采样出数证据（仅首样）
                    ESP_LOGI("EnvSensor", "SHTC3 首样: %.1fC %.0f%%", d.temperature, d.humidity);
                }
            }
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
    }

    std::mutex mtx_;
    float temp_ = 0.0f;
    float humidity_ = 0.0f;
    bool got_ = false;
    std::atomic<bool> started_{false};
};

// ---------- 番茄钟 → PomodoroManager + SdcardManager（工单 13） ----------
// 业务内核（倒计时任务/白噪音 SD 播放/语音态让路/结束提醒）全部在 manager，
// 本桥接只做快照映射与命令转发；State 枚举数值与 PomodoroState 逐一对齐
// （IDLE=0/COUNTING=1/PAUSED=2），static_cast 安全（两侧均有静态断言）。
class DevicePomodoroSource : public PomodoroSource {
public:
    PomodoroSnapshot GetSnapshot() override {
        auto& m = PomodoroManager::getInstance();
        PomodoroSnapshot s;
        s.state = static_cast<PomodoroState>(m.getState());
        s.remaining_seconds = m.getRemainingSeconds();
        s.total_seconds = m.getTotalSeconds();
        s.minutes = m.getMinutes();
        s.white_noise_enabled = m.getWhiteNoiseEnabled();
        return s;
    }
    bool Start(int minutes, bool white_noise) override {
        return PomodoroManager::getInstance().start(minutes, white_noise);
    }
    void Stop() override { PomodoroManager::getInstance().stop(); }
    void TogglePause() override { PomodoroManager::getInstance().togglePause(); }
    bool WhiteNoiseAvailable() override {
        // 与 manager 白噪音启动判据一致：SD 挂载 + /sdcard/white-noise 下有 MP3。
        // 含目录扫描 IO，页面只在 OnEnter/启动时低频调用（契约见 pomodoro_model.h）。
        if (!SdcardManager::getInstance().isMounted()) {
            return false;
        }
        return !SdcardManager::getInstance().listFiles("/sdcard/white-noise", ".mp3").empty();
    }
    void SetOnFinished(std::function<void()> callback) override {
        PomodoroManager::getInstance().setOnFinished(std::move(callback));
    }
};

// ---------- 系统控制 → 对比度 VCOM / 时区 / SD / WiFi / 系统信息（工单 07） ----------
// ApplySetting 是"值已持久化后的即时生效"入口（设置页 Confirm 与 MCP/串口
// self.settings.set 共用）。需要 UI 线程的动作（写 VCOM 与 LVGL flush 同占 SPI
// 面板；菜单排布重载触 LVGL 对象）一律经 UiRouter::PostTask 投递——真机
// executor 回主循环持显示锁执行（框架"调用方持锁"契约）。
class DeviceSystemControl : public SystemControl {
public:
    void Bind(CustomLcdDisplay* display, UiRouter* router, PageRegistry* registry) {
        display_ = display;
        router_ = router;
        registry_ = registry;
    }

    void ApplySetting(const char* key) override {
        if (key == nullptr) return;
        if (std::strcmp(key, SettingsModel::kContrastKey) == 0) {
            int v = DeviceSettings()->GetInt(SettingsModel::kSettingsNs,
                                             SettingsModel::kContrastKey,
                                             SettingsModel::kContrastDefault);
            if (v < SettingsModel::kContrastMin) v = SettingsModel::kContrastMin;
            if (v > SettingsModel::kContrastMax) v = SettingsModel::kContrastMax;
            CustomLcdDisplay* display = display_;
            if (router_ != nullptr) {
                router_->PostTask([display, v] {
                    if (display != nullptr && display->rlcd() != nullptr) {
                        display->rlcd()->SetContrast(static_cast<uint8_t>(v));
                    }
                });
            }
            ESP_LOGI(TAG, "对比度已应用: %d (0x%02X)", v, v);
        } else if (std::strcmp(key, MenuModel::kLayoutKey) == 0) {
            // 与串口 menuview 命令同一落点：投递 UI 线程重读排布（工单 05 契约）
            if (router_ != nullptr && registry_ != nullptr) {
                Page* page = registry_->Find(MenuPage::kPageId);
                if (page != nullptr) {
                    auto* menu = static_cast<MenuPage*>(page);
                    router_->PostTask([menu] { menu->ReloadLayoutFromSettings(); });
                }
            }
            ESP_LOGI(TAG, "菜单排布重载已投递");
        } else if (std::strcmp(key, SettingsModel::kTimezoneKey) == 0) {
            // 与 data_update_task/sensor_manager 同一入口：NVS 优先 setenv+tzset，
            // 进程级即时生效（localtime_r 立即用新时区）
            rlcd_board::ApplyTimezoneEnv();
        } else if (std::strcmp(key, SettingsModel::kHourFormatKey) == 0) {
            // 音乐页时钟（data_update_task）每分钟读 NVS，一分钟内生效；
            // 设置页标题时钟即时刷新
            ESP_LOGI(TAG, "小时制已保存（时钟显示一分钟内跟随）");
        } else if (std::strcmp(key, "volume") == 0) {
            // 音量已由 SettingsModel 经 AudioControl::SetVolume 落定（codec 自持久化）
            ESP_LOGI(TAG, "音量已应用（AudioControl/codec NVS）");
        } else {
            ESP_LOGW(TAG, "ApplySetting: 未知 key '%s'", key);
        }
    }

    bool RemountSdcard(std::string* result_message) override {
        // 工单 51（审计 D-04）：活跃 I/O（播放/录音持租约）时 remount 拒绝执行
        // ——预检 ioBusy 只为区分回屏文案（拒绝判定仍在 remount 内部，无竞态危害）
        const bool busy = SdcardManager::getInstance().ioBusy();
        const bool ok = !busy && SdcardManager::getInstance().remount();
        if (result_message != nullptr) {
            *result_message = ok  ? "SD 卡已挂载（/sdcard）"
                              : busy ? "SD 卡使用中（播放/录音），停止后重试"
                                     : "SD 卡挂载失败（请检查插卡/FAT32）";
        }
        ESP_LOGI(TAG, "SD 卡重挂载%s", ok ? "成功" : (busy ? "被拒（使用中）" : "失败"));
        return ok;
    }

    void WifiReconfigure() override {
        // 与 self.disp.network / BOOT 单击 Starting 态同一路径：WifiBoard 热点配网
        //（EnterWifiConfigMode 线程安全，任意任务可调）
        static_cast<WifiBoard&>(Board::GetInstance()).EnterWifiConfigMode();
    }

    void WifiDisconnect() override {
        // 停当前连接（含自动重连调度）；不删凭据（SsidManager 不动），
        // 重启或再次配网后自动恢复
        WifiManager::GetInstance().StopStation();
        ESP_LOGI(TAG, "WiFi 已断开（凭据保留）");
    }

    bool IsWifiConnected() override {
        // 与 GetSystemInfo 的 wifi_status 同一判据（工单 35 状态栏图标）：
        // 直读 Application 状态，避免 1Hz 重快照（heap/ADC/desc）开销
        const auto state = Application::GetInstance().GetDeviceState();
        return state != kDeviceStateStarting && state != kDeviceStateWifiConfiguring;
    }

    SystemInfoSnapshot GetSystemInfo() override {
        // 数据源与 MCP self.system.info 完全一致（工单 07 验收项 4）
        SystemInfoSnapshot s;
        const size_t free_heap = esp_get_free_heap_size();
        const size_t total_heap = heap_caps_get_total_size(MALLOC_CAP_8BIT);
        s.heap_total_kb = static_cast<int32_t>(total_heap / 1024);
        s.heap_used_kb = static_cast<int32_t>((total_heap - free_heap) / 1024);
        const size_t free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        const size_t total_psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
        s.psram_total_kb = static_cast<int32_t>(total_psram / 1024);
        s.psram_used_kb = static_cast<int32_t>((total_psram - free_psram) / 1024);
        rtc_cpu_freq_config_t cpu_freq_conf;
        rtc_clk_cpu_freq_get_config(&cpu_freq_conf);
        s.cpu_freq_mhz = cpu_freq_conf.freq_mhz;
        int level = 0;
        bool charging = false, discharging = false;
        if (Board::GetInstance().GetBatteryLevel(level, charging, discharging)) {
            s.battery_percent = level;
            s.battery_charging = charging;
        }
        const auto state = Application::GetInstance().GetDeviceState();
        s.wifi_status = (state != kDeviceStateStarting &&
                         state != kDeviceStateWifiConfiguring)
                            ? "已连接"
                            : "未连接";
        const esp_app_desc_t* desc = esp_app_get_description();
        s.firmware_version = (desc != nullptr) ? desc->version : "";
        s.uptime_seconds = static_cast<uint64_t>(esp_timer_get_time() / 1000000);
        return s;
    }

private:
    CustomLcdDisplay* display_ = nullptr;
    UiRouter* router_ = nullptr;
    PageRegistry* registry_ = nullptr;
};

// ---------- Web 配置服务 → WebConfigServer 适配（工单 08） ----------
// 设置页 textcfg 动作与 webcfg 页键位经 WebConfigControl 接口开关 HTTP 服务；
// 与串口 webcfg / MCP self.webconfig.open 收敛到同一 WebConfigServer 单例。
class DeviceWebConfigControl : public WebConfigControl {
public:
    bool Open(std::string* message) override {
        return WebConfigServer::Instance().Start(message);
    }
    void Close() override {
        WebConfigServer::Instance().Stop();
    }
    bool IsRunning() override {
        return WebConfigServer::Instance().IsRunning();
    }
    std::string GetUrl() override {
        return WebConfigServer::Instance().GetUrl();
    }
    // 工单 60：QR 编码串 = 裸地址 + ?t=<会话 token>（手机扫码即持证）
    std::string GetScanUrl() override {
        return WebConfigServer::Instance().GetScanUrl();
    }
    uint32_t IdleRemainingSeconds() override {
        return WebConfigServer::Instance().IdleRemainingSeconds();
    }
    std::string GetNote() override {
        return "仅局域网 · 扫码持证 · 10 分钟无请求自动关闭";
    }
};

// ---------- 本地音乐 → MusicPlayer（工单 15） ----------
// 业务内核（解码任务/PSRAM 缓冲/语音态与推流互斥让路/模式循环）全在 MusicPlayer
// + MusicEngine（与模拟器同一状态机），本桥接只做命令转发与快照读出。
class DeviceMusicSource : public MusicSource {
public:
    LocalMusicSnapshot GetSnapshot() override { return MusicPlayer::getInstance().GetSnapshot(); }
    std::vector<std::string> ListTracks() override { return MusicPlayer::getInstance().Rescan(); }
    bool SdReady() override { return MusicPlayer::getInstance().SdReady(); }
    void PlayAt(size_t index) override { MusicPlayer::getInstance().PlayAt(index); }
    void TogglePause() override { MusicPlayer::getInstance().TogglePause(); }
    void Next() override { MusicPlayer::getInstance().Next(); }
    void Stop() override { MusicPlayer::getInstance().Stop(); }
    void MoveSelection(int delta) override { MusicPlayer::getInstance().MoveSelection(delta); }
    MusicPlayMode GetMode() override { return MusicPlayer::getInstance().GetMode(); }
    void SetMode(MusicPlayMode mode) override { MusicPlayer::getInstance().SetMode(mode); }
    bool DeleteAt(size_t index) override { return MusicPlayer::getInstance().DeleteAt(index); }
};

// ---------- AI 推流音乐数据流 → Display SetMusic* 桥接（工单 15） ----------
// 与 ChatFeedBridge 同款模式：application.cc 推流链路调板级 Display 的
// SetMusicInfo/SetMusicLyric/SetMusicProgress → MusicFeedOn* 入口写入本缓存；
// active 直读 Application::IsMusicPlaying()（推流生命周期唯一事实源，不走桥接，
// 避免 SetMusicLyric("") 与真正停止之间的竞态）。页面 250ms 轮询快照。
class MusicFeedBridge : public MusicFeed {
public:
    MusicStreamSnapshot GetStream() override {
        MusicStreamSnapshot s;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            s.title = title_;
            s.artist = artist_;
            s.lyric = lyric_;
            s.position_ms = position_ms_;
            s.duration_ms = duration_ms_;
        }
        s.active = Application::GetInstance().IsMusicPlaying();
        return s;
    }

    // ===== 桥接入口（custom_lcd_display.cc 调用；任意线程，互斥保护） =====
    void OnInfo(const char* title, const char* artist) {
        std::lock_guard<std::mutex> lock(mutex_);
        title_ = (title != nullptr) ? title : "";
        artist_ = (artist != nullptr) ? artist : "";
    }
    void OnLyric(const char* lyric) {
        std::lock_guard<std::mutex> lock(mutex_);
        lyric_ = (lyric != nullptr) ? lyric : "";
    }
    void OnProgress(uint32_t position_ms, uint32_t duration_ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        position_ms_ = position_ms;
        duration_ms_ = duration_ms;
    }

private:
    std::mutex mutex_;
    std::string title_;
    std::string artist_;
    std::string lyric_;
    uint32_t position_ms_ = 0;
    uint32_t duration_ms_ = 0;
};

// ---------- 录音机 → RecorderManager（工单 16） ----------
// 业务内核（旁路采集/写盘/守卫/回放/语音态互斥）全部在 manager，本桥接只做
// 快照映射与命令转发；State 枚举数值与 RecorderState 逐一对齐（两侧静态断言）。
class DeviceRecorderSource : public RecorderSource {
public:
    RecorderSnapshot GetSnapshot() override {
        auto& m = RecorderManager::getInstance();
        RecorderSnapshot s;
        s.state = static_cast<RecorderState>(m.getState());
        if (s.state == RecorderState::kPlaying) {
            s.elapsed_ms = m.getPlaybackPosMs();
            s.total_ms = m.getPlaybackTotalMs();
            s.track_index = m.getPlayingIndex();
        } else {
            s.elapsed_ms = m.getElapsedMs();
            s.level = m.getLevel();
        }
        s.message = m.getLastMessage();
        s.sd_available = m.isSdAvailable();
        return s;
    }
    bool StartRecording(std::string* message) override {
        return RecorderManager::getInstance().startRecording(message);
    }
    void StopRecording() override { RecorderManager::getInstance().stopRecording(); }
    std::vector<RecordingEntry> ListRecordings() override {
        return RecorderManager::getInstance().listRecordings();
    }
    bool DeleteRecording(size_t index) override {
        return RecorderManager::getInstance().deleteRecording(index);
    }
    bool PlayRecording(size_t index, std::string* message) override {
        return RecorderManager::getInstance().playRecording(index, message);
    }
    void StopPlayback() override { RecorderManager::getInstance().stopPlayback(); }
};

// ---------- 备忘 → NVS JSON（工单 43：轻量待办清单，Q7 定稿语义） ----------
//
// 存储契约：ns "memo"，key "items"：JSON 数组 [{"c":"买牛奶","d":0}, ...]
//（d = 完成标记 0/1；插入序即显示序——备忘无时间字段不排序）。容量
// MemoModel::kMaxItems（8）；内容校验/格式化走 MemoModel（与备忘 App/主页
// 右列/控制面/Web 配置页同一契约实现）。
//
// 旧 memo 命名空间处置（工单 10 决策）：旧备忘数据已在工单 10 一次性迁移为
// 日程并 EraseKey("items")——本实现按工单 43 新规格重写，不与旧格式兼容
//（旧 key 已清空，无残留冲突；考古见工单 10 Comments）。
//
// 线程：MCP 协议线程 / httpd 任务 / UI 线程都会调用；互斥锁串行化读改写。
// 解析结果缓存 cache_（NvsCalendarStore 同款模式，工单 25 内存纪律）：
// List() 高频（主页 250ms 轮询签名比较），写路径全收敛本类，进程内缓存一致。
class NvsMemoStore : public MemoStore {
public:
    std::vector<MemoItem> List() override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!cache_valid_) {
            cache_ = LoadItemsLocked();
            cache_valid_ = true;
        }
        return cache_;
    }

    bool Add(const std::string& content) override {
        const std::string trimmed = MemoModel::TrimContent(content);
        std::lock_guard<std::mutex> lock(mutex_);
        if (!MemoModel::CanAdd(LoadItemsLocked(), trimmed.c_str())) {
            return false;  // 非法内容 / 已满 8 条（校验与四入口同一判据）
        }
        cJSON* arr = LoadJsonLocked();
        cJSON* item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "c", trimmed.c_str());
        cJSON_AddNumberToObject(item, "d", 0);
        cJSON_AddItemToArray(arr, item);
        const bool saved = SaveJsonLocked(arr);  // 工单 51：保存失败传播（审计 P2）
        cJSON_Delete(arr);
        cache_valid_ = false;
        return saved;
    }

    bool SetDone(size_t index, bool done) override {
        std::lock_guard<std::mutex> lock(mutex_);
        cJSON* arr = LoadJsonLocked();
        const int raw = RawIndexOfLocked(arr, index);
        if (raw < 0) {
            cJSON_Delete(arr);
            return false;
        }
        cJSON* item = cJSON_GetArrayItem(arr, raw);
        cJSON_ReplaceItemInObjectCaseSensitive(item, "d", cJSON_CreateBool(done));
        const bool saved = SaveJsonLocked(arr);  // 工单 51：保存失败传播（审计 P2）
        cJSON_Delete(arr);
        cache_valid_ = false;
        return saved;
    }

    bool RemoveAt(size_t index) override {
        std::lock_guard<std::mutex> lock(mutex_);
        cJSON* arr = LoadJsonLocked();
        const int raw = RawIndexOfLocked(arr, index);
        if (raw < 0) {
            cJSON_Delete(arr);
            return false;
        }
        cJSON_DeleteItemFromArray(arr, raw);
        const bool saved = SaveJsonLocked(arr);  // 工单 51：保存失败传播（审计 P2）
        cJSON_Delete(arr);
        cache_valid_ = false;
        return saved;
    }

    void Clear() override {
        std::lock_guard<std::mutex> lock(mutex_);
        Settings memo(MemoModel::kStoreNs, true);
        memo.EraseKey(MemoModel::kStoreKey);
        cache_valid_ = false;
    }

private:
    cJSON* LoadJsonLocked() {
        Settings memo(MemoModel::kStoreNs, false);
        const std::string s = memo.GetString(MemoModel::kStoreKey, "");
        cJSON* arr = s.empty() ? nullptr : cJSON_Parse(s.c_str());
        if (arr == nullptr || !cJSON_IsArray(arr)) {
            if (arr != nullptr) cJSON_Delete(arr);
            arr = cJSON_CreateArray();
        }
        return arr;
    }

    // 工单 51（审计 P2）：返回保存是否成功——旧实现 void，cJSON_PrintUnformatted
    // 失败（OOM）时 Add/SetDone/RemoveAt 仍返回 true（假成功、静默丢数据）。
    // Settings::SetString 内部为 ESP_ERROR_CHECK 失败即 abort（fail-fast，无
    // 静默路径）；本函数可传播的失败面 = 序列化 OOM。失败时缓存照旧失效，
    // 下次 List() 重读 NVS（真值以盘上为准，不缓存假象）。
    bool SaveJsonLocked(cJSON* arr) {
        char* s = cJSON_PrintUnformatted(arr);
        if (s == nullptr) {
            ESP_LOGE(TAG, "备忘序列化失败（OOM），本次修改未持久化");
            return false;
        }
        {
            Settings memo(MemoModel::kStoreNs, true);
            memo.SetString(MemoModel::kStoreKey, s);
        }
        cJSON_free(s);
        return true;
    }

    static bool ParseItem(const cJSON* item, MemoItem* out) {
        if (item == nullptr || !cJSON_IsObject(item)) {
            return false;
        }
        const cJSON* jc = cJSON_GetObjectItem(item, "c");
        if (jc == nullptr || !cJSON_IsString(jc) || jc->valuestring[0] == '\0') {
            return false;  // 无内容坏条目丢弃（与 List() 编号一致）
        }
        out->content = jc->valuestring;
        const cJSON* jd = cJSON_GetObjectItem(item, "d");
        out->done = (jd != nullptr && cJSON_IsTrue(jd));
        return true;
    }

    std::vector<MemoItem> LoadItemsLocked() {
        std::vector<MemoItem> items;
        cJSON* arr = LoadJsonLocked();
        const int n = cJSON_GetArraySize(arr);
        items.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            MemoItem item;
            if (ParseItem(cJSON_GetArrayItem(arr, i), &item)) {
                items.push_back(std::move(item));
            }
        }
        cJSON_Delete(arr);
        return items;
    }

    // List() 顺序下标 → raw 数组下标（坏条目不参与编号，与 List() 输出一致）
    int RawIndexOfLocked(cJSON* arr, size_t index) {
        const int n = cJSON_GetArraySize(arr);
        size_t valid = 0;
        for (int i = 0; i < n; ++i) {
            MemoItem item;
            if (ParseItem(cJSON_GetArrayItem(arr, i), &item)) {
                if (valid == index) {
                    return i;
                }
                ++valid;
            }
        }
        return -1;
    }

    std::mutex mutex_;
    std::vector<MemoItem> cache_;
    bool cache_valid_ = false;
};

// ---------- 英语打卡 → NVS（M1：ns="english" key="state"；纯文本 v1 状态） ----------
// 真机持久化包装：只新增 english/state 一个 NVS key，不改其它 App 的 key。
// 线程：页面 250ms 轮询 / MCP 协议线程 / 串口控制面都会访问；互斥锁串行化读改写。
// View/TodayTasks/Progress 的跨日计划重建只在内存发生（不写盘）；StartOrResume/
// SetGrade/SubmitAnswer/Advance 成功后保存。损坏/未知版本回退默认并记日志。
class NvsEnglishStore : public EnglishStore {
public:
    EnglishSnapshot View(int day_number) override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        return engine_.View(day_number);
    }
    EnglishSnapshot StartOrResume(int day_number) override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        const EnglishSnapshot s = engine_.StartOrResume(day_number);
        SaveLocked();
        return s;
    }
    bool SetGrade(int grade, int day_number) override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        const bool ok = engine_.SetGrade(grade, day_number);
        if (ok) SaveLocked();
        return ok;
    }
    bool SubmitAnswer(int option_index, int day_number) override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        const bool ok = engine_.SubmitAnswer(option_index, day_number);
        if (ok) SaveLocked();
        return ok;
    }
    bool Advance(int day_number) override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        const bool ok = engine_.Advance(day_number);
        if (ok) SaveLocked();
        return ok;
    }
    std::vector<EnglishTaskSummary> TodayTasks(int day_number) override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        return engine_.TodayTasks(day_number);
    }
    EnglishProgress Progress(int day_number) override {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        return engine_.Progress(day_number);
    }
    void ResetAll() override {
        std::lock_guard<std::mutex> lock(mutex_);
        engine_.ResetAll();
        Settings english(kStoreNs, true);
        english.EraseKey(kStoreKey);
        cache_valid_ = false;
    }

private:
    static constexpr const char* kStoreNs = "english";
    static constexpr const char* kStoreKey = "state";

    void EnsureLoadedLocked() {
        if (cache_valid_) return;
        Settings english(kStoreNs, false);
        const std::string data = english.GetString(kStoreKey, "");
        if (!data.empty() && !engine_.Deserialize(data)) {
            ESP_LOGW(TAG, "english state invalid/version mismatch, fallback to default");
            engine_.ResetAll();
        }
        cache_valid_ = true;
    }

    void SaveLocked() {
        const std::string data = engine_.Serialize();
        if (data.size() > static_cast<size_t>(EnglishLearningEngine::kStateMaxBytes)) {
            ESP_LOGW(TAG, "english state size %u exceeds budget %d",
                     static_cast<unsigned>(data.size()), EnglishLearningEngine::kStateMaxBytes);
        }
        Settings english(kStoreNs, true);
        english.SetString(kStoreKey, data);
    }

    std::mutex mutex_;
    EnglishLearningEngine engine_;
    bool cache_valid_ = false;
};

}  // namespace

LogSink* DeviceLog() { static EspLogSink instance; return &instance; }
SettingsStore* DeviceSettings() { static NvsSettingsStore instance; return &instance; }
WeatherProvider* DeviceWeather() { return &QWeatherClient::Instance(); }
CalendarStore* DeviceCalendar() { static NvsCalendarStore instance; return &instance; }
MemoStore* DeviceMemo() { static NvsMemoStore instance; return &instance; }
EnglishStore* DeviceEnglish() { static NvsEnglishStore instance; return &instance; }
AudioControl* DeviceAudio() { static DeviceAudioControl instance; return &instance; }
ClockProvider* DeviceClock() { static DeviceClockProvider instance; return &instance; }
BatteryProvider* DeviceBattery() { static DeviceBatteryProvider instance; return &instance; }
EnvSensorProvider* DeviceEnv() {
    static DeviceEnvSensor instance;
    instance.Start();  // 幂等：首次调用起后台采样任务（I2C 不占显示锁）
    return &instance;
}
PomodoroSource* DevicePomodoro() { static DevicePomodoroSource instance; return &instance; }
MusicSource* DeviceMusic() { static DeviceMusicSource instance; return &instance; }
MusicFeed* DeviceMusicFeed() { static MusicFeedBridge instance; return &instance; }
RecorderSource* DeviceRecorder() { static DeviceRecorderSource instance; return &instance; }
SystemControl* DeviceSystem() { static DeviceSystemControl instance; return &instance; }
WebConfigControl* DeviceWebConfig() { static DeviceWebConfigControl instance; return &instance; }

void DeviceSystemBind(CustomLcdDisplay* display, UiRouter* router, PageRegistry* registry) {
    static_cast<DeviceSystemControl*>(DeviceSystem())->Bind(display, router, registry);
}

ChatFeed* DeviceChatFeed() { static ChatFeedBridge instance; return &instance; }

// 桥接入口 → ChatFeedBridge 单例（custom_lcd_display.cc 调用）
void ChatFeedOnMessage(const char* role, const char* content) {
    static_cast<ChatFeedBridge*>(DeviceChatFeed())->OnMessage(role, content);
}
void ChatFeedOnEmotion(const char* emotion) {
    static_cast<ChatFeedBridge*>(DeviceChatFeed())->OnEmotion(emotion);
}
void ChatFeedOnClear() {
    static_cast<ChatFeedBridge*>(DeviceChatFeed())->OnClear();
}

// 桥接入口 → MusicFeedBridge 单例（custom_lcd_display.cc SetMusic* 调用，工单 15）
void MusicFeedOnInfo(const char* title, const char* artist) {
    static_cast<MusicFeedBridge*>(DeviceMusicFeed())->OnInfo(title, artist);
}
void MusicFeedOnLyric(const char* lyric) {
    static_cast<MusicFeedBridge*>(DeviceMusicFeed())->OnLyric(lyric);
}
void MusicFeedOnProgress(uint32_t position_ms, uint32_t duration_ms) {
    static_cast<MusicFeedBridge*>(DeviceMusicFeed())->OnProgress(position_ms, duration_ms);
}

// 工单 25：boot 基线归因打点（固定签名 "HeapProbe <phase>"）。
// internal = MALLOC_CAP_INTERNAL（MCP/TLS/DMA 稳定工作的受限资源，20KB 安全线
// 的量纲，见工单 19）；minimal 为 boot 以来历史最低（esp heap_caps 免费维护）。
void LogHeapProbe(const char* phase) {
    const size_t free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t min_int = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    const size_t largest_int = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    const size_t free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "HeapProbe %s: internal free=%u minimal=%u largest=%u psram free=%u",
             phase, static_cast<unsigned>(free_int), static_cast<unsigned>(min_int),
             static_cast<unsigned>(largest_int), static_cast<unsigned>(free_psram));
}

}  // namespace host
}  // namespace rlcd_ui
