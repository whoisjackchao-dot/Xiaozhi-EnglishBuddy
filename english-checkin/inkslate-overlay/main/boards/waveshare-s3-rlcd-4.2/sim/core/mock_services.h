#ifndef RLCD_SIM_CORE_MOCK_SERVICES_H
#define RLCD_SIM_CORE_MOCK_SERVICES_H

#include <cstdint>
#include <ctime>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "ui/apps/english_model.h"
#include "ui/apps/music_model.h"
#include "ui/apps/pomodoro_model.h"
#include "ui/apps/recorder_model.h"
#include "ui/framework/services.h"

namespace rlcd_sim {

// Page↔Services 七接口的模拟器 Mock 绑定（工单 03 验收：假数据注入）。
// 与真机实现（ui/host/device_services.cc）逐接口对位，页面代码零改动切换。
// 全部单线程使用（模拟器主循环），无锁。

// ---------- Settings：内存 KV（ns 隔离；WASM 侧不落盘，重启即复位） ----------
class MockSettings : public rlcd_ui::SettingsStore {
public:
    std::string GetString(const char* ns, const char* key, const std::string& default_value) override;
    void SetString(const char* ns, const char* key, const std::string& value) override;
    int32_t GetInt(const char* ns, const char* key, int32_t default_value) override;
    void SetInt(const char* ns, const char* key, int32_t value) override;
    bool GetBool(const char* ns, const char* key, bool default_value) override;
    void SetBool(const char* ns, const char* key, bool value) override;

private:
    static std::string MakeKey(const char* ns, const char* key);
    std::map<std::string, std::string> string_map_;
    std::map<std::string, int32_t> int_map_;
    std::map<std::string, bool> bool_map_;
};

// ---------- Clock：可拨动的假时钟 ----------
// Millis 由 Advance()/SetMillis 驱动（模拟器步进时随帧推进）；
// UnixSeconds 默认取宿主真实墙钟，SetUnixSeconds 可注入任意时刻（跨日/跨年边界测试）。
class MockClock : public rlcd_ui::ClockProvider {
public:
    explicit MockClock(uint32_t initial_millis = 0);
    uint32_t Millis() override;
    int64_t UnixSeconds() override;
    bool GetLocalTime(struct tm* out) override;
    bool IsTimeSynced() override;

    void Advance(uint32_t delta_ms);
    void SetMillis(uint32_t millis);
    void SetUnixSeconds(int64_t seconds);
    void SetTimeSynced(bool synced);

private:
    uint32_t millis_ = 0;
    int64_t unix_override_ = -1;  // <0 = 用宿主墙钟
    bool synced_ = true;
};

// ---------- Battery：假电量/充电态 ----------
class MockBattery : public rlcd_ui::BatteryProvider {
public:
    int GetLevelPercent() override;
    bool IsCharging() override;
    void Set(int level_percent, bool charging);

private:
    int level_ = 88;
    bool charging_ = false;
};

// ---------- Env：可注入假温湿度（工单 35 状态栏；默认 24.5℃ / 60%） ----------
class MockEnv : public rlcd_ui::EnvSensorProvider {
public:
    bool GetTempHumidity(float* temp_c, float* humidity_percent) override;
    void Set(float temp_c, float humidity_percent) {
        temp_ = temp_c;
        humidity_ = humidity_percent;
    }
    void SetValid(bool valid) { valid_ = valid; }

private:
    float temp_ = 24.5f;
    float humidity_ = 60.0f;
    bool valid_ = true;
};

// ---------- Weather：注入式假天气（默认样例见 .cc，含边界字段） ----------
class MockWeather : public rlcd_ui::WeatherProvider {
public:
    MockWeather();  // 装入默认假数据
    rlcd_ui::WeatherNow GetNow() override;
    std::vector<rlcd_ui::WeatherForecastDay> GetForecast() override;
    std::vector<rlcd_ui::WeatherHour> GetHourly() override;  // 工单 44：24h 折线图
    void RequestRefresh() override;
    void SetCity(const std::string& city) override;
    // 工单 12：降级/刷新状态注入（默认 configured=true / refreshing=false）
    bool IsConfigured() override { return configured_; }
    bool IsRefreshing() override { return refreshing_; }

