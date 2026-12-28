// 模拟器核心纯逻辑断言测试（MinGW g++，不依赖 LVGL）。
//
// 测试接缝（工单 03/04 验收对应）：
// 1. KeyStateMachine（ui/framework，工单 04 起设备与模拟器同源）：spec 终稿按键语义
//    （松手判定短按 / 双键统一 550ms 长按（2026-12-19 用户调优两轮终值，原 BOOT 800/KEY 700）/
//     双击窗口 / IsIdle 定时器启停判据）
//    ——抓"长按先误触发短按""双击窗口边界"这类真机难复现的时序 bug；
// 2. Mock services：注入-读取一致性（假天气/假日程/假电量/假时钟可拨动）。
//
// 运行：sim/tests/run_sim_tests.ps1（纯逻辑部分，秒级）。
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#define RLCD_TEST_MKDIR(p) _mkdir(p)
#define RLCD_TEST_RMDIR(p) _rmdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define RLCD_TEST_MKDIR(p) mkdir((p), 0777)
#define RLCD_TEST_RMDIR(p) rmdir(p)
#endif

#include "sim/core/mock_services.h"
#include "sim/core/png_writer.h"
#include "ui/framework/key_event.h"
#include "ui/framework/key_state_machine.h"

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_failures;                                                      \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                      \
    } while (0)

#define CHECK_EQ_int(a, b)                                                     \
    do {                                                                       \
        ++g_checks;                                                            \
        long long va = static_cast<long long>(a);                              \
        long long vb = static_cast<long long>(b);                              \
        if (va != vb) {                                                        \
            ++g_failures;                                                      \
            std::printf("FAIL %s:%d: %lld != %lld\n", __FILE__, __LINE__,      \
                        va, vb);                                               \
        }                                                                      \
    } while (0)

#define CHECK_EQ_str(a, b)                                                     \
    do {                                                                       \
        ++g_checks;                                                            \
        if (std::strcmp((a), (b)) != 0) {                                      \
            ++g_failures;                                                      \
            std::printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__,  \
                        (a), (b));                                             \
        }                                                                      \
    } while (0)

using rlcd_ui::KeyStateMachine;
using rlcd_ui::Key;
using rlcd_ui::KeyAction;
using rlcd_ui::KeyEvent;

// 事件记录器：状态机输出写入日志，测试只看外部行为
struct EventLog {
    std::vector<KeyEvent> events;

    void Push(const KeyEvent& e) { events.push_back(e); }
    void Clear() { events.clear(); }
    size_t Count(KeyAction action) const {
        size_t n = 0;
        for (const auto& e : events) {
            if (e.action == action) ++n;
        }
        return n;
    }
    bool LastIs(Key key, KeyAction action) const {
        if (events.empty()) return false;
        return events.back().key == key && events.back().action == action;
    }
};

KeyStateMachine::Config BootConfig() {
    KeyStateMachine::Config cfg;
    cfg.long_press_ms = 550;  // 2026-12-19 用户调优两轮终值：双键统一 550ms（原 800）
    cfg.double_click_window_ms = 400;
    return cfg;
}

KeyStateMachine::Config UserConfig() {
    KeyStateMachine::Config cfg;
    cfg.long_press_ms = 550;  // 2026-12-19 用户调优两轮终值：双键统一 550ms（原 700）
    cfg.double_click_window_ms = 400;
    return cfg;
}

// ---------- 1. 原始事件透传 ----------
void TestRawPassthrough(EventLog& log) {
    log.Clear();
    KeyStateMachine sm(Key::kBoot, BootConfig(),
                       [&log](const KeyEvent& e) { log.Push(e); });
    sm.OnRawPressDown(1000);
    CHECK(log.LastIs(Key::kBoot, KeyAction::kPressDown));
    sm.OnRawRelease(1050);
    CHECK(log.LastIs(Key::kBoot, KeyAction::kRelease));
    // 原始事件时间戳透传
    CHECK_EQ_int(log.events[0].timestamp_ms, 1000);
    CHECK_EQ_int(log.events[1].timestamp_ms, 1050);
}

// ---------- 2. 短按：松手判定 + 双击窗口期满才发 ----------
void TestShortPressReleaseJudged(EventLog& log) {
    log.Clear();
    KeyStateMachine sm(Key::kBoot, BootConfig(),
                       [&log](const KeyEvent& e) { log.Push(e); });
    sm.OnRawPressDown(0);
    sm.OnRawRelease(100);
    // 松手瞬间不发短按（还在双击窗口内，要等看是否第二击）
    sm.Tick(100);
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 0);
    sm.Tick(450);  // 距松手 350ms，窗口未满
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 0);
    sm.Tick(501);  // 距松手 401ms >= 窗口 400ms
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 1);
    CHECK(log.LastIs(Key::kBoot, KeyAction::kShortPress));
    // 窗口期满后继续 Tick 不重复发
    sm.Tick(2000);
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 1);
}

// ---------- 3. 长按：双键统一 550ms（2026-12-19 用户调优两轮终值），阈值到达即触发，抑制短按 ----------
void TestLongPress(EventLog& log) {
    log.Clear();
    KeyStateMachine sm(Key::kBoot, BootConfig(),
                       [&log](const KeyEvent& e) { log.Push(e); });
    sm.OnRawPressDown(0);
    sm.Tick(549);  // BOOT 阈值 550，未到
    CHECK_EQ_int(log.Count(KeyAction::kLongPress), 0);
    sm.Tick(550);  // 恰好到达
    CHECK_EQ_int(log.Count(KeyAction::kLongPress), 1);
    sm.Tick(1200);  // 持续按住不重复触发
    CHECK_EQ_int(log.Count(KeyAction::kLongPress), 1);
    sm.OnRawRelease(1500);
    sm.Tick(2500);  // 长按过的松手不再发短按
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 0);

    // KEY 同阈值 550ms：549 未发 / 550 触发（两键独立状态机、同源配置）
    log.Clear();
    KeyStateMachine smu(Key::kUser, UserConfig(),
                        [&log](const KeyEvent& e) { log.Push(e); });
    smu.OnRawPressDown(0);
    smu.Tick(549);
    CHECK_EQ_int(log.Count(KeyAction::kLongPress), 0);
    smu.Tick(550);
    CHECK_EQ_int(log.Count(KeyAction::kLongPress), 1);
    CHECK(log.LastIs(Key::kUser, KeyAction::kLongPress));
}

