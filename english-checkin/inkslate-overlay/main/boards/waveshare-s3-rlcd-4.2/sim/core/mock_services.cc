#include "sim/core/mock_services.h"

// 阶段 1 纯逻辑测试（run_sim_tests.ps1）不依赖 LVGL 直编本文件；表情图映射
// （lv_image_dsc_t C 数组）仅在 LVGL 可用时编译（CMake 各目标），否则
// GetEmotionImage 返回 nullptr（页面自动退化为纯文字呈现，行为契约不变）。
#if defined(__has_include)
#if __has_include(<lvgl.h>)
#include <lvgl.h>
#define RLCD_SIM_MOCK_HAS_LVGL 1
#endif
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "sim/core/pic_fixtures.h"      // 图片浏览 fixture（工单 17，编译期 JPEG C 数组）
#include "ui/apps/calendar_model.h"  // List() 排序契约唯一实现（工单 10）
#include "ui/apps/memo_model.h"      // 备忘校验/容量契约唯一实现（工单 43）

namespace rlcd_sim {

// ==================== MockSettings ====================

std::string MockSettings::MakeKey(const char* ns, const char* key) {
    return std::string(ns ? ns : "") + "\x1f" + (key ? key : "");
}

std::string MockSettings::GetString(const char* ns, const char* key, const std::string& default_value) {
    auto it = string_map_.find(MakeKey(ns, key));
    return it == string_map_.end() ? default_value : it->second;
}

void MockSettings::SetString(const char* ns, const char* key, const std::string& value) {
    string_map_[MakeKey(ns, key)] = value;
}

int32_t MockSettings::GetInt(const char* ns, const char* key, int32_t default_value) {
    auto it = int_map_.find(MakeKey(ns, key));
    return it == int_map_.end() ? default_value : it->second;
}

void MockSettings::SetInt(const char* ns, const char* key, int32_t value) {
    int_map_[MakeKey(ns, key)] = value;
}

bool MockSettings::GetBool(const char* ns, const char* key, bool default_value) {
    auto it = bool_map_.find(MakeKey(ns, key));
    return it == bool_map_.end() ? default_value : it->second;
}

void MockSettings::SetBool(const char* ns, const char* key, bool value) {
    bool_map_[MakeKey(ns, key)] = value;
}

// ==================== MockClock ====================

MockClock::MockClock(uint32_t initial_millis) : millis_(initial_millis) {}

uint32_t MockClock::Millis() { return millis_; }

int64_t MockClock::UnixSeconds() {
    if (unix_override_ >= 0) {
        return unix_override_;
    }
    return static_cast<int64_t>(std::time(nullptr));
}

bool MockClock::GetLocalTime(struct tm* out) {
    if (out == nullptr) {
        return false;
    }
    int64_t secs = UnixSeconds();
    std::time_t t = static_cast<std::time_t>(secs);
#if defined(_WIN32)
    return localtime_s(out, &t) == 0;
#else
    return localtime_r(&t, out) != nullptr;
#endif
}

bool MockClock::IsTimeSynced() { return synced_; }

void MockClock::Advance(uint32_t delta_ms) { millis_ += delta_ms; }
void MockClock::SetMillis(uint32_t millis) { millis_ = millis; }
void MockClock::SetUnixSeconds(int64_t seconds) { unix_override_ = seconds; }
void MockClock::SetTimeSynced(bool synced) { synced_ = synced; }

// ==================== MockBattery ====================

int MockBattery::GetLevelPercent() { return level_; }
bool MockBattery::IsCharging() { return charging_; }

void MockBattery::Set(int level_percent, bool charging) {
    level_ = level_percent;
    charging_ = charging;
}

// ==================== MockEnv（工单 35 状态栏温湿度） ====================

bool MockEnv::GetTempHumidity(float* temp_c, float* humidity_percent) {
    if (!valid_) return false;
    if (temp_c != nullptr) *temp_c = temp_;
    if (humidity_percent != nullptr) *humidity_percent = humidity_;
    return true;
}

// ==================== MockWeather ====================

MockWeather::MockWeather() {
    // 默认假数据：含边界样例（体感比实况低 8 度、UV 无数据、湿度饱和）
    now_.city = "上海市";
    now_.text = "多云";
    now_.temp_c = 12.0f;
    now_.feels_like_c = 4.0f;
    now_.humidity_percent = 100;  // 边界：饱和湿度
    now_.uv_index = -1;           // 边界：无数据
    now_.wind_dir = "东北风";
    now_.wind_speed_kmh = 33.0f;
    now_.sunrise = "06:32";
    now_.sunset = "16:51";
    now_.update_time = "08:00";   // "HH:MM"（设备解析 v7 obsTime 同形态）
    now_.valid = true;
    now_.icon_code = 101;         // 多云
    now_.fetched_unix = 0;        // 未知时刻 → 页面按 update_time 展示，不误报缓存
    // 工单 53：三字段默认假数据（量级 sane：气压 ~1000hPa / 能见度 km / 云量 %）
    now_.pressure_hpa = 1013;
    now_.visibility_km = 16;
    now_.cloud_percent = 40;
    // 工单 59 R2：归因透传默认假数据 = 规范实践形态（票 59 R2 批注口径 "By
    // QWeather"；metadata 文档"数据提供方名称"合法形态）——现网证据 URL 形态
    // 的对照渲染见 evidence/t59/round2 验收页（两形态同一渲染式，位置按最长预算）
    now_.attribution = "QWeather";

    // 默认 5 日预报（今天 + 未来 4 天；6 类图标覆盖 5 类 + 混合归并样例：
    // 雷阵雨→雨、雨夹雪→雪；含 -9° 极寒边界）
    rlcd_ui::WeatherForecastDay d1;
    d1.year = 2026; d1.month = 12; d1.day = 5;
    d1.text_day = "多云"; d1.temp_min_c = 8.0f; d1.temp_max_c = 14.0f; d1.icon_code = 101;
    rlcd_ui::WeatherForecastDay d2;
    d2.year = 2026; d2.month = 12; d2.day = 6;
    d2.text_day = "晴"; d2.temp_min_c = 5.0f; d2.temp_max_c = 13.0f; d2.icon_code = 100;
    rlcd_ui::WeatherForecastDay d3;
    d3.year = 2026; d3.month = 12; d3.day = 7;
    d3.text_day = "雷阵雨"; d3.temp_min_c = 9.0f; d3.temp_max_c = 15.0f; d3.icon_code = 302;
    rlcd_ui::WeatherForecastDay d4;
    d4.year = 2026; d4.month = 12; d4.day = 8;
    d4.text_day = "雨夹雪"; d4.temp_min_c = -9.0f; d4.temp_max_c = 2.0f; d4.icon_code = 404;
    rlcd_ui::WeatherForecastDay d5;
    d5.year = 2026; d5.month = 12; d5.day = 9;
    d5.text_day = "雾"; d5.temp_min_c = 1.0f; d5.temp_max_c = 9.0f; d5.icon_code = 501;
    forecast_ = {d1, d2, d3, d4, d5};

    // 工单 44：默认 24h 逐小时数据（0 时起 24 条；日变化温度曲线含零下段 +
    // 午后降水概率带，折线图/降水柱/最高最低标注/时间标签全要素可见）
    static const float kTemps[24] = {4, 3, 3, 2, 2, 3, 5, 8, 10, 12, 13, 14,
                                     15, 15, 14, 12, 11, 10, 9, 8, 7, 6, 5, 5};
    static const int kPops[24] = {0, 0, 0, 0, 0, 0, 0, 10, 20, 30, 50, 70,
                                  90, 80, 60, 40, 20, 10, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 24; ++i) {
        rlcd_ui::WeatherHour h;
        h.hour = i;
        h.temp_c = kTemps[i];
        h.pop = kPops[i];
        h.icon_code = (kPops[i] >= 50) ? 305 : 101;  // 强降水段 → 雨图标码
        h.text = (kPops[i] >= 50) ? "小雨" : "多云";
        hourly_.push_back(h);
    }
}

void MockWeather::SetNow(const rlcd_ui::WeatherNow& now) { now_ = now; }

void MockWeather::SetForecast(const std::vector<rlcd_ui::WeatherForecastDay>& forecast) {
    forecast_ = forecast;
}

void MockWeather::SetHourly(const std::vector<rlcd_ui::WeatherHour>& hourly) {
    hourly_ = hourly;
}

void MockWeather::SetOnRefreshRequest(std::function<void()> cb) { on_refresh_ = std::move(cb); }

rlcd_ui::WeatherNow MockWeather::GetNow() { return now_; }

std::vector<rlcd_ui::WeatherForecastDay> MockWeather::GetForecast() { return forecast_; }

std::vector<rlcd_ui::WeatherHour> MockWeather::GetHourly() { return hourly_; }

void MockWeather::RequestRefresh() {
    ++refresh_count_;
    if (on_refresh_) {
        on_refresh_();
    }
}

void MockWeather::SetCity(const std::string& city) { now_.city = city; }

// ==================== MockCalendar ====================

MockCalendar::MockCalendar() {
    // 默认假日程：全天条目 + 定时条目混合，覆盖"过去/今天/未来"三类日期
    rlcd_ui::CalendarEvent e1;
    e1.year = 2026; e1.month = 12; e1.day = 5;
    e1.hour = 9; e1.minute = 0;
    e1.content = "晨会（定时样例）";
    rlcd_ui::CalendarEvent e2;
    e2.year = 2026; e2.month = 12; e2.day = 5;
    e2.hour = -1; e2.minute = -1;
    e2.content = "大雪节气（全天样例）";
    rlcd_ui::CalendarEvent e3;
    e3.year = 2026; e3.month = 12; e3.day = 7;
    e3.hour = 14; e3.minute = 30;
    e3.content = "牙医预约（未来样例）";
    events_ = {e1, e2, e3};
    SortEvents(&events_);
}

std::vector<rlcd_ui::CalendarEvent> MockCalendar::List() {
    std::vector<rlcd_ui::CalendarEvent> out = events_;
    SortEvents(&out);
    return out;
}

bool MockCalendar::Add(const rlcd_ui::CalendarEvent& event) {
    events_.push_back(event);
    SortEvents(&events_);
    return true;
}

bool MockCalendar::RemoveAt(size_t index) {
    std::vector<rlcd_ui::CalendarEvent> sorted = List();
    if (index >= sorted.size()) {
        return false;
    }
    const auto& target = sorted[index];
    auto it = std::find_if(events_.begin(), events_.end(),
                           [&target](const rlcd_ui::CalendarEvent& e) {
                               return e.year == target.year && e.month == target.month &&
                                      e.day == target.day && e.hour == target.hour &&
                                      e.minute == target.minute && e.content == target.content;
                           });
    if (it == events_.end()) {
        return false;
    }
    events_.erase(it);
    return true;
}

void MockCalendar::Clear() { events_.clear(); }

void MockCalendar::SetEvents(const std::vector<rlcd_ui::CalendarEvent>& events) {
    events_ = events;
    SortEvents(&events_);
}

void MockCalendar::SortEvents(std::vector<rlcd_ui::CalendarEvent>* events) {
    // 与真机 NvsCalendarStore 共用 CalendarModel::SortEvents（services.h List()
    // "按日期+时间升序，全天排当天末尾"契约的唯一实现，避免两端语义漂移）
    rlcd_ui::CalendarModel::SortEvents(events);
}

// ==================== MockAudio ====================
// 工单 06：连接到 MockChatFeed 后，ToggleChat 启动/打断脚本化演示对话，
// IsChatActive 反映对话状态机（不再用独立 bool）；未连接时保持旧行为
// （独立开关，供 test_sim_core.cc 的 MockAudio 单元断言）。

int MockAudio::GetVolume() { return volume_; }

void MockAudio::SetVolume(int volume) {
    volume_ = volume < 0 ? 0 : (volume > 100 ? 100 : volume);
}

void MockAudio::ToggleChat() {
    ++toggle_count_;
    if (chat_ != nullptr) {
        chat_->ToggleByUser();
    } else {
        chat_active_ = !chat_active_;
    }
}

void MockAudio::AbortSpeaking() {
    ++abort_count_;
    if (chat_ != nullptr) {
        chat_->AbortDemo();
    }
}

bool MockAudio::IsChatActive() {
    if (chat_ != nullptr) {
        return chat_->GetState() != rlcd_ui::ChatState::kIdle;
    }
    return chat_active_;
}

// 表情图符号声明必须在匿名命名空间之外（C 链接）：放在匿名命名空间内会被赋予
// 内部链接并名字修饰，Linux/GCC 链接不到 .c 里定义的 C 符号（Windows 基线未暴露；
// 宿主渲染测试移植性修复，2026-12-28）。定义来自 xiaozhi-fonts 编译期 C 数组。
#if defined(RLCD_SIM_MOCK_HAS_LVGL)
extern "C" {
extern const lv_image_dsc_t emoji_1f636_32;  // neutral
extern const lv_image_dsc_t emoji_1f642_32;  // happy
extern const lv_image_dsc_t emoji_1f606_32;  // laughing
extern const lv_image_dsc_t emoji_1f602_32;  // funny
extern const lv_image_dsc_t emoji_1f614_32;  // sad
extern const lv_image_dsc_t emoji_1f620_32;  // angry
extern const lv_image_dsc_t emoji_1f62d_32;  // crying
extern const lv_image_dsc_t emoji_1f60d_32;  // loving
extern const lv_image_dsc_t emoji_1f633_32;  // embarrassed
extern const lv_image_dsc_t emoji_1f62f_32;  // surprised
extern const lv_image_dsc_t emoji_1f631_32;  // shocked
extern const lv_image_dsc_t emoji_1f914_32;  // thinking
extern const lv_image_dsc_t emoji_1f609_32;  // winking
extern const lv_image_dsc_t emoji_1f60e_32;  // cool
extern const lv_image_dsc_t emoji_1f60c_32;  // relaxed
extern const lv_image_dsc_t emoji_1f924_32;  // delicious
extern const lv_image_dsc_t emoji_1f618_32;  // kissy
extern const lv_image_dsc_t emoji_1f60f_32;  // confident
extern const lv_image_dsc_t emoji_1f634_32;  // sleepy
extern const lv_image_dsc_t emoji_1f61c_32;  // silly
extern const lv_image_dsc_t emoji_1f644_32;  // confused
}
#endif

// ==================== MockChatFeed ====================
namespace {
// 脚本化演示对话时间线（9 秒一轮；模拟 ASR→LLM→TTS 全流程）。纯数据，无 LVGL 依赖。
constexpr MockChatFeed::DemoStep kDemoScript[] = {
    {0,    rlcd_ui::ChatState::kConnecting, "neutral",  nullptr,     nullptr},
    {800,  rlcd_ui::ChatState::kListening,  "neutral",  nullptr,     nullptr},
    {2000, rlcd_ui::ChatState::kListening,  "neutral",  "user",      "今天天气怎么样？"},
    {2600, rlcd_ui::ChatState::kThinking,   "thinking", nullptr,     nullptr},
    {3800, rlcd_ui::ChatState::kSpeaking,   "happy",    "assistant", "上海今天多云，12℃，体感只有 4℃，出门记得穿厚外套哦。"},
    {6200, rlcd_ui::ChatState::kSpeaking,   "laughing", "assistant", "对了，明天有小雨，记得带伞，别学我上次淋成落汤鸡。"},
    {9000, rlcd_ui::ChatState::kIdle,       "neutral",  nullptr,     nullptr},
};
constexpr size_t kDemoStepCount = sizeof(kDemoScript) / sizeof(kDemoScript[0]);

#if defined(RLCD_SIM_MOCK_HAS_LVGL)
struct EmojiEntry {
    const char* name;
    const lv_image_dsc_t* dsc;
};
const EmojiEntry kEmojiMap[] = {
    {"neutral", &emoji_1f636_32},   {"happy", &emoji_1f642_32},
    {"laughing", &emoji_1f606_32},  {"funny", &emoji_1f602_32},
    {"sad", &emoji_1f614_32},       {"angry", &emoji_1f620_32},
    {"crying", &emoji_1f62d_32},    {"loving", &emoji_1f60d_32},
    {"embarrassed", &emoji_1f633_32}, {"surprised", &emoji_1f62f_32},
    {"shocked", &emoji_1f631_32},   {"thinking", &emoji_1f914_32},
    {"winking", &emoji_1f609_32},   {"cool", &emoji_1f60e_32},
    {"relaxed", &emoji_1f60c_32},   {"delicious", &emoji_1f924_32},
    {"kissy", &emoji_1f618_32},     {"confident", &emoji_1f60f_32},
    {"sleepy", &emoji_1f634_32},    {"silly", &emoji_1f61c_32},
    {"confused", &emoji_1f644_32},
};
#endif  // RLCD_SIM_MOCK_HAS_LVGL
}  // namespace

rlcd_ui::ChatState MockChatFeed::GetState() { return state_; }

std::string MockChatFeed::GetEmotion() { return emotion_; }

std::vector<rlcd_ui::ChatMessage> MockChatFeed::GetMessages() { return messages_; }

const void* MockChatFeed::GetEmotionImage(const char* emotion) {
#if defined(RLCD_SIM_MOCK_HAS_LVGL)
    if (emotion == nullptr) return nullptr;
    for (const auto& entry : kEmojiMap) {
        if (std::strcmp(entry.name, emotion) == 0) {
            return entry.dsc;
        }
    }
#else
    (void)emotion;
#endif
    return nullptr;
}

void MockChatFeed::SetState(rlcd_ui::ChatState state) {
    state_ = state;
    demo_running_ = false;  // 手动接管，停掉脚本
}

void MockChatFeed::SetEmotion(const std::string& emotion) { emotion_ = emotion; }

void MockChatFeed::PushMessage(const std::string& role, const std::string& text) {
    messages_.push_back(rlcd_ui::ChatMessage{role, text});
    // 容量截断（与真机 ChatFeedBridge 的 kMaxMessages 对齐）
    while (messages_.size() > 12) {
        messages_.erase(messages_.begin());
    }
}

void MockChatFeed::Clear() { messages_.clear(); }

void MockChatFeed::StartDemo() {
    messages_.clear();
    demo_running_ = true;
    demo_step_ = 0;
    demo_t0_ = last_tick_ms_;
    state_ = kDemoScript[0].state;
    emotion_ = kDemoScript[0].emotion;
}

void MockChatFeed::AbortDemo() {
    if (!demo_running_) {
        return;
    }
    demo_running_ = false;
    state_ = rlcd_ui::ChatState::kIdle;  // 打断对齐真机：AbortSpeaking → idle
    emotion_ = "neutral";
}

void MockChatFeed::ToggleByUser() {
    // idle → 启动演示对话；进行中 → 打断（对齐真机 ToggleChatState 语义）
    if (state_ == rlcd_ui::ChatState::kIdle) {
        StartDemo();
    } else {
        AbortDemo();
    }
}

void MockChatFeed::ApplyDemoStep(const DemoStep& step) {
    state_ = step.state;
    emotion_ = step.emotion;
    if (step.role != nullptr && step.text != nullptr) {
        PushMessage(step.role, step.text);
    }
}

void MockChatFeed::Tick(uint32_t now_ms) {
    last_tick_ms_ = now_ms;
    if (!demo_running_) {
        return;
    }
    const uint32_t elapsed = now_ms - demo_t0_;
    while (demo_step_ < kDemoStepCount && elapsed >= kDemoScript[demo_step_].at_ms) {
        ApplyDemoStep(kDemoScript[demo_step_]);
        ++demo_step_;
    }
    if (demo_step_ >= kDemoStepCount) {
        demo_running_ = false;  // 脚本放完，停在 idle
    }
}

// ==================== MockPomodoro（工单 13） ====================

MockPomodoro::MockPomodoro(rlcd_ui::ClockProvider* clock) : clock_(clock) {}

uint32_t MockPomodoro::NowMs() const {
    return clock_ != nullptr ? clock_->Millis() : 0;
}

void MockPomodoro::Tick() {
    if (state_ != rlcd_ui::PomodoroState::kCounting) {
        return;
    }
    // int32 差值：Mock 时钟 uint32 回绕安全（±24 天窗口内有效）
    const int32_t diff = static_cast<int32_t>(deadline_ms_ - NowMs());
    if (diff > 0) {
        remaining_ms_ = diff;
        return;
    }
    // 自然到点：归零 + 结束回调恰好一次（对位设备 PomodoroTask 到 0 的行为）
    state_ = rlcd_ui::PomodoroState::kIdle;
    remaining_ms_ = 0;
    ++finished_count_;
    if (on_finished_) {
        on_finished_();
    }
}

rlcd_ui::PomodoroSnapshot MockPomodoro::GetSnapshot() {
    Tick();
    rlcd_ui::PomodoroSnapshot s;
    s.state = state_;
    s.minutes = minutes_;
    s.white_noise_enabled = noise_enabled_;
    if (state_ == rlcd_ui::PomodoroState::kIdle) {
        s.remaining_seconds = 0;
        s.total_seconds = 0;
    } else {
        s.remaining_seconds = (remaining_ms_ + 999) / 1000;  // 整秒口径（ceil，与设备递减一致）
        s.total_seconds = minutes_ * 60;
    }
    return s;
}

bool MockPomodoro::Start(int minutes, bool white_noise) {
    Tick();  // 先结算旧轮（若已自然到点，结束回调照常触发）
    minutes_ = minutes;
    noise_enabled_ = white_noise;
    remaining_ms_ = minutes * 60 * 1000;
    deadline_ms_ = NowMs() + static_cast<uint32_t>(remaining_ms_);
    state_ = rlcd_ui::PomodoroState::kCounting;
    ++start_count_;
    return true;
}

void MockPomodoro::Stop() {
    if (state_ == rlcd_ui::PomodoroState::kIdle) {
        return;  // 对位 manager::stop 的 IDLE 早退
    }
    state_ = rlcd_ui::PomodoroState::kIdle;
    remaining_ms_ = 0;
}

void MockPomodoro::TogglePause() {
    Tick();
    if (state_ == rlcd_ui::PomodoroState::kCounting) {
        state_ = rlcd_ui::PomodoroState::kPaused;  // remaining_ms_ 已由 Tick 冻结
    } else if (state_ == rlcd_ui::PomodoroState::kPaused) {
        deadline_ms_ = NowMs() + static_cast<uint32_t>(remaining_ms_);
        state_ = rlcd_ui::PomodoroState::kCounting;
    }
}

bool MockPomodoro::WhiteNoiseAvailable() { return sd_available_; }

void MockPomodoro::SetOnFinished(std::function<void()> callback) {
    on_finished_ = std::move(callback);
}

// ==================== MockMusicSource（工单 15） ====================
//
// 内核 = MusicEngine（与真机 MusicPlayer 同一状态机）；本 Mock 只做三件事：
// 1. 惰性走时（MockClock 差值 → engine.Tick，到点自动 OnTrackEnded 按模式切曲）；
// 2. 确定性时长注入（180s + 序号×15s，对位真机"打开文件后测定"）；
// 3. 无卡降级/让路注入面。

namespace {
// 默认曲目列表（浏览器走查样例：中英混排 + 长名截断 + 双扩展名）
const char* kDefaultMusicTracks[] = {
    "/sdcard/music/夜曲.mp3",
    "/sdcard/music/稻香.mp3",
    "/sdcard/music/晴天.wav",
    "/sdcard/music/七里香.mp3",
    "/sdcard/music/发如雪.mp3",
    "/sdcard/music/very long track name for truncation test.mp3",
};
}  // namespace

MockMusicSource::MockMusicSource(rlcd_ui::ClockProvider* clock) : clock_(clock) {
    engine_.SetTracks(std::vector<std::string>(
        kDefaultMusicTracks,
        kDefaultMusicTracks + sizeof(kDefaultMusicTracks) / sizeof(kDefaultMusicTracks[0])));
}

uint32_t MockMusicSource::NowMs() const {
    return clock_ != nullptr ? clock_->Millis() : 0;
}

void MockMusicSource::ApplyDuration() {
    // 确定性时长：180s + 播放序号×15s（渲染断言/走查可预期）
    const int idx = engine_.playing_index();
    engine_.SetTrackDuration(idx >= 0 ? 180000u + static_cast<uint32_t>(idx) * 15000u : 0u);
}

void MockMusicSource::Tick() {
    const uint32_t now = NowMs();
    if (!ticked_once_) {
        ticked_once_ = true;
        last_tick_ms_ = now;
        return;
    }
    const uint32_t delta = now - last_tick_ms_;  // uint32 差值回绕安全
    last_tick_ms_ = now;
    if (delta == 0) {
        return;
    }
    engine_.Tick(delta);
    // 到点自动切曲/停止（对位真机解码任务 EOF → OnTrackEnded）：
    // 一次 Tick 可能跨多首（拨钟加速），循环结算到未溢出为止
    while (engine_.state() == rlcd_ui::LocalMusicState::kPlaying && !engine_.yielded() &&
           engine_.duration_ms() > 0 &&
           engine_.position_ms() >= engine_.duration_ms()) {
        engine_.OnTrackEnded();
        if (engine_.state() == rlcd_ui::LocalMusicState::kPlaying) {
            ApplyDuration();
        }
    }
}

rlcd_ui::LocalMusicSnapshot MockMusicSource::GetSnapshot() {
    Tick();
    return engine_.GetSnapshot();
}

std::vector<std::string> MockMusicSource::ListTracks() {
    Tick();
    if (!sd_ready_) {
        engine_.SetTracks({});  // 无卡：列表清空（对位真机扫描失败）
        return {};
    }
    return engine_.tracks();
}

bool MockMusicSource::SdReady() { return sd_ready_; }

void MockMusicSource::PlayAt(size_t index) {
    Tick();
    if (engine_.PlayAt(static_cast<int>(index))) {
        ApplyDuration();
        ++play_count_;
    }
}

void MockMusicSource::TogglePause() {
    Tick();
    engine_.TogglePause();
}

void MockMusicSource::Next() {
    Tick();
    const int before = engine_.playing_index();
    engine_.NextManual();
    if (engine_.playing_index() != before || engine_.state() == rlcd_ui::LocalMusicState::kPlaying) {
        ApplyDuration();
    }
}

void MockMusicSource::Stop() {
    Tick();
    engine_.Stop();
}

void MockMusicSource::MoveSelection(int delta) {
    Tick();
    engine_.MoveSelection(delta);
}

rlcd_ui::MusicPlayMode MockMusicSource::GetMode() { return engine_.mode(); }

void MockMusicSource::SetMode(rlcd_ui::MusicPlayMode mode) { engine_.SetMode(mode); }

bool MockMusicSource::DeleteAt(size_t index) {
    Tick();
    if (engine_.RemoveTrackAt(index)) {
        ++delete_count_;
        return true;
    }
    return false;
}

void MockMusicSource::SetSdReady(bool ready) {
    sd_ready_ = ready;
    if (!ready) {
        engine_.Stop();
        engine_.SetTracks({});
    } else if (engine_.track_count() == 0) {
        engine_.SetTracks(std::vector<std::string>(
            kDefaultMusicTracks,
            kDefaultMusicTracks + sizeof(kDefaultMusicTracks) / sizeof(kDefaultMusicTracks[0])));
    }
}

void MockMusicSource::SetYielded(bool yielded) {
    Tick();
    engine_.SetYielded(yielded);
}

void MockMusicSource::SetTracks(const std::vector<std::string>& tracks) {
    Tick();
    engine_.SetTracks(tracks);
    if (engine_.state() == rlcd_ui::LocalMusicState::kPlaying) {
        ApplyDuration();
    }
}

// ==================== MockMusicFeed（工单 15） ====================
//
// 脚本化推流演示时间线（对位真机 PlayMusicFromUrl → MusicPlaybackTask）：
// 40 秒一轮，歌词 5 段每 8 秒滚动（三行窗口），进度线性增长；
// 自然结束 → active=false + on_ended（SimApp 接线 GoBack，对位 SwitchToWeatherPage）。

namespace {
struct StreamLyricStep {
    uint32_t at_ms;
    const char* prev;
    const char* cur;
    const char* next;
};

constexpr uint32_t kStreamDemoDurationMs = 40000;

const StreamLyricStep kStreamScript[] = {
    {0,     "",                 "故事的小黄花",       "从出生那年就飘着"},
    {8000,  "故事的小黄花",     "从出生那年就飘着",   "童年的荡秋千"},
    {16000, "从出生那年就飘着", "童年的荡秋千",       "随记忆一直晃到现在"},
    {24000, "童年的荡秋千",     "随记忆一直晃到现在", "Re So So Si Do Si La"},
    {32000, "随记忆一直晃到现在", "Re So So Si Do Si La", "So La Si"},
};
}  // namespace

rlcd_ui::MusicStreamSnapshot MockMusicFeed::GetStream() {
    rlcd_ui::MusicStreamSnapshot s;
    s.active = active_;
    s.title = title_;
    s.artist = artist_;
    s.lyric = lyric_;
    s.position_ms = position_ms_;
    s.duration_ms = duration_ms_;
    return s;
}

void MockMusicFeed::SetStream(bool active, const std::string& title, const std::string& artist) {
    demo_running_ = false;  // 手动注入停掉脚本（MockChatFeed::SetState 同款语义）
    active_ = active;
    title_ = title;
    artist_ = artist;
}

void MockMusicFeed::SetLyric(const std::string& raw) { lyric_ = raw; }

void MockMusicFeed::SetProgress(uint32_t position_ms, uint32_t duration_ms) {
    position_ms_ = position_ms;
    duration_ms_ = duration_ms;
}

void MockMusicFeed::Clear() {
    demo_running_ = false;
    active_ = false;
    title_.clear();
    artist_.clear();
    lyric_.clear();
    position_ms_ = 0;
    duration_ms_ = 0;
}

void MockMusicFeed::StartStreamDemo() {
    // 对位真机 PlayMusicFromUrl：置 active + 曲目信息 + 进度清零（歌词由脚本推进）
    active_ = true;
    title_ = "晴天";
    artist_ = "周杰伦";
    lyric_ = "";
    position_ms_ = 0;
    duration_ms_ = kStreamDemoDurationMs;
    demo_running_ = true;
    demo_t0_ = 0;  // 首个 Tick 以当前时刻为起点
    ++demo_start_count_;
}

void MockMusicFeed::StopStreamDemo() {
    // 对位真机 StopMusicPlayback：立即 inactive；用户打断不触发 on_ended
    if (demo_running_) {
        demo_running_ = false;
        active_ = false;
        lyric_.clear();
        position_ms_ = 0;
    }
}

void MockMusicFeed::Tick(uint32_t now_ms) {
    if (!demo_running_) {
        return;
    }
    if (demo_t0_ == 0) {
        demo_t0_ = now_ms;
    }
    const uint32_t elapsed = now_ms - demo_t0_;
    if (elapsed >= kStreamDemoDurationMs) {
        // 自然结束（对位真机播放完成：清歌词 + active=false + SwitchToWeatherPage）
        demo_running_ = false;
        active_ = false;
        lyric_.clear();
        position_ms_ = 0;
        if (on_ended_ != nullptr) {
            on_ended_();
        }
        return;
    }
    position_ms_ = elapsed;
    // 歌词三行窗口：取当前时间命中的脚本段
    const StreamLyricStep* step = &kStreamScript[0];
    for (const auto& s : kStreamScript) {
        if (elapsed >= s.at_ms) {
            step = &s;
        }
    }
    std::string combined = std::string(step->prev);
    combined += "\n";
    combined += step->cur;
    combined += "\n";
    combined += step->next;
    lyric_ = combined;
}

// ==================== MockRecorder（工单 16） ====================
// Mock 时钟驱动的假录音引擎；语义对位真机 RecorderManager（守卫链/暂停策略/
// 上限收尾/回放互斥），断言见 sim/tests/test_sim_core.cc TestMockRecorder。

MockRecorder::MockRecorder(rlcd_ui::ClockProvider* clock) : clock_(clock) {
    last_tick_ms_ = NowMs();
}

uint32_t MockRecorder::NowMs() const {
    return clock_ != nullptr ? clock_->Millis() : 0;
}

void MockRecorder::SetChatPaused(bool paused) {
    if (chat_paused_ == paused) {
        return;
    }
    Tick();  // 先结算已走时再切换暂停（冻结边界不吞时间）
    chat_paused_ = paused;
    last_tick_ms_ = NowMs();
}

void MockRecorder::Tick() {
    const uint32_t now = NowMs();
    if (state_ == rlcd_ui::RecorderState::kRecording && !chat_paused_) {
        accumulated_ms_ += now - last_tick_ms_;  // uint32 差值，回绕安全
        if (rlcd_ui::RecorderModel::ReachedTimeCap(accumulated_ms_)) {
            accumulated_ms_ = rlcd_ui::RecorderModel::kMaxRecordingMs;
            FinalizeRecording(true);  // 10 分钟上限：强制收尾保存
            last_tick_ms_ = now;
            return;
        }
    } else if (state_ == rlcd_ui::RecorderState::kPlaying) {
        accumulated_ms_ += now - last_tick_ms_;
        if (accumulated_ms_ >= play_total_ms_) {  // 播完自动归位
            state_ = rlcd_ui::RecorderState::kIdle;
            track_index_ = -1;
            play_total_ms_ = 0;
            accumulated_ms_ = 0;
            message_ = "播放结束";
        }
    }
    last_tick_ms_ = now;
}

void MockRecorder::FinalizeRecording(bool hit_cap) {
    using rlcd_ui::RecorderModel;
    const uint32_t data_size = RecorderModel::DataSizeFromDurationMs(accumulated_ms_);
    rlcd_ui::RecordingEntry entry;
    entry.name = pending_name_;
    entry.size_bytes = RecorderModel::kWavHeaderSize + data_size;
    entry.duration_seconds = accumulated_ms_ / 1000;
    entries_.push_back(entry);  // rec_NNNN 数字序 = 字典序，尾部追加即保持升序

    // Capture 落盘：合成 440Hz 正弦 PCM + 回填实际头（宿主测试解析验证
    // 文件头/时长/大小正确性；对位真机 SD 卡的写盘与收尾流程）
    if (capture_fp_ != nullptr) {
        FILE* fp = static_cast<FILE*>(capture_fp_);
        const uint32_t total_samples = data_size / 2;
        std::vector<int16_t> chunk(1600);  // 100ms 一块
        for (uint32_t written = 0; written < total_samples;) {
            const size_t n = std::min<size_t>(chunk.size(), total_samples - written);
            for (size_t i = 0; i < n; ++i) {
                const double t = static_cast<double>(written + i) / RecorderModel::kSampleRate;
                chunk[i] = static_cast<int16_t>(8000.0 * std::sin(2.0 * 3.14159265358979 * 440.0 * t));
            }
            std::fwrite(chunk.data(), sizeof(int16_t), n, fp);
            written += static_cast<uint32_t>(n);
        }
        const std::string head = RecorderModel::BuildWavHeader(data_size);
        std::fseek(fp, 0, SEEK_SET);
        std::fwrite(head.data(), 1, head.size(), fp);
        std::fclose(fp);
        capture_fp_ = nullptr;
    }

    state_ = rlcd_ui::RecorderState::kIdle;
    chat_paused_ = false;
    accumulated_ms_ = 0;
    ++stop_count_;
    message_ = hit_cap
                   ? "已到 10 分钟上限，自动保存 " + entry.name
                   : "已保存 " + entry.name + "（" + RecorderModel::FormatDuration(entry.duration_seconds) + "）";
}

rlcd_ui::RecorderSnapshot MockRecorder::GetSnapshot() {
    Tick();
    rlcd_ui::RecorderSnapshot s;
    s.sd_available = sd_available_;
    s.message = message_;
    s.track_index = track_index_;
    if (state_ == rlcd_ui::RecorderState::kRecording) {
        s.state = chat_paused_ ? rlcd_ui::RecorderState::kPaused : rlcd_ui::RecorderState::kRecording;
        s.elapsed_ms = accumulated_ms_;
        s.level = chat_paused_ ? 0 : level_;
    } else if (state_ == rlcd_ui::RecorderState::kPlaying) {
        s.state = rlcd_ui::RecorderState::kPlaying;
        s.elapsed_ms = accumulated_ms_;
        s.total_ms = play_total_ms_;
    } else {
        s.state = rlcd_ui::RecorderState::kIdle;
    }
    return s;
}

bool MockRecorder::StartRecording(std::string* message) {
    Tick();
    auto fail = [this, message](const char* m) {
        message_ = m;
        if (message != nullptr) *message = m;
        return false;
    };
    // 守卫链与真机 manager 同序：无卡 → 空间 → 忙碌 → 序号满员
    if (!sd_available_) return fail("无 SD 卡，无法录音");
    if (!rlcd_ui::RecorderModel::HasSpace(free_bytes_)) return fail("存储空间不足（<2MB），无法录音");
    if (state_ == rlcd_ui::RecorderState::kRecording) return fail("正在录音中");
    if (state_ == rlcd_ui::RecorderState::kPlaying) return fail("播放中，请先停止播放");
    std::vector<std::string> names;
    names.reserve(entries_.size());
    for (const auto& e : entries_) {
        names.push_back(e.name);
    }
    const int index = rlcd_ui::RecorderModel::NextFileIndex(names);
    if (index < 0) return fail("录音序号已满（rec_9999）");

    pending_name_ = rlcd_ui::RecorderModel::FormatFileName(index);
    state_ = rlcd_ui::RecorderState::kRecording;
    accumulated_ms_ = 0;
    last_tick_ms_ = NowMs();
    chat_paused_ = false;
    ++start_count_;

    // Capture 落盘：先写 44 字节占位头（真机同款流程，收尾回填实际大小）
    if (!capture_dir_.empty()) {
        capture_path_ = capture_dir_ + "/" + pending_name_;
        FILE* fp = std::fopen(capture_path_.c_str(), "wb");
        if (fp != nullptr) {
            const std::string head = rlcd_ui::RecorderModel::BuildWavHeader(0);
            std::fwrite(head.data(), 1, head.size(), fp);
            capture_fp_ = fp;
        }
    }

    message_ = "开始录音 " + pending_name_;
    if (message != nullptr) *message = message_;
    return true;
}

void MockRecorder::StopRecording() {
    Tick();
    if (state_ != rlcd_ui::RecorderState::kRecording) {
        return;  // 幂等：未录音时无操作
    }
    FinalizeRecording(false);
}

std::vector<rlcd_ui::RecordingEntry> MockRecorder::ListRecordings() {
    Tick();
    return entries_;
}

bool MockRecorder::DeleteRecording(size_t index) {
    Tick();
    if (index >= entries_.size()) {
        message_ = "删除失败：无效序号";
        return false;
    }
    if (state_ == rlcd_ui::RecorderState::kPlaying && track_index_ == static_cast<int>(index)) {
        message_ = "播放中，不可删除";
        return false;
    }
    message_ = "已删除 " + entries_[index].name;
    entries_.erase(entries_.begin() + static_cast<ptrdiff_t>(index));
    if (state_ == rlcd_ui::RecorderState::kPlaying && track_index_ > static_cast<int>(index)) {
        --track_index_;  // 删除位之前的条目时播放下标左移
    }
    ++delete_count_;
    return true;
}

bool MockRecorder::PlayRecording(size_t index, std::string* message) {
    Tick();
    auto fail = [this, message](const char* m) {
        message_ = m;
        if (message != nullptr) *message = m;
        return false;
    };
    if (state_ == rlcd_ui::RecorderState::kRecording) return fail("录音中，无法播放");
    if (state_ == rlcd_ui::RecorderState::kPlaying) return fail("已在播放中");
    if (index >= entries_.size()) return fail("播放失败：无效序号");
    track_index_ = static_cast<int>(index);
    play_total_ms_ = entries_[index].duration_seconds * 1000;
    accumulated_ms_ = 0;
    last_tick_ms_ = NowMs();
    state_ = rlcd_ui::RecorderState::kPlaying;
    ++play_count_;
    message_ = "播放 " + entries_[index].name;
    if (message != nullptr) *message = message_;
    return true;
}

void MockRecorder::StopPlayback() {
    Tick();
    if (state_ != rlcd_ui::RecorderState::kPlaying) {
        return;
    }
    state_ = rlcd_ui::RecorderState::kIdle;
    track_index_ = -1;
    play_total_ms_ = 0;
    accumulated_ms_ = 0;
    message_ = "已停止播放";
}

// ==================== MockSystem ====================

MockSystem::MockSystem() {
    // 默认假快照（与真机 self.system.info 同字段的量级样例，渲染断言基准）
    snapshot_.cpu_freq_mhz = 240;
    snapshot_.uptime_seconds = 3725;  // 1h02min
    snapshot_.heap_used_kb = 120;
    snapshot_.heap_total_kb = 320;
    snapshot_.psram_used_kb = 7000;
    snapshot_.psram_total_kb = 8192;
    snapshot_.battery_percent = 88;
    snapshot_.battery_charging = false;
    snapshot_.wifi_status = "已连接";
    snapshot_.firmware_version = "2.2.2-sim";
}

void MockSystem::ApplySetting(const char* key) {
    ++apply_count_;
    last_applied_key_ = key ? key : "";
    if (on_apply_ != nullptr) {
        on_apply_(last_applied_key_.c_str());
    }
}

bool MockSystem::RemountSdcard(std::string* result_message) {
    ++sd_remount_count_;
    if (result_message != nullptr) {
        *result_message = sd_fails_ ? "SD 卡挂载失败（请检查是否插卡）"
                                    : "SD 卡已挂载（/sdcard）";
    }
    return !sd_fails_;
}

void MockSystem::WifiReconfigure() { ++wifi_reconfig_count_; }

void MockSystem::WifiDisconnect() { ++wifi_disconnect_count_; }

rlcd_ui::SystemInfoSnapshot MockSystem::GetSystemInfo() { return snapshot_; }

// ==================== MockWebConfig（工单 08） ====================

MockWebConfig::MockWebConfig()
    : url_("http://192.0.2.1/"),  // TEST-NET-1 保留段：占位渲染，不会命中真实主机
      token_(kMockToken) {}       // 工单 60：确定性 token（真机每次 Start 随机）

bool MockWebConfig::Open(std::string* message) {
    ++open_count_;
    running_ = true;
    if (message != nullptr) {
        *message = "已开启（模拟器占位）";
    }
    return true;
}

void MockWebConfig::Close() {
    ++close_count_;
    running_ = false;
}

bool MockWebConfig::IsRunning() { return running_; }

std::string MockWebConfig::GetUrl() { return url_; }

std::string MockWebConfig::GetScanUrl() {
    // 与设备同一形态（裸地址 + "?t=" + token；token 空 → 裸地址）。生产公式 =
    // WebConfigModel::BuildScanUrl；sim 渲染测试断言两者逐字节相等（防口径漂移）。
    // 本 Mock 不链接 apps 层——阶段 1（纯逻辑直编，无 LVGL/无 apps 源）也能编。
    if (url_.empty() || token_.empty()) {
        return url_;
    }
    return url_ + "?t=" + token_;
}

uint32_t MockWebConfig::IdleRemainingSeconds() {
    return running_ ? remaining_seconds_ : 0;
}

std::string MockWebConfig::GetNote() {
    // HTTP 服务本体不进模拟器（工单 08 交付物 7）：页面上明示"仅真机"
    return "HTTP 服务仅真机可用（模拟器占位渲染）";
}

void MockWebConfig::SetUrl(const std::string& url) { url_ = url; }

void MockWebConfig::SetToken(const std::string& token) { token_ = token; }

void MockWebConfig::SetIdleRemainingSeconds(uint32_t seconds) {
    remaining_seconds_ = seconds;
}

// ==================== MockPics（工单 17） ====================

// ---------- Memo（工单 43） ----------

MockMemo::MockMemo() {
    // 样例备忘：含一条已完成（走查主页右列"只显示未完成"过滤语义）
    items_ = {
        {"给妈打电话", false},
        {"买牛奶", false},
        {"交周报", true},
    };
}

std::vector<rlcd_ui::MemoItem> MockMemo::List() {
    return items_;
}

bool MockMemo::Add(const std::string& content) {
    if (!rlcd_ui::MemoModel::CanAdd(items_, content.c_str())) {
        return false;
    }
    rlcd_ui::MemoItem item;
    item.content = rlcd_ui::MemoModel::TrimContent(content);
    item.done = false;
    items_.push_back(item);
    ++add_count_;
    return true;
}

bool MockMemo::SetDone(size_t index, bool done) {
    if (index >= items_.size()) {
        return false;
    }
    items_[index].done = done;
    return true;
}

bool MockMemo::RemoveAt(size_t index) {
    if (index >= items_.size()) {
        return false;
    }
    items_.erase(items_.begin() + static_cast<long>(index));
    return true;
}

void MockMemo::Clear() {
    items_.clear();
}

MockPics::MockPics() { LoadFixtures(); }

void MockPics::LoadFixtures() {
    files_.clear();
    for (size_t i = 0; i < kPicFixtureCount; ++i) {
        const PicFixture& fx = kPicFixtures[i];
        files_.push_back(File{fx.name,
                              std::vector<uint8_t>(fx.data, fx.data + fx.size)});
    }
    // fixture 表本身即按名字升序生成（big/broken/lines/photo/tiny）；防御性再排
    std::sort(files_.begin(), files_.end(),
              [](const File& a, const File& b) { return a.name < b.name; });
}

void MockPics::Reset() {
    LoadFixtures();
    sd_present_ = true;
    decode_count_ = 0;
    remove_count_ = 0;
}

bool MockPics::Ready() { return sd_present_; }

std::string MockPics::Directory() { return "/sdcard/pic"; }

std::string MockPics::StatusMessage() {
    if (!sd_present_) return "未检测到 SD 卡（设置页可重挂载）";  // 与真机文案同构
    if (files_.empty()) return "/sdcard/pic 无 JPEG 图片";
    return std::string();
}

std::vector<rlcd_ui::PicFileInfo> MockPics::List() {
    std::vector<rlcd_ui::PicFileInfo> out;
    if (!sd_present_) return out;  // 无卡 = 空列表（与真机 opendir 失败对位）
    for (const File& f : files_) {
        rlcd_ui::PicFileInfo info;
        info.name = f.name;
        info.size_bytes = static_cast<uint32_t>(f.data.size());
        out.push_back(std::move(info));
    }
    return out;
}

bool MockPics::Remove(const std::string& name) {
    if (!sd_present_) return false;
    for (size_t i = 0; i < files_.size(); ++i) {
        if (files_[i].name == name) {
            files_.erase(files_.begin() + static_cast<ptrdiff_t>(i));
            ++remove_count_;
            return true;
        }
    }
    return false;
}

bool MockPics::Decode(const std::string& name, const rlcd_ui::PicDecodeHint& hint,
                      rlcd_ui::PicDecoded* out, std::string* err) {
    (void)hint;  // 宿主内存充裕：恒全尺寸解码（缩放归共享纯管线）
    if (out == nullptr) return false;
    out->Clear();
    if (!sd_present_) {
        if (err != nullptr) *err = "未检测到 SD 卡";
        return false;
    }
    const File* f = Find(name);
    if (f == nullptr) {
        if (err != nullptr) *err = "文件不存在";
        return false;
    }
    if (!decoder_) {
        if (err != nullptr) *err = "解码器未绑定";
        return false;
    }
    ++decode_count_;
    return decoder_(f->data.data(), f->data.size(), out, err);
}

void MockPics::AddFile(const std::string& name, const uint8_t* data, size_t len) {
    files_.push_back(File{name, std::vector<uint8_t>(data, data + len)});
    std::sort(files_.begin(), files_.end(),
              [](const File& a, const File& b) { return a.name < b.name; });
}

const MockPics::File* MockPics::Find(const std::string& name) const {
    for (const File& f : files_) {
        if (f.name == name) return &f;
    }
    return nullptr;
}

}  // namespace rlcd_sim