    void SetNow(const rlcd_ui::WeatherNow& now);
    void SetForecast(const std::vector<rlcd_ui::WeatherForecastDay>& forecast);
    void SetHourly(const std::vector<rlcd_ui::WeatherHour>& hourly);  // 空 = 24h 不可用降级态
    // RequestRefresh 回调（模拟"网络刷新"：测试/宿主可挂钩改数据）
    void SetOnRefreshRequest(std::function<void()> cb);
    void SetConfigured(bool configured) { configured_ = configured; }
    void SetRefreshing(bool refreshing) { refreshing_ = refreshing; }
    int refresh_count() const { return refresh_count_; }

private:
    rlcd_ui::WeatherNow now_;
    std::vector<rlcd_ui::WeatherForecastDay> forecast_;
    std::vector<rlcd_ui::WeatherHour> hourly_;  // 工单 44：24h 折线图数据
    std::function<void()> on_refresh_;
    bool configured_ = true;
    bool refreshing_ = false;
    int refresh_count_ = 0;
};

// ---------- Calendar：内存日程（默认含假日程样例；List 升序） ----------
class MockCalendar : public rlcd_ui::CalendarStore {
public:
    MockCalendar();  // 装入默认假日程
    std::vector<rlcd_ui::CalendarEvent> List() override;
    bool Add(const rlcd_ui::CalendarEvent& event) override;
    bool RemoveAt(size_t index) override;
    void Clear() override;

    void SetEvents(const std::vector<rlcd_ui::CalendarEvent>& events);

private:
    static void SortEvents(std::vector<rlcd_ui::CalendarEvent>* events);
    std::vector<rlcd_ui::CalendarEvent> events_;
};

// ---------- ChatFeed：AI 对话数据流（工单 06） ----------
// 两种驱动方式：
// 1. 手动注入（宿主测试 / WASM 面板）：SetState / SetEmotion / PushMessage / Clear；
// 2. 脚本化演示对话（浏览器完整走查）：StartDemo() 后由 Tick(now_ms) 按内置
//    时间线推进——状态迁移（连接→聆听→思考→播报→待机）+ 情绪切换 + 消息序列，
//    9 秒一轮；AbortDemo() = 打断（对齐真机 AbortSpeaking → idle → 转录清空）。
// 表情图 = xiaozhi-fonts 编译期 C 数组（emoji_*_32，与真机 assets 分区同源 twemoji）。
class MockChatFeed : public rlcd_ui::ChatFeed {
public:
    rlcd_ui::ChatState GetState() override;
    std::string GetEmotion() override;
    std::vector<rlcd_ui::ChatMessage> GetMessages() override;
    const void* GetEmotionImage(const char* emotion) override;

    // 手动注入面
    void SetState(rlcd_ui::ChatState state);
    void SetEmotion(const std::string& emotion);
    void PushMessage(const std::string& role, const std::string& text);
    void Clear();

    // 脚本化演示对话（Tick 驱动时间线）
    void StartDemo();
    void AbortDemo();
    void ToggleByUser();   // MockAudio::ToggleChat 入口：idle→开始，否则打断
    void Tick(uint32_t now_ms);  // SimApp::Step 每帧调用
    bool demo_running() const { return demo_running_; }

    // 演示时间线一步（.cc 的 kDemoScript 表用；公开仅为脚本表定义方便）
    struct DemoStep {
        uint32_t at_ms;              // 相对演示起点
        rlcd_ui::ChatState state;
        const char* emotion;
        const char* role;            // nullptr = 该步无消息
        const char* text;
    };

private:
    void ApplyDemoStep(const DemoStep& step);

    rlcd_ui::ChatState state_ = rlcd_ui::ChatState::kIdle;
    std::string emotion_ = "neutral";
    std::vector<rlcd_ui::ChatMessage> messages_;

    bool demo_running_ = false;
    size_t demo_step_ = 0;
    uint32_t demo_t0_ = 0;
    uint32_t last_tick_ms_ = 0;
};

// ---------- Audio：no-op + 状态记录 ----------
// 工单 06：可联动 MockChatFeed（SimApp 注入）——ToggleChat 启动/打断演示对话，
// IsChatActive 反映对话状态；未注入时保持独立开关行为（既有测试契约不变）。
class MockAudio : public rlcd_ui::AudioControl {
public:
    int GetVolume() override;
    void SetVolume(int volume) override;
    void ToggleChat() override;
    void AbortSpeaking() override;
    bool IsChatActive() override;