// ---------- 4. 双击：窗口内第二击按下即发，两击都不再发短按 ----------
void TestDoubleClick(EventLog& log) {
    log.Clear();
    KeyStateMachine sm(Key::kBoot, BootConfig(),
                       [&log](const KeyEvent& e) { log.Push(e); });
    sm.OnRawPressDown(0);
    sm.OnRawRelease(80);
    sm.Tick(100);
    sm.OnRawPressDown(300);  // 距首次松手 220ms < 窗口 400ms → 双击
    CHECK_EQ_int(log.Count(KeyAction::kDoubleClick), 1);
    CHECK(log.LastIs(Key::kBoot, KeyAction::kDoubleClick));
    sm.OnRawRelease(350);
    sm.Tick(1500);
    // 双击后两击都不补发短按
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 0);
    CHECK_EQ_int(log.Count(KeyAction::kDoubleClick), 1);
    // 原始事件仍然透传（2 down + 2 up）
    CHECK_EQ_int(log.Count(KeyAction::kPressDown), 2);
    CHECK_EQ_int(log.Count(KeyAction::kRelease), 2);
}

// ---------- 5. 双击窗口边界：超窗则各自算独立短按 ----------
void TestDoubleClickWindowBoundary(EventLog& log) {
    log.Clear();
    KeyStateMachine sm(Key::kUser, UserConfig(),
                       [&log](const KeyEvent& e) { log.Push(e); });
    sm.OnRawPressDown(0);
    sm.OnRawRelease(50);
    sm.Tick(460);  // 窗口期满 → 第一击短按
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 1);
    sm.OnRawPressDown(600);  // 迟到第二击：距首次松手 550ms > 窗口
    sm.OnRawRelease(650);
    sm.Tick(1100);
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 2);  // 各自独立短按
    CHECK_EQ_int(log.Count(KeyAction::kDoubleClick), 0);
}

// ---------- 6. 双击后第二击长按：不再触发长按语义（双击已终结该序列） ----------
void TestDoubleClickThenHold(EventLog& log) {
    log.Clear();
    KeyStateMachine sm(Key::kBoot, BootConfig(),
                       [&log](const KeyEvent& e) { log.Push(e); });
    sm.OnRawPressDown(0);
    sm.OnRawRelease(80);
    sm.OnRawPressDown(300);  // 双击成立
    sm.Tick(1200);           // 第二击按住超阈值：不发长按
    CHECK_EQ_int(log.Count(KeyAction::kLongPress), 0);
    sm.OnRawRelease(1300);
    sm.Tick(2000);
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 0);
}

// ---------- 7. 三连击 = 一次双击 + 一次独立短按 ----------
void TestTripleClick(EventLog& log) {
    log.Clear();
    KeyStateMachine sm(Key::kBoot, BootConfig(),
                       [&log](const KeyEvent& e) { log.Push(e); });
    sm.OnRawPressDown(0);
    sm.OnRawRelease(50);
    sm.OnRawPressDown(150);  // 双击
    sm.OnRawRelease(200);
    sm.Tick(700);            // 第三击前的窗口期满
    sm.OnRawPressDown(800);
    sm.OnRawRelease(850);
    sm.Tick(1400);
    CHECK_EQ_int(log.Count(KeyAction::kDoubleClick), 1);
    CHECK_EQ_int(log.Count(KeyAction::kShortPress), 1);
}

// ---------- 7b. IsIdle：真机宿主按需 Tick 定时器的启停判据（工单 04） ----------
void TestIsIdle(EventLog& log) {
    log.Clear();
    KeyStateMachine sm(Key::kBoot, BootConfig(),
                       [&log](const KeyEvent& e) { log.Push(e); });
    CHECK(sm.IsIdle());
    sm.OnRawPressDown(0);
    CHECK(!sm.IsIdle());  // 按住中
    sm.OnRawRelease(100);
    CHECK(!sm.IsIdle());  // 短按待判定（双击窗口内）
    sm.Tick(600);         // 窗口期满 → 短按发出
    CHECK(sm.IsIdle());

    sm.OnRawPressDown(1000);
    sm.Tick(1800);        // 长按已触发但未松手
    CHECK(!sm.IsIdle());
    sm.OnRawRelease(2000);
    CHECK(sm.IsIdle());   // 长按过松手不补短按 → 立即空闲

    sm.OnRawPressDown(3000);
    sm.OnRawRelease(3050);
    sm.OnRawPressDown(3200);  // 双击成立
    CHECK(!sm.IsIdle());
    sm.OnRawRelease(3250);
    CHECK(sm.IsIdle());       // 双击第二击松手 → 空闲
}

