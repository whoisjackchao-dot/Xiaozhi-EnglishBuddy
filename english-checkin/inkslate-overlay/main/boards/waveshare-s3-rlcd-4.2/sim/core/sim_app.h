#ifndef RLCD_SIM_CORE_SIM_APP_H
#define RLCD_SIM_CORE_SIM_APP_H

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <vector>

#include <lvgl.h>

#include "sim/core/mock_services.h"
#include "ui/apps/calendar_page.h"
#include "ui/apps/calendar_page.h"
#include "ui/apps/dayview_page.h"
#include "ui/apps/english_page.h"
#include "ui/apps/hello_page.h"
#include "ui/apps/home_page.h"
#include "ui/apps/key_feedback_overlay.h"
#include "ui/apps/list_demo_page.h"
#include "ui/apps/memo_page.h"
#include "ui/apps/menu_page.h"
#include "ui/apps/music_page.h"
#include "ui/apps/pics_page.h"
#include "ui/apps/pomodoro_page.h"
#include "ui/apps/recorder_page.h"
#include "ui/apps/settings_page.h"
#include "ui/apps/webcfg_page.h"
#include "ui/apps/weather_page.h"
#include "ui/apps/worldclock_page.h"
#include "ui/framework/key_state_machine.h"
#include "ui/framework/log_sink.h"
#include "ui/framework/page_registry.h"
#include "ui/framework/ui_router.h"

namespace rlcd_sim {

// 模拟器宿主壳：与真机 ui/host/ui_host.cc 对位，WASM / SDL / Win32 / 宿主测试共用。
//
// 职责（探索笔记 05 §4 "模拟器宿主壳"）：
// - lv_init + lv_display_create(400,300) + RGB565 partial buffer；
// - flush_cb 复刻真机 1-bit 阈值管线（custom_lcd_display.cc Lvgl_flush_cb：
//   RGB565 < 0x7FFF → 黑，否则白；纯阈值无抖动）→ 写入 framebuffer_（0/255）；
// - executor = 主循环命令队列（工单 02 契约：投递/执行分离，绝不内联执行防重入）；
// - 键盘原始事件 → KeyStateMachine（spec 语义：松手短按/双键统一 550ms 长按/双击）→
//   UiRouter::PostKey；
// - Mock services 注入（AppContext），页面代码零改动切换；
// - 1Hz PostRedraw（对位真机 DataUpdateTask 周期投递）。
//
// 线程：单线程泵（Step 由宿主主循环/RAF/测试驱动），无锁。
// 实例：进程内单实例（LVGL tick 回调经静态指针转发）。
class SimApp {
public:
    static constexpr int kWidth = 400;
    static constexpr int kHeight = 300;

    SimApp();
    ~SimApp();
    SimApp(const SimApp&) = delete;
    SimApp& operator=(const SimApp&) = delete;

    // 初始化 LVGL/显示/服务/注册表/路由并激活主菜单页（工单 05 起模拟器开机
    // 即进框架门面；工单 14 起真机 boot 同样默认直达主菜单）。
    // wall_ms = 宿主单调时钟起点。
    void Init(uint32_t wall_ms);

    // 推进一帧：时钟同步 → 按键 Tick → drain 队列 → lv_timer_handler → 1Hz 重绘投递。
    void Step(uint32_t wall_ms);

    // 原始按键输入（键盘/GPIO 模拟）；语义事件由状态机产出后 PostKey 投递。
    void PressDown(rlcd_ui::Key key, uint32_t wall_ms);
    void PressUp(rlcd_ui::Key key, uint32_t wall_ms);

    // 模拟时间加速倍率（工单 13）：Step 的墙钟增量 ×scale 后进入仿真时钟。
    // 番茄钟 25 分钟倒计时在 ×60 下 25 秒走完，浏览器可全流程走查；
    // 按键长按/双击窗口同倍率缩放（时序语义不变，只是整体变快）。
    void SetTimeScale(float scale) { time_scale_ = scale > 0.0f ? scale : 1.0f; }
    float time_scale() const { return time_scale_; }

    // 1-bit 帧缓冲：kWidth*kHeight 字节，行主序，0=黑 255=白。指针在 Init 后稳定。
    const uint8_t* framebuffer() const { return framebuffer_.data(); }
    uint32_t sim_millis() const { return sim_ms_; }
    bool initialized() const { return initialized_; }