    void SetChat(MockChatFeed* chat) { chat_ = chat; }

    int toggle_count() const { return toggle_count_; }
    int abort_count() const { return abort_count_; }

private:
    MockChatFeed* chat_ = nullptr;
    int volume_ = 70;
    bool chat_active_ = false;
    int toggle_count_ = 0;
    int abort_count_ = 0;
};

// ---------- Pomodoro：Mock 时钟驱动的假倒计时引擎（工单 13） ----------
// 与真机 DevicePomodoro（桥接 PomodoroManager）外部语义对位：
// - Start 重启新一轮（运行中先结算旧轮）；TogglePause 冻结/恢复走秒；
// - 倒计时自然到点 → Idle + on_finished 恰好一次；手动 Stop 不触发；
// - 时间源 = 注入的 ClockProvider（SimApp 里是 MockClock）：拨钟即加速，
//   倒计时/暂停/结束全流程可在浏览器走查（工单 13 验收）。
// 走秒口径与设备一致：整秒递减（remaining_seconds = ceil(剩余毫秒/1000)）。
class MockPomodoro : public rlcd_ui::PomodoroSource {
public:
    explicit MockPomodoro(rlcd_ui::ClockProvider* clock = nullptr);

    rlcd_ui::PomodoroSnapshot GetSnapshot() override;
    bool Start(int minutes, bool white_noise) override;
    void Stop() override;
    void TogglePause() override;
    bool WhiteNoiseAvailable() override;
    void SetOnFinished(std::function<void()> callback) override;

    void SetClock(rlcd_ui::ClockProvider* clock) { clock_ = clock; }
    void SetSdAvailable(bool available) { sd_available_ = available; }  // SD 降级注入面
    int finished_count() const { return finished_count_; }
    int start_count() const { return start_count_; }

private:
    void Tick();  // 惰性结算：按当前时钟推进/到点（GetSnapshot 与命令入口先调）
    uint32_t NowMs() const;

    rlcd_ui::ClockProvider* clock_ = nullptr;
    rlcd_ui::PomodoroState state_ = rlcd_ui::PomodoroState::kIdle;
    uint32_t deadline_ms_ = 0;   // Counting 态的倒计时终点（Mock 时钟域）
    int remaining_ms_ = 0;       // Paused 态冻结的剩余毫秒（Counting 态由 Tick 维护）
    int minutes_ = 25;
    bool noise_enabled_ = true;
    bool sd_available_ = true;
    int finished_count_ = 0;
    int start_count_ = 0;
    std::function<void()> on_finished_;
};

// ---------- Music：本地音源 Mock（工单 15） ----------
// 内核 = rlcd_ui::MusicEngine（与真机 MusicPlayer 共用同一状态机——模式循环/
// 暂停恢复/让路语义只有一份实现）；走时由注入的 ClockProvider 惰性结算
// （MockPomodoro 同款模式：拨钟即加速，浏览器可走查全流程）。
// 曲目时长确定性注入（180s + 序号×15s），到点自动 OnTrackEnded（按模式切曲/停止）。
// 注入面：SetSdReady(false)=无卡降级；SetYielded(bool)=模拟对话/推流让路；
// SetTracks=外部改列表（重扫语义）。观测面：play/delete/mode 计数（渲染断言用）。
class MockMusicSource : public rlcd_ui::MusicSource {
public:
    explicit MockMusicSource(rlcd_ui::ClockProvider* clock = nullptr);

    rlcd_ui::LocalMusicSnapshot GetSnapshot() override;
    std::vector<std::string> ListTracks() override;
    bool SdReady() override;
    void PlayAt(size_t index) override;
    void TogglePause() override;
    void Next() override;
    void Stop() override;
    void MoveSelection(int delta) override;
    rlcd_ui::MusicPlayMode GetMode() override;
    void SetMode(rlcd_ui::MusicPlayMode mode) override;
    bool DeleteAt(size_t index) override;