// ---------- 8. Mock services：注入-读取一致 ----------
void TestMockServices() {
    // 时钟：可拨动的假时钟
    rlcd_sim::MockClock clock(1000);
    CHECK_EQ_int(clock.Millis(), 1000);
    clock.Advance(500);
    CHECK_EQ_int(clock.Millis(), 1500);
    clock.SetUnixSeconds(1893456000);  // 2030-01-01 00:00 UTC 附近
    CHECK_EQ_int(clock.UnixSeconds(), 1893456000);
    CHECK(clock.IsTimeSynced());
    struct tm t;
    CHECK(clock.GetLocalTime(&t));

    // 电池
    rlcd_sim::MockBattery battery;
    battery.Set(42, true);
    CHECK_EQ_int(battery.GetLevelPercent(), 42);
    CHECK(battery.IsCharging());

    // 天气：默认样例 valid，可整体替换（边界样例：极低温 + 无数据字段）
    rlcd_sim::MockWeather weather;
    CHECK(weather.GetNow().valid);  // 出厂即有默认假数据
    rlcd_ui::WeatherNow edge;
    edge.city = "漠河";
    edge.text = "暴雪";
    edge.temp_c = -42.5f;
    edge.feels_like_c = -55.0f;
    edge.humidity_percent = 100;
    edge.uv_index = -1;           // 无数据
    edge.wind_dir = "西北";
    edge.wind_speed_kmh = 88.0f;
    edge.sunrise = "";            // 无数据
    edge.sunset = "";
    edge.valid = true;
    weather.SetNow(edge);
    auto now = weather.GetNow();
    CHECK_EQ_int(now.temp_c, -42.5f);
    CHECK_EQ_int(now.uv_index, -1);
    CHECK(now.sunrise.empty());
    CHECK(now.city == "漠河");

    rlcd_ui::WeatherForecastDay fday;
    fday.year = 2026; fday.month = 12; fday.day = 5;
    fday.text_day = "晴";
    fday.temp_min_c = -30.0f; fday.temp_max_c = -20.0f;
    weather.SetForecast({fday});
    CHECK_EQ_int(weather.GetForecast().size(), 1);
    int refresh_count = 0;
    weather.SetOnRefreshRequest([&refresh_count] { ++refresh_count; });
    weather.RequestRefresh();
    CHECK_EQ_int(refresh_count, 1);

    // 日程：默认含假日程；增删清
    rlcd_sim::MockCalendar calendar;
    CHECK(calendar.List().size() > 0);  // 出厂默认假日程
    rlcd_ui::CalendarEvent ev;
    ev.year = 2026; ev.month = 12; ev.day = 25;
    ev.hour = 9; ev.minute = 30;
    ev.content = "圣诞节边界样例：全天+定时混合";
    CHECK(calendar.Add(ev));
    size_t n = calendar.List().size();
    // List 升序：12-25 应排在末尾（默认样例日期更早）
    CHECK(calendar.List().back().content == ev.content);
    CHECK(calendar.RemoveAt(n - 1));
    CHECK_EQ_int(calendar.List().size(), n - 1);
    calendar.Clear();
    CHECK_EQ_int(calendar.List().size(), 0);

    // 设置：内存 KV，ns 隔离
    rlcd_sim::MockSettings settings;
    CHECK(settings.GetString("app", "city", "默认") == "默认");
    settings.SetString("app", "city", "上海");
    CHECK(settings.GetString("app", "city", "默认") == "上海");
    CHECK(settings.GetString("other", "city", "默认") == "默认");  // ns 隔离
    settings.SetInt("app", "vol", 66);
    CHECK_EQ_int(settings.GetInt("app", "vol", 0), 66);
    settings.SetBool("app", "dark", true);
    CHECK(settings.GetBool("app", "dark", false));

    // 音频：no-op + 状态记录
    rlcd_sim::MockAudio audio;
    CHECK(!audio.IsChatActive());
    audio.ToggleChat();
    CHECK(audio.IsChatActive());
    CHECK_EQ_int(audio.toggle_count(), 1);
    audio.ToggleChat();
    CHECK(!audio.IsChatActive());
    audio.SetVolume(150);
    CHECK_EQ_int(audio.GetVolume(), 100);  // 截断
    audio.SetVolume(-5);
    CHECK_EQ_int(audio.GetVolume(), 0);
    audio.SetVolume(42);
    CHECK_EQ_int(audio.GetVolume(), 42);
    audio.AbortSpeaking();
    CHECK_EQ_int(audio.abort_count(), 1);

    // MockAudio 联动 MockChatFeed（工单 06）：连接后 ToggleChat 启动演示对话
    rlcd_sim::MockChatFeed chat;
    rlcd_sim::MockAudio audio2;
    audio2.SetChat(&chat);
    CHECK(!audio2.IsChatActive());
    audio2.ToggleChat();  // idle → StartDemo
    CHECK(chat.demo_running());
    CHECK(audio2.IsChatActive());  // 状态 != idle
    CHECK_EQ_int(audio2.toggle_count(), 1);

    // 脚本时间线：Tick 推进（0=connecting → 800=listening → 2000=user 消息
    // → 2600=thinking → 3800=speaking+assistant → 9000=idle 收尾）
    chat.Tick(0);
    CHECK(chat.GetState() == rlcd_ui::ChatState::kConnecting);
    chat.Tick(900);
    CHECK(chat.GetState() == rlcd_ui::ChatState::kListening);
    chat.Tick(2100);
    CHECK_EQ_int(chat.GetMessages().size(), 1);       // user ASR 上屏
    CHECK(chat.GetMessages()[0].role == "user");
    chat.Tick(2700);
    CHECK(chat.GetState() == rlcd_ui::ChatState::kThinking);
    CHECK(chat.GetEmotion() == "thinking");
    chat.Tick(3900);
    CHECK(chat.GetState() == rlcd_ui::ChatState::kSpeaking);
    CHECK_EQ_int(chat.GetMessages().size(), 2);       // assistant 回复上屏
    CHECK(chat.GetMessages()[1].role == "assistant");
    chat.Tick(9100);
    CHECK(chat.GetState() == rlcd_ui::ChatState::kIdle);
    CHECK(!chat.demo_running());                       // 脚本放完停在 idle

    // 打断：进行中 ToggleChat → AbortDemo → 立即 idle
    audio2.ToggleChat();  // idle → 再次 StartDemo
    CHECK(chat.demo_running());
    chat.Tick(9200);
    CHECK(chat.GetState() != rlcd_ui::ChatState::kIdle);
    audio2.ToggleChat();  // 进行中 → 打断
    CHECK(!chat.demo_running());
    CHECK(chat.GetState() == rlcd_ui::ChatState::kIdle);
    CHECK_EQ_int(audio2.toggle_count(), 3);

    // 手动注入 + 容量截断（>12 丢最旧）
    chat.Clear();
    CHECK_EQ_int(chat.GetMessages().size(), 0);
    for (int i = 0; i < 15; ++i) {
        chat.PushMessage("assistant", "m" + std::to_string(i));
    }
    CHECK_EQ_int(chat.GetMessages().size(), 12);
    CHECK(chat.GetMessages().front().text == "m3");    // m0..m2 已丢
    CHECK(chat.GetMessages().back().text == "m14");

    // 表情图：注入的 C 数组在阶段 1（无 LVGL）不可用，返回 nullptr（不崩溃）
    CHECK(chat.GetEmotionImage("happy") == nullptr);
}