    MockServices& mocks() { return mocks_; }
    rlcd_ui::PageRegistry& registry() { return registry_; }
    rlcd_ui::UiRouter& router() { return *router_; }
    // 页面根容器的父容器（对位真机 g_ui_root）：渲染测试断言常驻对象树数量
    // （工单 23 常驻内存预算：destroy-before-build 下任意时刻至多 1 棵页面树）。
    lv_obj_t* ui_root() const { return ui_root_; }
    rlcd_ui::MenuPage& menu() { return *menu_; }
    rlcd_ui::HomePage& home() { return *home_; }
    rlcd_ui::MemoPage& memo() { return *memo_; }
    rlcd_ui::HelloPage& hello() { return *hello_; }
    rlcd_ui::ListDemoPage& listdemo() { return *listdemo_; }
    rlcd_ui::MusicPage& music() { return *music_; }
    rlcd_ui::PomodoroPage& pomodoro() { return *pomodoro_; }
    rlcd_ui::RecorderPage& recorder() { return *recorder_; }
    rlcd_ui::SettingsPage& settings() { return *settings_; }
    rlcd_ui::WebConfigPage& webcfg() { return *webcfg_; }
    rlcd_ui::CalendarPage& calendar() { return *calendar_; }
    rlcd_ui::DayViewPage& dayview() { return *dayview_; }
    rlcd_ui::WorldClockPage& worldclock() { return *worldclock_; }
    rlcd_ui::WeatherPage& weather() { return *weather_; }
    rlcd_ui::PicsPage& pics() { return *pics_; }
    rlcd_ui::EnglishPage& english() { return *english_; }
    // 按键视觉反馈覆盖层（工单 54；与真机 ui_host 同款接线）
    rlcd_ui::KeyFeedbackOverlay& keyfb() { return *keyfb_; }

private:
    void DrainQueue();
    static void LvglFlushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* color_p);
    static uint32_t LvglTickCb();

    static SimApp* self_;  // LVGL tick/flush 回调无用户上下文；单实例约定

    class ConsoleLogSink : public rlcd_ui::LogSink {
    public:
        void Write(rlcd_ui::LogLevel level, const char* tag, const char* message) override;
    };

    bool initialized_ = false;
    uint32_t last_wall_ms_ = 0;
    uint32_t sim_ms_ = 0;
    uint32_t last_redraw_ms_ = 0;
    float time_scale_ = 1.0f;  // 模拟时间加速倍率（工单 13，SetTimeScale）

    std::vector<uint8_t> framebuffer_;   // kWidth*kHeight，0/255
    std::vector<uint16_t> draw_buffers_; // RGB565 partial ×2（各 kWidth*60 px）
    lv_display_t* display_ = nullptr;
    lv_obj_t* ui_root_ = nullptr;        // 页面 Build 的父容器（对位真机 ui_root）

    ConsoleLogSink log_sink_;
    MockServices mocks_;
    rlcd_ui::PageRegistry registry_;
    std::unique_ptr<rlcd_ui::UiRouter> router_;
    // 按键视觉反馈覆盖层（工单 54）：声明先于页面 → 析构晚于页面（覆盖层
    // 析构只删自己的对象树，与页面树无依赖，顺序仅为确定性）
    std::unique_ptr<rlcd_ui::KeyFeedbackOverlay> keyfb_;
    std::unique_ptr<rlcd_ui::MenuPage> menu_;
    std::unique_ptr<rlcd_ui::HomePage> home_;
    std::unique_ptr<rlcd_ui::MemoPage> memo_;
    std::unique_ptr<rlcd_ui::HelloPage> hello_;
    std::unique_ptr<rlcd_ui::ListDemoPage> listdemo_;
    std::unique_ptr<rlcd_ui::MusicPage> music_;
    std::unique_ptr<rlcd_ui::PomodoroPage> pomodoro_;
    std::unique_ptr<rlcd_ui::RecorderPage> recorder_;
    std::unique_ptr<rlcd_ui::SettingsPage> settings_;
    std::unique_ptr<rlcd_ui::WebConfigPage> webcfg_;
    std::unique_ptr<rlcd_ui::CalendarPage> calendar_;
    std::unique_ptr<rlcd_ui::DayViewPage> dayview_;
    std::unique_ptr<rlcd_ui::WorldClockPage> worldclock_;
    std::unique_ptr<rlcd_ui::WeatherPage> weather_;
    std::unique_ptr<rlcd_ui::PicsPage> pics_;
    std::unique_ptr<rlcd_ui::EnglishPage> english_;
    std::deque<std::function<void()>> queue_;  // executor 命令队列（UI 线程 drain）

    std::unique_ptr<rlcd_ui::KeyStateMachine> key_boot_;
    std::unique_ptr<rlcd_ui::KeyStateMachine> key_user_;
};

}  // namespace rlcd_sim

#endif  // RLCD_SIM_CORE_SIM_APP_H