    // 注入面（浏览器走查/渲染断言）
    void SetClock(rlcd_ui::ClockProvider* clock) { clock_ = clock; }
    void SetSdReady(bool ready);                 // false = 无卡降级（列表清空）
    void SetYielded(bool yielded);               // 模拟对话/推流会话让路
    void SetTracks(const std::vector<std::string>& tracks);
    rlcd_ui::MusicEngine& engine() { return engine_; }  // 宿主测试直断状态机

    // 观测面
    int play_count() const { return play_count_; }
    int delete_count() const { return delete_count_; }

private:
    void Tick();  // 惰性结算：走时 + 到点自动切曲（GetSnapshot 与命令入口先调）
    uint32_t NowMs() const;
    void ApplyDuration();  // 当前曲目注入确定性时长（对位真机打开文件后测定）

    rlcd_ui::ClockProvider* clock_ = nullptr;
    rlcd_ui::MusicEngine engine_;
    bool sd_ready_ = true;
    uint32_t last_tick_ms_ = 0;
    bool ticked_once_ = false;
    int play_count_ = 0;
    int delete_count_ = 0;
};
// ---------- Recorder：Mock 时钟驱动的假录音引擎（工单 16） ----------
// 与真机 DeviceRecorder（桥接 managers/recorder_manager）外部语义对位：
// - StartRecording 守卫链：无卡拒 / 空间 <2MB 拒 / 忙碌拒 / 序号满员拒（文案收 message）；
// - 录音走时随注入时钟（SimApp 里是 MockClock，拨钟即加速）；对话暂停经
//   SetChatPaused 注入（真机 = manager 轮询 DeviceState 的暂停决策），冻结走时；
// - 10 分钟上限自动收尾保存（文案带"上限"）；
// - Stop 后条目进列表：rec_NNNN.wav 序号递增（空洞不复用）、时长按走时、
//   大小 = 44 + 32000B/s（16kHz/16bit/mono 契约）；
// - Play 进度推进 / 播完自动归位 / 播放中拒删 / 录音中拒播；
// - SetCaptureDir 后 Stop 落盘真实 WAV 文件（合成 PCM），宿主测试可解析
//   验证文件头与时长正确性（工单 16 交付物 5：Mock 录音源）。
class MockRecorder : public rlcd_ui::RecorderSource {
public:
    explicit MockRecorder(rlcd_ui::ClockProvider* clock = nullptr);

    rlcd_ui::RecorderSnapshot GetSnapshot() override;
    bool StartRecording(std::string* message) override;
    void StopRecording() override;
    std::vector<rlcd_ui::RecordingEntry> ListRecordings() override;
    bool DeleteRecording(size_t index) override;
    bool PlayRecording(size_t index, std::string* message) override;
    void StopPlayback() override;

    void SetClock(rlcd_ui::ClockProvider* clock) { clock_ = clock; }
    // 注入面
    void SetSdAvailable(bool available) { sd_available_ = available; }  // 无卡降级
    void SetFreeBytes(uint64_t free_bytes) { free_bytes_ = free_bytes; }// 空间守卫
    void SetLevel(int level) { level_ = level; }                        // 录音电平 0..100
    void SetChatPaused(bool paused);                                    // 对话暂停策略
    void SetCaptureDir(const std::string& dir) { capture_dir_ = dir; }  // 宿主落盘验证
    void SeedEntries(const std::vector<rlcd_ui::RecordingEntry>& entries) { entries_ = entries; }
    // 观测面（渲染快照断言/宿主测试用）
    int start_count() const { return start_count_; }
    int stop_count() const { return stop_count_; }
    int play_count() const { return play_count_; }
    int delete_count() const { return delete_count_; }

private:
    void Tick();  // 惰性结算：走时推进 / 上限收尾 / 播完归位（快照与命令入口先调）
    void FinalizeRecording(bool hit_cap);
    uint32_t NowMs() const;