// ---------- 8.5 MockPomodoro：Mock 时钟驱动的倒计时引擎（工单 13） ----------
// 外部语义对位真机 PomodoroManager（managers/pomodoro_manager.cc）：
// Start 重启新一轮 / TogglePause 冻结与恢复 / 自然到点触发 on_finished（Stop 不触发）/
// 快照字段与 manager getter 一一对应。时间源 = MockClock，测试拨钟即加速全流程。
void TestMockPomodoro() {
    rlcd_sim::MockClock clock(5000);
    rlcd_sim::MockPomodoro pomo(&clock);

    int finished_cb_count = 0;
    pomo.SetOnFinished([&finished_cb_count] { ++finished_cb_count; });

    // 初始空闲态（对位 manager：IDLE，remaining/total 皆 0，minutes 默认 25）
    auto s = pomo.GetSnapshot();
    CHECK(s.state == rlcd_ui::PomodoroState::kIdle);
    CHECK_EQ_int(s.remaining_seconds, 0);
    CHECK_EQ_int(s.total_seconds, 0);
    CHECK_EQ_int(s.minutes, 25);

    // 启动 1 分钟（白噪音开）：Counting，remaining=total=60
    CHECK(pomo.Start(1, true));
    CHECK_EQ_int(pomo.start_count(), 1);
    s = pomo.GetSnapshot();
    CHECK(s.state == rlcd_ui::PomodoroState::kCounting);
    CHECK_EQ_int(s.remaining_seconds, 60);
    CHECK_EQ_int(s.total_seconds, 60);
    CHECK_EQ_int(s.minutes, 1);
    CHECK(s.white_noise_enabled);

    // 走秒：1s 一跳（与 manager 每秒递减一致；秒内不跳变）
    clock.Advance(1000);
    CHECK_EQ_int(pomo.GetSnapshot().remaining_seconds, 59);
    clock.Advance(500);
    CHECK_EQ_int(pomo.GetSnapshot().remaining_seconds, 59);  // 1.5s 仍是 59
    clock.Advance(500);
    CHECK_EQ_int(pomo.GetSnapshot().remaining_seconds, 58);  // 2.0s → 58

    // 暂停：冻结走秒；恢复：继续
    pomo.TogglePause();
    s = pomo.GetSnapshot();
    CHECK(s.state == rlcd_ui::PomodoroState::kPaused);
    const int frozen = s.remaining_seconds;
    clock.Advance(5000);
    CHECK_EQ_int(pomo.GetSnapshot().remaining_seconds, frozen);
    pomo.TogglePause();
    CHECK(pomo.GetSnapshot().state == rlcd_ui::PomodoroState::kCounting);
    clock.Advance(1000);
    CHECK_EQ_int(pomo.GetSnapshot().remaining_seconds, frozen - 1);

    // 自然到点：Idle + remaining/total 归零 + on_finished 恰好一次
    clock.Advance(static_cast<uint32_t>((frozen - 1) * 1000 + 500));
    s = pomo.GetSnapshot();
    CHECK(s.state == rlcd_ui::PomodoroState::kIdle);
    CHECK_EQ_int(s.remaining_seconds, 0);
    CHECK_EQ_int(s.total_seconds, 0);
    CHECK_EQ_int(finished_cb_count, 1);
    CHECK_EQ_int(pomo.finished_count(), 1);
    // 结束后继续走时不重复触发
    clock.Advance(10000);
    CHECK(pomo.GetSnapshot().state == rlcd_ui::PomodoroState::kIdle);
    CHECK_EQ_int(finished_cb_count, 1);
    // minutes 保留上轮设定（对位 manager::getMinutes）
    CHECK_EQ_int(pomo.GetSnapshot().minutes, 1);

    // 手动 Stop：不触发结束回调（对位 manager::stop 直接置 IDLE）
    CHECK(pomo.Start(2, false));
    s = pomo.GetSnapshot();
    CHECK_EQ_int(s.total_seconds, 120);
    CHECK(!s.white_noise_enabled);
    clock.Advance(3000);
    pomo.Stop();
    s = pomo.GetSnapshot();
    CHECK(s.state == rlcd_ui::PomodoroState::kIdle);
    CHECK_EQ_int(s.remaining_seconds, 0);
    CHECK_EQ_int(s.total_seconds, 0);
    CHECK_EQ_int(finished_cb_count, 1);  // Stop 不加计数

    // 运行中重新 Start：重启新一轮（对位 manager::start 先 stop 再启）
    pomo.Start(1, true);
    clock.Advance(30000);
    CHECK_EQ_int(pomo.GetSnapshot().remaining_seconds, 30);
    pomo.Start(3, true);
    s = pomo.GetSnapshot();
    CHECK_EQ_int(s.remaining_seconds, 180);
    CHECK_EQ_int(s.total_seconds, 180);
    CHECK_EQ_int(finished_cb_count, 1);  // 旧轮被打断，不算自然结束

    // 白噪音可用性开关（SD 卡降级路径的注入面）
    CHECK(pomo.WhiteNoiseAvailable());
    pomo.SetSdAvailable(false);
    CHECK(!pomo.WhiteNoiseAvailable());
    pomo.SetSdAvailable(true);
    CHECK(pomo.WhiteNoiseAvailable());
}