    rlcd_ui::ClockProvider* clock_ = nullptr;
    rlcd_ui::RecorderState state_ = rlcd_ui::RecorderState::kIdle;
    std::vector<rlcd_ui::RecordingEntry> entries_;  // 文件名升序（rec_NNNN 数字序=字典序）
    uint32_t accumulated_ms_ = 0;   // 当前录音/播放的已走时长（暂停冻结）
    uint32_t last_tick_ms_ = 0;
    bool chat_paused_ = false;
    uint32_t play_total_ms_ = 0;
    int track_index_ = -1;
    std::string message_;
    std::string capture_dir_;       // 非空 = Stop 时落盘真实 WAV（宿主验证）
    std::string capture_path_;      // 当前录音的落盘路径（StartRecording 时组装）
    std::string pending_name_;      // 录音中的文件名（Stop 收尾进列表）
    void* capture_fp_ = nullptr;    // FILE*（占位头已写；收尾回填并关闭）
    bool sd_available_ = true;
    uint64_t free_bytes_ = 16ull * 1024 * 1024 * 1024;  // 默认充裕
    int level_ = 60;
    int start_count_ = 0;
    int stop_count_ = 0;
    int play_count_ = 0;
    int delete_count_ = 0;
};

// ---------- MusicFeed：AI 推流 Mock（工单 15） ----------
// 两种驱动方式（MockChatFeed 同款）：
// 1. 手动注入：SetStream/SetLyric/SetProgress（宿主测试/渲染断言）；
// 2. 脚本化推流演示（浏览器完整走查"放首歌"）：StartStreamDemo() 后
//    Tick(now_ms) 按内置时间线推进——歌名/歌手 + 三行歌词滚动 + 进度增长，
//    40 秒自然结束（active=false + on_ended 回调，SimApp 接线对位真机
//    SwitchToWeatherPage 的 GoBack 语义）；StopStreamDemo() = 用户打断
//    （对位 Application::StopMusicPlayback，不触发 on_ended）。
class MockMusicFeed : public rlcd_ui::MusicFeed {
public:
    rlcd_ui::MusicStreamSnapshot GetStream() override;

    // 手动注入面
    void SetStream(bool active, const std::string& title, const std::string& artist);
    void SetLyric(const std::string& raw);            // "上一句\n当前句\n下一句"
    void SetProgress(uint32_t position_ms, uint32_t duration_ms);
    void Clear();                                      // active=false + 全清

    // 脚本化推流演示
    void StartStreamDemo();
    void StopStreamDemo();
    void Tick(uint32_t now_ms);                        // SimApp::Step 每帧调用
    bool demo_running() const { return demo_running_; }
    void SetOnEnded(std::function<void()> cb) { on_ended_ = std::move(cb); }

    // 观测面
    int demo_start_count() const { return demo_start_count_; }

private:
    bool active_ = false;
    std::string title_;
    std::string artist_;
    std::string lyric_;
    uint32_t position_ms_ = 0;
    uint32_t duration_ms_ = 0;

    bool demo_running_ = false;
    uint32_t demo_t0_ = 0;
    int demo_start_count_ = 0;
    std::function<void()> on_ended_;
};

// ---------- System：假系统控制（工单 07：对比度/时区/SD/WiFi 动作 + 假系统信息） ----------
// ApplySetting 记录 + 转发 on_apply 回调（sim_app 挂菜单排布重载等）；
// SD 重挂载可注入失败（无卡屏上错误提示验收）；快照内容可注入（渲染断言用）。
class MockSystem : public rlcd_ui::SystemControl {
public:
    MockSystem();  // 装入默认假系统信息快照
    void ApplySetting(const char* key) override;
    bool RemountSdcard(std::string* result_message) override;
    void WifiReconfigure() override;
    void WifiDisconnect() override;
    rlcd_ui::SystemInfoSnapshot GetSystemInfo() override;