// ---------- 8b. MockMusicSource / MockMusicFeed（工单 15）：本地播放状态机 + 推流脚本 ----------
void TestMockMusic() {
    rlcd_sim::MockClock clock(1000);
    rlcd_sim::MockMusicSource src(&clock);

    // 默认 6 首样例；SD 就绪
    CHECK(src.SdReady());
    CHECK_EQ_int(src.ListTracks().size(), 6);
    CHECK(src.GetSnapshot().state == rlcd_ui::LocalMusicState::kStopped);

    // 播放第 0 首：kPlaying，确定性时长 180s（180000 + 0×15000）
    src.PlayAt(0);
    auto s = src.GetSnapshot();
    CHECK(s.state == rlcd_ui::LocalMusicState::kPlaying);
    CHECK_EQ_int(s.track_index, 0);
    CHECK_EQ_int(s.duration_ms, 180000);
    CHECK_EQ_int(src.play_count(), 1);

    // 走时：拨钟 30s → position 前进（Mock 时钟驱动，与真机解码任务写 position 对位）
    clock.Advance(30000);
    CHECK_EQ_int(src.GetSnapshot().position_ms, 30000);

    // 暂停冻结、恢复继续（引擎语义，与真机同一 MusicEngine）
    src.TogglePause();
    CHECK(src.GetSnapshot().state == rlcd_ui::LocalMusicState::kPaused);
    clock.Advance(5000);
    CHECK_EQ_int(src.GetSnapshot().position_ms, 30000);
    src.TogglePause();
    clock.Advance(2000);
    CHECK_EQ_int(src.GetSnapshot().position_ms, 32000);

    // 让路：SetYielded(true) → position 冻结但 state 仍 kPlaying（会话结束自动恢复）
    src.SetYielded(true);
    clock.Advance(8000);
    CHECK_EQ_int(src.GetSnapshot().position_ms, 32000);
    CHECK(src.GetSnapshot().state == rlcd_ui::LocalMusicState::kPlaying);
    CHECK(src.GetSnapshot().yielded);
    src.SetYielded(false);
    clock.Advance(1000);
    CHECK_EQ_int(src.GetSnapshot().position_ms, 33000);

    // 模式：默认 loop；手动切 next 持久化在引擎（页面写 NVS，Mock 只存运行时）
    CHECK(src.GetMode() == rlcd_ui::MusicPlayMode::kLoop);
    src.SetMode(rlcd_ui::MusicPlayMode::kNext);
    CHECK(src.GetMode() == rlcd_ui::MusicPlayMode::kNext);

    // 曲终自动切曲：拨过时长（180s）→ next 模式切到第 1 首（时长 195s）
    clock.Advance(180000);
    s = src.GetSnapshot();
    CHECK(s.state == rlcd_ui::LocalMusicState::kPlaying);
    CHECK_EQ_int(s.track_index, 1);
    CHECK_EQ_int(s.duration_ms, 195000);
    CHECK(s.position_ms < 5000);  // 新曲从头走时

    // 手动下一曲（回绕）：1 → 2
    src.Next();
    CHECK_EQ_int(src.GetSnapshot().track_index, 2);

    // 删除：删第 2 首（正在播放）→ 引擎停止；计数减一
    const int before = src.delete_count();
    CHECK(src.DeleteAt(2));
    CHECK_EQ_int(src.delete_count(), before + 1);
    CHECK_EQ_int(src.ListTracks().size(), 5);

    // SD 降级：SetSdReady(false) → 列表清空、停止
    src.SetSdReady(false);
    CHECK(!src.SdReady());
    CHECK_EQ_int(src.ListTracks().size(), 0);
    src.SetSdReady(true);
    CHECK_EQ_int(src.ListTracks().size(), 6);  // 恢复默认列表

    // ===== MockMusicFeed 推流脚本 =====
    rlcd_sim::MockMusicFeed feed;
    CHECK(!feed.GetStream().active);

    int ended = 0;
    feed.SetOnEnded([&ended] { ++ended; });
    feed.StartStreamDemo();
    CHECK_EQ_int(feed.demo_start_count(), 1);
    CHECK(feed.demo_running());
    // t0 在首个 Tick 落定：以 10s 为起点推进
    feed.Tick(10000);
    auto st = feed.GetStream();
    CHECK(st.active);
    CHECK_EQ_str(st.title.c_str(), "晴天");
    CHECK_EQ_str(st.artist.c_str(), "周杰伦");
    CHECK_EQ_int(st.position_ms, 0);       // demo_t0=10000，elapsed=0
    CHECK(st.lyric.find("故事的小黄花") != std::string::npos);  // 首段当前句
    CHECK_EQ_int(st.duration_ms, 40000);

    // 推进 9s：跨到第 2 段（8s 边界）→ 当前句滚动
    feed.Tick(19000);
    st = feed.GetStream();
    CHECK_EQ_int(st.position_ms, 9000);
    CHECK(st.lyric.find("从出生那年就飘着") != std::string::npos);  // 第 2 段当前句

    // 自然结束（40s）：active=false + on_ended 恰好一次
    feed.Tick(10000 + 40000);
    CHECK(!feed.GetStream().active);
    CHECK(!feed.demo_running());
    CHECK_EQ_int(ended, 1);
    // 结束后继续 Tick 不重复触发
    feed.Tick(10000 + 50000);
    CHECK_EQ_int(ended, 1);

    // 用户打断：不触发 on_ended（对位 StopMusicPlayback）
    feed.StartStreamDemo();
    feed.Tick(60000);
    CHECK(feed.demo_running());
    feed.StopStreamDemo();
    CHECK(!feed.demo_running());
    CHECK(!feed.GetStream().active);
    CHECK_EQ_int(ended, 1);  // 打断不加计数

    // 手动注入（渲染断言/宿主测试用）：SetStream 停掉脚本 + 单行歌词落 cur
    feed.SetStream(true, "夜曲", "周杰伦");
    feed.SetLyric("播放失败：链接无效或网络异常");
    feed.SetProgress(0, 1);
    st = feed.GetStream();
    CHECK(st.active);
    CHECK_EQ_str(st.title.c_str(), "夜曲");
    std::string prev, cur, next;
    rlcd_ui::MusicModel::SplitLyric(st.lyric, &prev, &cur, &next);
    CHECK_EQ_str(cur.c_str(), "播放失败：链接无效或网络异常");
    CHECK(prev.empty());
}

// ---------- 8.6 MockRecorder：Mock 时钟驱动的录音引擎（工单 16） ----------
// 外部语义对位真机 RecorderManager（managers/recorder_manager.cc）：
// 无卡/低空间拒录 / 序号递增不复用空洞 / 对话暂停冻结走时 / 10 分钟上限自动收尾 /
// 回放进度与播完归位 / 播放中拒删、录音中拒播 / Capture 落盘 WAV 头与时长正确。
void TestMockRecorder() {
    using rlcd_ui::RecorderModel;
    using rlcd_ui::RecorderState;
    rlcd_sim::MockClock clock(10000);
    rlcd_sim::MockRecorder rec(&clock);
    std::string msg;

    // 初始：空闲、SD 可用、无条目
    auto s = rec.GetSnapshot();
    CHECK(s.state == RecorderState::kIdle);
    CHECK(s.sd_available);
    CHECK(rec.ListRecordings().empty());

    // 无卡拒录（降级路径：拒绝 + 文案，不崩溃）
    rec.SetSdAvailable(false);
    CHECK(!rec.StartRecording(&msg));
    CHECK(msg.find("SD") != std::string::npos);
    CHECK(rec.GetSnapshot().state == RecorderState::kIdle);
    rec.SetSdAvailable(true);

    // 空间守卫：<2MB 拒录（边界与 RecorderModel::HasSpace 一致）
    rec.SetFreeBytes(RecorderModel::kMinFreeBytes - 1);
    CHECK(!rec.StartRecording(&msg));
    CHECK(!msg.empty());
    rec.SetFreeBytes(RecorderModel::kMinFreeBytes);

    // 开始录音：走时随 Mock 时钟
    CHECK(rec.StartRecording(&msg));
    s = rec.GetSnapshot();
    CHECK(s.state == RecorderState::kRecording);
    CHECK_EQ_int(s.elapsed_ms, 0);
    clock.Advance(1500);
    CHECK_EQ_int(rec.GetSnapshot().elapsed_ms, 1500);
    // 电平注入（渲染/页面显示的数据源）
    rec.SetLevel(77);
    CHECK_EQ_int(rec.GetSnapshot().level, 77);

    // 对话暂停（工单 16 决策：AI 对话激活自动暂停，冻结走时；结束自动续录）
    rec.SetChatPaused(true);
    CHECK(rec.GetSnapshot().state == RecorderState::kPaused);
    clock.Advance(5000);
    CHECK_EQ_int(rec.GetSnapshot().elapsed_ms, 1500);
    CHECK_EQ_int(rec.GetSnapshot().level, 0);  // 暂停不显示电平
    rec.SetChatPaused(false);
    CHECK(rec.GetSnapshot().state == RecorderState::kRecording);
    clock.Advance(1500);
    CHECK_EQ_int(rec.GetSnapshot().elapsed_ms, 3000);

    // 停止 → 条目落列表：3 秒 = 96000 字节数据 + 44 字节头（16kHz/16bit/mono）
    rec.StopRecording();
    auto entries = rec.ListRecordings();
    CHECK_EQ_int(entries.size(), 1);
    CHECK(entries[0].name == "rec_0001.wav");
    CHECK_EQ_int(entries[0].duration_seconds, 3);
    CHECK_EQ_int(entries[0].size_bytes, 44 + 96000);
    s = rec.GetSnapshot();
    CHECK(s.state == RecorderState::kIdle);
    CHECK(s.message.find("rec_0001.wav") != std::string::npos);

    // 序号滚动：第二条 = rec_0002；删除第一条后新录音 = rec_0003（空洞不复用）
    CHECK(rec.StartRecording(&msg));
    clock.Advance(1000);
    rec.StopRecording();
    CHECK(rec.DeleteRecording(0));
    entries = rec.ListRecordings();
    CHECK_EQ_int(entries.size(), 1);
    CHECK(entries[0].name == "rec_0002.wav");
    CHECK(rec.StartRecording(&msg));
    clock.Advance(500);
    rec.StopRecording();
    entries = rec.ListRecordings();
    CHECK_EQ_int(entries.size(), 2);
    CHECK(entries[1].name == "rec_0003.wav");

    // 10 分钟上限：自动收尾保存（时长恰为 600s，状态回空闲，文案提示上限）
    CHECK(rec.StartRecording(&msg));
    clock.Advance(RecorderModel::kMaxRecordingMs);
    s = rec.GetSnapshot();
    CHECK(s.state == RecorderState::kIdle);
    CHECK(s.message.find("上限") != std::string::npos);
    entries = rec.ListRecordings();
    CHECK_EQ_int(entries.back().duration_seconds, 600);
    CHECK_EQ_int(entries.back().size_bytes, 44 + 19200000);

    // 回放：进度推进 / 总时长 / 播完自动归位；播放中拒删
    CHECK(rec.PlayRecording(0, &msg));
    s = rec.GetSnapshot();
    CHECK(s.state == RecorderState::kPlaying);
    CHECK_EQ_int(s.track_index, 0);
    CHECK_EQ_int(s.total_ms, 1000);  // entries[0] = rec_0002.wav（1 秒）
    clock.Advance(400);
    CHECK_EQ_int(rec.GetSnapshot().elapsed_ms, 400);
    CHECK(!rec.DeleteRecording(0));  // 播放中不可删
    clock.Advance(700);
    s = rec.GetSnapshot();
    CHECK(s.state == RecorderState::kIdle);
    CHECK_EQ_int(s.track_index, -1);

    // 录音中拒播；无效下标拒播
    CHECK(rec.StartRecording(&msg));
    CHECK(!rec.PlayRecording(0, &msg));
    rec.StopRecording();
    CHECK(!rec.PlayRecording(99, &msg));
    // 删除无效下标
    CHECK(!rec.DeleteRecording(99));

    // Capture 落盘（宿主侧验证 WAV 文件头/时长/大小；对位真机 SD 写卡）。
    // 路径全程用原始字节 + C API（fopen/_mkdir）：MinGW std::filesystem 对
    // 含非 ASCII 的 %TEMP%（中文用户名）做编码转换会抛 Illegal byte sequence。
    const char* temp_env = std::getenv("TEMP");
#if defined(_WIN32)
    const std::string sep = "\\";
#else
    const std::string sep = "/";  // Linux 宿主移植性：反斜杠不是分隔符
#endif
    const std::string dir = (temp_env != nullptr && temp_env[0] != '\0')
                                ? std::string(temp_env) + sep + "rlcd_t16_capture"
                                : std::string("rlcd_t16_capture");
    RLCD_TEST_MKDIR(dir.c_str());  // 已存在时失败无妨
    rec.SetCaptureDir(dir);
    const size_t before = rec.ListRecordings().size();
    CHECK(rec.StartRecording(&msg));
    clock.Advance(2000);
    rec.StopRecording();
    entries = rec.ListRecordings();
    CHECK_EQ_int(entries.size(), before + 1);
    const std::string path = dir + sep + entries.back().name;
    FILE* fp = std::fopen(path.c_str(), "rb");
    CHECK(fp != nullptr);
    if (fp != nullptr) {
        char head[44];
        CHECK_EQ_int(std::fread(head, 1, sizeof(head), fp), 44);
        const auto info = RecorderModel::ParseWavHeader(head, sizeof(head));
        CHECK(info.valid);
        CHECK_EQ_int(info.sample_rate, 16000);
        CHECK_EQ_int(info.channels, 1);
        CHECK_EQ_int(info.bits_per_sample, 16);
        CHECK_EQ_int(info.data_size, 64000);  // 2 秒 × 32000 B/s
        std::fseek(fp, 0, SEEK_END);
        CHECK_EQ_int(std::ftell(fp), 44 + 64000);  // 实际文件大小 = 头 + 数据
        std::fclose(fp);
        std::remove(path.c_str());
    }
    rec.SetCaptureDir("");
    RLCD_TEST_RMDIR(dir.c_str());  // 清理临时目录（已空）
}