    // 注入面
    void SetSdRemountFails(bool fails) { sd_fails_ = fails; }
    void SetSnapshot(const rlcd_ui::SystemInfoSnapshot& snapshot) { snapshot_ = snapshot; }
    void SetOnApply(std::function<void(const char* key)> cb) { on_apply_ = std::move(cb); }
    // 工单 35：菜单状态栏 WiFi 布尔态。同步 wifi_level_（保持与 GetWifiLevel 一致，
    // 既有 sim_set_wifi / 渲染断言 §11 路径不变，chrome 也能正确反映 off/good）。
    void SetWifiConnected(bool connected) {
        wifi_connected_ = connected;
        wifi_level_ = connected ? rlcd_ui::WifiLevel::kGood : rlcd_ui::WifiLevel::kOff;
    }
    // 工单 46：PageChrome 反色状态栏 WiFi 三态注入（off/low/good）。
    // 设档位时同步 wifi_connected_（保持 IsWifiConnected 与 GetWifiLevel 一致）。
    void SetWifiLevel(rlcd_ui::WifiLevel level) {
        wifi_level_ = level;
        wifi_connected_ = (level != rlcd_ui::WifiLevel::kOff);
    }

    // 观测面（渲染快照断言/宿主测试用）
    int apply_count() const { return apply_count_; }
    const std::string& last_applied_key() const { return last_applied_key_; }
    int sd_remount_count() const { return sd_remount_count_; }
    int wifi_reconfig_count() const { return wifi_reconfig_count_; }
    int wifi_disconnect_count() const { return wifi_disconnect_count_; }
    bool IsWifiConnected() override { return wifi_connected_; }
    rlcd_ui::WifiLevel GetWifiLevel() override { return wifi_level_; }

private:
    bool sd_fails_ = false;
    bool wifi_connected_ = true;
    rlcd_ui::WifiLevel wifi_level_ = rlcd_ui::WifiLevel::kGood;  // 工单 46
    int apply_count_ = 0;
    std::string last_applied_key_;
    int sd_remount_count_ = 0;
    int wifi_reconfig_count_ = 0;
    int wifi_disconnect_count_ = 0;
    rlcd_ui::SystemInfoSnapshot snapshot_;
    std::function<void(const char* key)> on_apply_;
};

// ---------- WebConfig：Web 配置服务 Mock（工单 08；HTTP 本体不进模拟器） ----------
// 真机为 esp_http_server 按需服务；模拟器提供占位 URL（TEST-NET 保留段，不会命中
// 真实主机）渲染 webcfg 页的 URL+QR，开/关调用计数供渲染快照断言。
// 工单 60：Mock 也提供**确定性**会话 token（kMockToken）——真机 token 每次 Start
// 随机（字节不可复现），模拟器必须可复现才能守住 23_webcfg_qr 字节基线；同时让
// 渲染/QR 离线验证跑在与真机同形态的 v3 扫码 URL 上（几何/静区/解码同一判据）。
class MockWebConfig : public rlcd_ui::WebConfigControl {
public:
    // 12 位小写 hex（= WebConfigModel::kTokenHexChars）：确定性，仅为基线可复现。
    static constexpr const char* kMockToken = "0a1b2c3d4e5f";

    MockWebConfig();  // 默认占位 URL + 满额倒计时 + kMockToken
    bool Open(std::string* message) override;
    void Close() override;
    bool IsRunning() override;
    std::string GetUrl() override;
    std::string GetScanUrl() override;  // url_ + "?t=" + token_（token 空 → 裸地址）
    uint32_t IdleRemainingSeconds() override;
    std::string GetNote() override;  // "仅真机"说明（HTTP 服务本体不进模拟器）

    // 注入面
    void SetUrl(const std::string& url);
    void SetToken(const std::string& token);  // 工单 60：形态断言换 token 重渲染用
    void SetIdleRemainingSeconds(uint32_t seconds);

    // 观测面（渲染快照断言/宿主测试用）
    int open_count() const { return open_count_; }
    int close_count() const { return close_count_; }
    const std::string& token() const { return token_; }

private:
    bool running_ = false;
    std::string url_;
    std::string token_;
    uint32_t remaining_seconds_ = 600;
    int open_count_ = 0;
    int close_count_ = 0;
};

// ---------- Memo：内存备忘（工单 43：轻量待办；默认装样例含已完成项） ----------
// 与真机 NvsMemoStore 外部语义对位：插入序 / ≤8 条 / 完成标记；校验走
// MemoModel（与四入口同一判据）。注入面 SetItems（渲染断言/浏览器走查）。
class MockMemo : public rlcd_ui::MemoStore {
public:
    MockMemo();  // 装入样例备忘（含一条已完成，走查主页右列过滤语义）
    std::vector<rlcd_ui::MemoItem> List() override;
    bool Add(const std::string& content) override;
    bool SetDone(size_t index, bool done) override;
    bool RemoveAt(size_t index) override;
    void Clear() override;

    void SetItems(const std::vector<rlcd_ui::MemoItem>& items) { items_ = items; }
    int add_count() const { return add_count_; }

private:
    std::vector<rlcd_ui::MemoItem> items_;
    int add_count_ = 0;
};

// ---------- English：英语打卡 Mock（M1；与真机共用 EnglishLearningEngine 纯逻辑） ----------
// 纯内存：不读写 NVS；可 ResetForDemo() 清空进度供浏览器/渲染测试多轮复用。
class MockEnglish : public rlcd_ui::EnglishLearningEngine {
public:
    void ResetForDemo() { ResetAll(); }
};

// ---------- Pics：图片浏览 Mock（工单 17；SD 卡 = 内置 fixture JPEG） ----------
// 数据源 = sim/core/pic_fixtures.cc 编译期 C 数组（photo 照片类 / lines 线稿类 /
// tiny 极小图 / big 大图 / broken 损坏文件——scripts/generate_pic_fixtures.py 生成）。
// JPEG 解码经 SetDecoder 注入（SimApp 绑定 pic_decoder.cc 的 TJpgDec；阶段 1
// 纯逻辑测试无 LVGL，不注入 → Decode 优雅报"解码器未绑定"，List/Remove 等
// 纯数据面照常可测）。SD 拔卡（SetSdPresent(false)）走无卡降级文案。
class MockPics : public rlcd_ui::PicsProvider {
public:
    MockPics();  // 装入内置 fixture
    bool Ready() override;
    std::string StatusMessage() override;
    std::string Directory() override;
    std::vector<rlcd_ui::PicFileInfo> List() override;
    bool Remove(const std::string& name) override;
    bool Decode(const std::string& name, const rlcd_ui::PicDecodeHint& hint,
                rlcd_ui::PicDecoded* out, std::string* err) override;

    // 注入面
    void SetSdPresent(bool present) { sd_present_ = present; }
    void AddFile(const std::string& name, const uint8_t* data, size_t len);
    void Reset();  // 恢复内置 fixture（渲染测试段间复位）
    using DecoderFn = std::function<bool(const uint8_t*, size_t,
                                         rlcd_ui::PicDecoded*, std::string*)>;
    void SetDecoder(DecoderFn fn) { decoder_ = std::move(fn); }

    // 观测面（渲染快照断言/宿主测试用）
    int decode_count() const { return decode_count_; }
    int remove_count() const { return remove_count_; }
    size_t file_count() const { return files_.size(); }

private:
    struct File {
        std::string name;
        std::vector<uint8_t> data;
    };
    void LoadFixtures();
    const File* Find(const std::string& name) const;

    std::vector<File> files_;  // 保持名字升序（List 契约）
    bool sd_present_ = true;
    DecoderFn decoder_;
    int decode_count_ = 0;
    int remove_count_ = 0;
};

// 全部 Mock 的服务束（SimApp 持有；页面经 AppContext 拿到指针）
struct MockServices {
    MockSettings settings;
    MockClock clock;
    MockBattery battery;
    MockEnv env;              // 工单 35：环境温湿度（状态栏）
    MockWeather weather;
    MockCalendar calendar;
    MockChatFeed chat;
    MockAudio audio;
    MockPomodoro pomodoro;
    MockMusicSource music;      // 工单 15：本地音源（挂同一 MockClock）
    MockMusicFeed music_feed;   // 工单 15：AI 推流脚本
    MockRecorder recorder;
    MockSystem system;
    MockWebConfig webcfg;
    MockPics pics;
    MockMemo memo;          // 工单 43：备忘（主页右列 + 备忘 App 数据源）
    MockEnglish english;    // M1：英语打卡（纯内存引擎）

    MockServices() : pomodoro(&clock), music(&clock), recorder(&clock) {}  // 引擎挂同一假时钟（拨钟即加速）
};

}  // namespace rlcd_sim

#endif  // RLCD_SIM_CORE_MOCK_SERVICES_H