// ---------- 9. PNG 编码器：文献标准 check value + 结构断言 ----------
void TestPngWriter() {
    // CRC-32 标准 check value（IEEE 802.3 规范样例 "123456789" → 0xCBF43926）
    const uint8_t kCheck[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK_EQ_int(rlcd_sim::png::Crc32(kCheck, 9), 0xCBF43926u);
    // Adler-32 标准 check value（RFC 1950 经典样例 "Wikipedia" → 0x11E60398）
    const uint8_t kWiki[] = {'W', 'i', 'k', 'i', 'p', 'e', 'd', 'i', 'a'};
    CHECK_EQ_int(rlcd_sim::png::Adler32(kWiki, 9), 0x11E60398u);

    // 2×2 灰度图结构：签名 + IHDR 宽高（大端）+ 灰度色型 + IEND 收尾
    const uint8_t img[4] = {0, 255, 255, 0};
    std::vector<uint8_t> png = rlcd_sim::EncodePng(img, 2, 2);
    CHECK(png.size() > 60);
    CHECK_EQ_int(png[0], 0x89);
    CHECK_EQ_int(png[1], 'P');
    CHECK_EQ_int(png[2], 'N');
    CHECK_EQ_int(png[3], 'G');
    // 第一个 chunk：IHDR（长度 13），宽高在 offset 16/20（大端）
    CHECK_EQ_int(png[12], 'I');
    CHECK_EQ_int(png[13], 'H');
    CHECK_EQ_int(png[14], 'D');
    CHECK_EQ_int(png[15], 'R');
    CHECK_EQ_int(png[19], 2);   // width BE 低字节
    CHECK_EQ_int(png[23], 2);   // height BE 低字节
    CHECK_EQ_int(png[24], 8);   // bit depth
    CHECK_EQ_int(png[25], 0);   // color type: grayscale
    // IEND 出现在末尾 12 字节处（len 0 + "IEND" + crc 4）
    CHECK_EQ_int(png[png.size() - 8], 'I');
    CHECK_EQ_int(png[png.size() - 7], 'E');
    CHECK_EQ_int(png[png.size() - 6], 'N');
    CHECK_EQ_int(png[png.size() - 5], 'D');
    // IHDR 的 CRC 与独立重算一致（数据 = "IHDR" + 13 字节）
    uint32_t stored_crc = (static_cast<uint32_t>(png[29]) << 24) |
                          (static_cast<uint32_t>(png[30]) << 16) |
                          (static_cast<uint32_t>(png[31]) << 8) | png[32];
    CHECK_EQ_int(stored_crc, rlcd_sim::png::Crc32(png.data() + 12, 17));
}

// ---------- 9.5 MockPics：图片浏览 Mock 数据面（工单 17） ----------
// 阶段 1 无 LVGL/TJpgDec：只断言纯数据面（fixture 装载/排序/删除/降级/
// 解码器注入接缝）；真实 JPEG 解码走查在阶段 2 渲染测试（§15）。
void TestMockPics() {
    rlcd_sim::MockPics pics;

    // 出厂 = 5 个内置 fixture，文件名升序（big/broken/lines/photo/tiny）
    CHECK(pics.Ready());
    auto items = pics.List();
    CHECK_EQ_int(items.size(), 5);
    CHECK(items[0].name == "big.jpg");
    CHECK(items[1].name == "broken.jpg");
    CHECK(items[2].name == "lines.jpg");
    CHECK(items[3].name == "photo.jpg");
    CHECK(items[4].name == "tiny.jpg");
    CHECK(items[0].size_bytes > 0);          // fixture 尺寸已知
    CHECK(pics.StatusMessage().empty());      // 正常态无降级文案
    CHECK(pics.Directory() == "/sdcard/pic");

    // 删除：按名删除 + 计数 + 再删同名失败
    CHECK(pics.Remove("big.jpg"));
    CHECK_EQ_int(pics.remove_count(), 1);
    CHECK_EQ_int(pics.List().size(), 4);
    CHECK(!pics.Remove("big.jpg"));
    CHECK(!pics.Remove("../etc/passwd"));     // 不存在即失败（真机侧另有路径安全闸门）

    // 解码器注入接缝：未绑定 → 优雅报错；绑定假解码器 → 透传数据
    rlcd_ui::PicDecoded out;
    std::string err;
    rlcd_ui::PicDecodeHint hint{400, 244};
    CHECK(!pics.Decode("photo.jpg", hint, &out, &err));
    CHECK(!err.empty());                      // "解码器未绑定"
    CHECK(!pics.Decode("missing.jpg", hint, &out, &err));
    pics.SetDecoder([](const uint8_t* data, size_t len,
                       rlcd_ui::PicDecoded* o, std::string* e) {
        (void)e;
        o->storage.assign(data, data + len);
        o->offset = 0;
        o->width = 2;
        o->height = 2;
        o->orig_width = 2;
        o->orig_height = 2;
        return true;
    });
    const int dec0 = pics.decode_count();
    CHECK(pics.Decode("photo.jpg", hint, &out, &err));
    CHECK_EQ_int(pics.decode_count(), dec0 + 1);
    CHECK_EQ_int(out.width, 2);
    CHECK(!out.storage.empty());

    // 拔卡降级：Ready=false / 空列表 / 文案含提示 / 解码拒绝
    pics.SetSdPresent(false);
    CHECK(!pics.Ready());
    CHECK_EQ_int(pics.List().size(), 0);
    CHECK(!pics.StatusMessage().empty());
    CHECK(!pics.Remove("photo.jpg"));
    CHECK(!pics.Decode("photo.jpg", hint, &out, &err));

    // Reset：恢复 fixture 与在位状态（浏览器面板"恢复内置 fixture"同一路径）
    pics.Reset();
    CHECK(pics.Ready());
    CHECK_EQ_int(pics.List().size(), 5);
    CHECK_EQ_int(pics.remove_count(), 0);

    // AddFile 注入 + 排序保持
    const uint8_t fake[] = {0xFF, 0xD8, 0xFF, 0xD9};
    pics.AddFile("aaa_injected.jpg", fake, sizeof(fake));
    items = pics.List();
    CHECK_EQ_int(items.size(), 6);
    CHECK(items[0].name == "aaa_injected.jpg");  // 升序首位
}

// ---------- MockWebConfig：占位 URL + 确定性会话 token（工单 08 / 工单 60） ----------
// HTTP 本体不进模拟器；Mock 只提供页面渲染所需的 URL/扫码串/倒计时/脚注。
// 工单 60：token 必须**确定性**（真机每次 Start 随机 → 字节不可复现），否则
// 23_webcfg_qr 字节基线无法守；扫码串形态与生产公式（WebConfigModel::BuildScanUrl）
// 的同源断言在 sim/tests/test_sim_render.cc §12.2（阶段 2 链接 apps 层）。
void TestMockWebConfig() {
    rlcd_sim::MockWebConfig wc;
    // 默认：TEST-NET-1 占位地址（不会命中真实主机）+ 12 位 hex 确定性 token
    CHECK(wc.GetUrl() == "http://192.0.2.1/");
    CHECK(wc.token() == rlcd_sim::MockWebConfig::kMockToken);
    CHECK_EQ_int(wc.token().size(), 12);
    CHECK(wc.GetScanUrl() == "http://192.0.2.1/?t=0a1b2c3d4e5f");
    CHECK(!wc.IsRunning());
    CHECK_EQ_int(wc.IdleRemainingSeconds(), 0);  // 未运行 → 0（与真机同语义）

    // 开/关计数与运行态（渲染快照断言用）
    std::string msg;
    CHECK(wc.Open(&msg));
    CHECK(!msg.empty());
    CHECK(wc.IsRunning());
    CHECK_EQ_int(wc.open_count(), 1);
    CHECK_EQ_int(wc.IdleRemainingSeconds(), 600);  // 满额倒计时（10 分钟）
    wc.Close();
    CHECK(!wc.IsRunning());
    CHECK_EQ_int(wc.close_count(), 1);
    CHECK_EQ_int(wc.IdleRemainingSeconds(), 0);

    // 注入面：换 URL / 换 token（形态断言：token 变 → 扫码串变）
    wc.SetUrl("http://10.0.0.23/");
    CHECK(wc.GetScanUrl() == "http://10.0.0.23/?t=0a1b2c3d4e5f");
    wc.SetToken("ffffffffffff");
    CHECK(wc.GetScanUrl() == "http://10.0.0.23/?t=ffffffffffff");
    CHECK(wc.GetUrl() == "http://10.0.0.23/");  // 屏显裸地址不受 token 影响
    // 降级形态：token 空 → 扫码串 = 裸地址（真机同语义：API 侧全 403）
    wc.SetToken("");
    CHECK(wc.GetScanUrl() == "http://10.0.0.23/");
    // 未连 WiFi 形态：URL 空 → 扫码串空（页面显示"URL 不可用"、QR 隐藏）
    wc.SetUrl("");
    CHECK(wc.GetScanUrl().empty());
    wc.SetIdleRemainingSeconds(42);
    CHECK(wc.Open(&msg));
    CHECK_EQ_int(wc.IdleRemainingSeconds(), 42);
    // 脚注明示"仅真机"（模拟器不跑 HTTP 服务本体）
    CHECK(wc.GetNote().find("真机") != std::string::npos);
}

}  // namespace

int main() {
    EventLog log;
    TestRawPassthrough(log);
    TestShortPressReleaseJudged(log);
    TestLongPress(log);
    TestDoubleClick(log);
    TestDoubleClickWindowBoundary(log);
    TestDoubleClickThenHold(log);
    TestTripleClick(log);
    TestIsIdle(log);
    TestMockServices();
    TestMockPomodoro();
    TestMockMusic();
    TestMockRecorder();
    TestPngWriter();
    TestMockPics();
    TestMockWebConfig();  // 工单 60：占位 URL + 确定性会话 token / 扫码串形态

    std::printf("sim core tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
