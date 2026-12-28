#include "sim/core/sim_app.h"

#include <cstdio>
#include <cstring>

#include "sim/core/pic_decoder.h"  // 工单 17：TJpgDec 解码注入 MockPics

namespace rlcd_sim {

SimApp* SimApp::self_ = nullptr;

// partial render buffer 高度（行）：400×60 px × 2 buffer ≈ 96KB，
// 真机 esp_lvgl_port 默认 100 行，量级一致即可（partial 模式不影响最终像素）
static constexpr int kDrawBufLines = 60;

SimApp::SimApp() {
    framebuffer_.assign(static_cast<size_t>(kWidth) * kHeight, 0);
    draw_buffers_.assign(static_cast<size_t>(kWidth) * kDrawBufLines * 2, 0);
}

SimApp::~SimApp() {
    if (self_ == this) {
        self_ = nullptr;
    }
    // 语义标签公告板清理（工单 54）：值语义条目本无害，但跨 SimApp 实例
    //（宿主测试多轮）清空可保观察面确定性
    rlcd_ui::KeySemanticsBoard::Instance().ClearAll();
}

void SimApp::ConsoleLogSink::Write(rlcd_ui::LogLevel level, const char* tag,
                                   const char* message) {
    static const char* kLevelNames[] = {"D", "I", "W", "E"};
    std::printf("[%s][%s] %s\n", kLevelNames[static_cast<int>(level)], tag, message);
}

void SimApp::Init(uint32_t wall_ms) {
    if (initialized_) {
        return;
    }
    self_ = this;
    last_wall_ms_ = wall_ms;
    sim_ms_ = 0;
    mocks_.clock.SetMillis(0);

    lv_init();
    lv_tick_set_cb(&SimApp::LvglTickCb);

    // 显示：RGB565 partial render，flush 时阈值转 1-bit（与真机管线逐像素一致）
    display_ = lv_display_create(kWidth, kHeight);
    uint8_t* buf = reinterpret_cast<uint8_t*>(draw_buffers_.data());
    size_t half = draw_buffers_.size() * sizeof(uint16_t) / 2;
    lv_display_set_buffers(display_, buf, buf + half, static_cast<uint32_t>(half),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display_, &SimApp::LvglFlushCb);
    lv_display_set_user_data(display_, this);

    // 屏幕底色黑（反射屏白底黑字/黑底白字都由页面自管；这里对齐真机开机底色）
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    lv_obj_set_style_bg_opa(lv_screen_active(), LV_OPA_COVER, 0);

    // 页面根容器：全屏透明（对位真机 ui_host 的 ui_root）
    ui_root_ = lv_obj_create(lv_screen_active());
    lv_obj_set_size(ui_root_, kWidth, kHeight);
    lv_obj_set_pos(ui_root_, 0, 0);
    lv_obj_set_style_bg_opa(ui_root_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ui_root_, 0, 0);
    lv_obj_set_style_pad_all(ui_root_, 0, 0);
    lv_obj_remove_flag(ui_root_, LV_OBJ_FLAG_SCROLLABLE);

    // 路由：executor = 主循环命令队列（绝不内联执行——工单 02 契约）
    router_ = std::make_unique<rlcd_ui::UiRouter>(
        registry_,
        [this](std::function<void()> fn) { queue_.push_back(std::move(fn)); },
        &log_sink_);
    router_->SetParent(ui_root_);
    // 全局兜底 BOOT 双击 = 开始/停止 AI 对话（工单 04；与真机 DeviceAudio 对位）
    router_->SetFallbackAudio(&mocks_.audio);
    // 工单 06：MockAudio 联动 MockChatFeed（ToggleChat 启动/打断脚本化演示对话）。
    // 工单 43：主页即对话页——对话流接主页（粘性根页模式：对话结束不跳页，
    // 主页自身两态过渡），与真机 ui_host 同款接线。
    mocks_.audio.SetChat(&mocks_.chat);
    router_->SetChatFlow(&mocks_.chat, rlcd_ui::HomePage::kPageId,
                         /*sticky_chat_page=*/true);
    // 退出框架（返回栈空的 GoBack / 顶层 BOOT 长按）后自动回主页门面页——
    // 与真机 ui_host 同款策略（工单 43 起根页面 = 主页）。
    router_->SetOnCurrentPageChanged([this](rlcd_ui::Page* current) {
        if (current == nullptr) {
            router_->NavigateTo(rlcd_ui::HomePage::kPageId);
        }
    });

    // Mock 服务注入（AppContext；页面代码与真机同一份）
    rlcd_ui::AppContext ctx;
    ctx.nav = router_.get();
    ctx.settings = &mocks_.settings;
    ctx.weather = &mocks_.weather;
    ctx.calendar = &mocks_.calendar;
    ctx.audio = &mocks_.audio;
    ctx.chat = &mocks_.chat;
    ctx.clock = &mocks_.clock;
    ctx.battery = &mocks_.battery;
    ctx.env = &mocks_.env;          // 工单 35：环境温湿度（状态栏）
    ctx.system = &mocks_.system;
    ctx.webcfg = &mocks_.webcfg;
    ctx.pics = &mocks_.pics;
    ctx.memo = &mocks_.memo;   // 工单 43：备忘（主页右列 + 备忘 App）
    ctx.english = &mocks_.english;  // M1：英语打卡（纯内存引擎）
    ctx.log = &log_sink_;
    // 图片浏览（工单 17）：MockPics 的 JPEG 解码经 TJpgDec 注入（fixture 为
    // 编译期 C 数组；阶段 1 纯逻辑测试不绑定 → Decode 优雅报"解码器未绑定"）
    mocks_.pics.SetDecoder(
        [](const uint8_t* data, size_t len, rlcd_ui::PicDecoded* out, std::string* err) {
            return TjpgdDecodeRgb888(data, len, out, err);
        });

    // 按键视觉反馈覆盖层（工单 54）：与真机 ui_host 同款接线——挂 screen
    //（ui_root 之后建 → 恒在页面树最上层），UiRouter::ExecuteKey 单点注入，
    // 键盘/面板/宿主测试注入与真机 Button 三端同源。
    keyfb_ = std::make_unique<rlcd_ui::KeyFeedbackOverlay>(ctx);
    keyfb_->Build(lv_screen_active());
    router_->SetKeyObserver(keyfb_.get());

    // 注册内置 App（注册顺序 = 主菜单追加段顺序；菜单页最先注册，
    // 槽位排序由 MenuModel 负责，见 ui/apps/menu_model.h）。
    menu_ = std::make_unique<rlcd_ui::MenuPage>(ctx, &registry_);
    registry_.Register(menu_.get());
    // 主页仪表盘（工单 43）：启动默认页 / 常驻根页 / 对话页三位一体；
    // b2 状态行条件图标数据源 = MockPomodoro/MockRecorder（与真机同款注入）
    home_ = std::make_unique<rlcd_ui::HomePage>(ctx, &mocks_.pomodoro, &mocks_.recorder);
    registry_.Register(home_.get());
    // 47 R3：旧 ChatPage 拆除（对话呈现 = 主页对话态；ChatFeed mock 仍注入 ctx）
    hello_ = std::make_unique<rlcd_ui::HelloPage>(ctx);
    registry_.Register(hello_.get());
    listdemo_ = std::make_unique<rlcd_ui::ListDemoPage>(ctx);
    registry_.Register(listdemo_.get());
    // 备忘 App（工单 43）：顶替 listdemo 菜单位置（注册序 = 菜单追加段序）
    memo_ = std::make_unique<rlcd_ui::MemoPage>(ctx);
    registry_.Register(memo_.get());
    // 番茄钟（工单 13）：槽位 id "pomodoro"，注册后主菜单槽位自动点亮；
    // 数据源 = MockPomodoro（挂同一 MockClock，拨钟/加速即走秒）
    pomodoro_ = std::make_unique<rlcd_ui::PomodoroPage>(ctx, &mocks_.pomodoro);
    registry_.Register(pomodoro_.get());
    // 音乐 App（工单 15）：槽位 id "music"，双源注入——本地 = MockMusicSource
    // （MusicEngine 状态机 + MockClock 走时），推流 = MockMusicFeed（脚本演示）。
    // 推流自然结束的退页接线对位真机 SwitchToWeatherPage：正停留在音乐页
    // 才 GoBack（返回拉起前页面），否则不打扰当前画面。
    music_ = std::make_unique<rlcd_ui::MusicPage>(ctx, &mocks_.music, &mocks_.music_feed);
    registry_.Register(music_.get());
    mocks_.music_feed.SetOnEnded([this] {
        if (std::strcmp(router_->GetCurrentPageId(), rlcd_ui::MusicPage::kPageId) == 0) {
            router_->GoBack();
        }
    });
    // 录音机（工单 16）：槽位 id "recorder"，数据源 = MockRecorder（挂同一
    // MockClock，拨钟即走时；守卫链/暂停/上限/回放语义对位真机 manager）
    recorder_ = std::make_unique<rlcd_ui::RecorderPage>(ctx, &mocks_.recorder);
    registry_.Register(recorder_.get());
    settings_ = std::make_unique<rlcd_ui::SettingsPage>(ctx);
    registry_.Register(settings_.get());
    // Web 配置页（工单 08）：HTTP 本体不进模拟器，页面以 Mock 占位 URL 渲染 QR
    webcfg_ = std::make_unique<rlcd_ui::WebConfigPage>(ctx);
    registry_.Register(webcfg_.get());
    // 月历页（工单 10）：注册即点亮主菜单 "calendar" 槽位（README §2.7 契约）。
    // 工单 41：注入注册表指针（KEY 长按查 dayview 页跳转，MenuPage 同款模式）。
    calendar_ = std::make_unique<rlcd_ui::CalendarPage>(ctx, &registry_);
    registry_.Register(calendar_.get());
    // 日视图页（工单 41）：月历的单日子视图——注册表可达（navigate/screen），
    // 不进主菜单（MenuModel 隐藏名单，与真机 ui_host 同款决策）
    dayview_ = std::make_unique<rlcd_ui::DayViewPage>(ctx);
    registry_.Register(dayview_.get());
    worldclock_ = std::make_unique<rlcd_ui::WorldClockPage>(ctx);
    registry_.Register(worldclock_.get());
    // 天气页（工单 12）：注册即点亮主菜单 "weather" 槽位（§2.7 契约）
    weather_ = std::make_unique<rlcd_ui::WeatherPage>(ctx);
    registry_.Register(weather_.get());
    // 图片浏览（工单 17）：注册即点亮主菜单 "pics" 槽位（§2.7 契约）
    pics_ = std::make_unique<rlcd_ui::PicsPage>(ctx);
    registry_.Register(pics_.get());
    // 英语打卡（M1）：注册序在末尾（主菜单追加第 13 项，与真机同序）。
    english_ = std::make_unique<rlcd_ui::EnglishPage>(ctx);
    registry_.Register(english_.get());

    // SystemControl::ApplySetting 的模拟器落点（对位真机 DeviceSystemControl）：
    // menu_layout 变更 → 菜单页重读排布即时生效（真机经 UiRouter::PostTask，
    // 模拟器 OnKey 即在主循环 UI 线程，直调等价）。其余 key 仅记录计数。
    mocks_.system.SetOnApply([this](const char* key) {
        if (key != nullptr && std::strcmp(key, "menu_layout") == 0) {
            menu_->ReloadLayoutFromSettings();
        }
    });

    // 按键状态机（framework 同源实现，与真机 ui_host 共用）：
    // 双键统一 550ms（2026-12-19 用户调优两轮终值；原 BOOT 800 / KEY 700），双击窗口 400ms
    auto on_key = [this](const rlcd_ui::KeyEvent& ev) { router_->PostKey(ev); };
    rlcd_ui::KeyStateMachine::Config boot_cfg{550, 400};
    rlcd_ui::KeyStateMachine::Config user_cfg{550, 400};
    key_boot_ = std::make_unique<rlcd_ui::KeyStateMachine>(rlcd_ui::Key::kBoot, boot_cfg, on_key);
    key_user_ = std::make_unique<rlcd_ui::KeyStateMachine>(rlcd_ui::Key::kUser, user_cfg, on_key);

    // 开机直达主页仪表盘（工单 43：启动页/常驻根页；工单 05 起模拟器以门面页
    // 开机，工单 43 起门面 = 主页，真机 ui_host 同款）
    router_->NavigateTo(rlcd_ui::HomePage::kPageId);
    DrainQueue();

    initialized_ = true;
}

void SimApp::Step(uint32_t wall_ms) {
    if (!initialized_) {
        return;
    }
    // 时钟推进：wall_ms 回退（页面刷新等）按 0 处理，单调不回退；
    // ×time_scale_ = 模拟时间加速（工单 13：番茄钟长倒计时浏览器可走查）
    uint32_t delta = wall_ms > last_wall_ms_ ? wall_ms - last_wall_ms_ : 0;
    last_wall_ms_ = wall_ms;
    if (time_scale_ != 1.0f) {
        delta = static_cast<uint32_t>(delta * time_scale_);
    }
    sim_ms_ += delta;
    mocks_.clock.SetMillis(sim_ms_);

    // 脚本化演示对话时间线推进（工单 06；在按键 Tick 之前，
    // 本帧双击触发的 ToggleChat 以当前仿真时刻为演示起点）
    mocks_.chat.Tick(sim_ms_);
    // 脚本化推流音乐时间线推进（工单 15：歌词滚动/进度/自然结束退页，
    // 与真机 MusicPlaybackTask 独立于页面轮询驱动的语义对位）
    mocks_.music_feed.Tick(sim_ms_);

    // 录音机暂停策略（工单 16）：对话激活期间录音自动暂停、结束自动续录
    //（对位真机 RecorderManager 轮询 DeviceState 的暂停决策）
    mocks_.recorder.SetChatPaused(mocks_.chat.GetState() != rlcd_ui::ChatState::kIdle);

    // 按键定时器（长按阈值 / 双击窗口）
    key_boot_->Tick(sim_ms_);
    key_user_->Tick(sim_ms_);

    DrainQueue();
    lv_timer_handler();

    // 1Hz 周期重绘（对位真机 DataUpdateTask::RequestRedraw）
    if (sim_ms_ - last_redraw_ms_ >= 1000) {
        last_redraw_ms_ += 1000;
        router_->PostRedraw();
        DrainQueue();
    }
}

void SimApp::PressDown(rlcd_ui::Key key, uint32_t wall_ms) {
    (void)wall_ms;  // 时间戳以仿真时钟为准（与 Step 同源，测试可确定）
    if (key == rlcd_ui::Key::kBoot) {
        key_boot_->OnRawPressDown(sim_ms_);
    } else {
        key_user_->OnRawPressDown(sim_ms_);
    }
}

void SimApp::PressUp(rlcd_ui::Key key, uint32_t wall_ms) {
    (void)wall_ms;
    if (key == rlcd_ui::Key::kBoot) {
        key_boot_->OnRawRelease(sim_ms_);
    } else {
        key_user_->OnRawRelease(sim_ms_);
    }
}

void SimApp::DrainQueue() {
    // 逐条排空；执行中允许再入队（本页 OnKey→导航等），同帧处理完
    while (!queue_.empty()) {
        std::function<void()> fn = std::move(queue_.front());
        queue_.pop_front();
        fn();
    }
}

void SimApp::LvglFlushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* color_p) {
    SimApp* self = static_cast<SimApp*>(lv_display_get_user_data(disp));
    const uint16_t* buffer = reinterpret_cast<const uint16_t*>(color_p);
    for (int y = area->y1; y <= area->y2; ++y) {
        uint8_t* row = &self->framebuffer_[static_cast<size_t>(y) * kWidth + area->x1];
        for (int x = area->x1; x <= area->x2; ++x) {
            // 真机管线逐像素复刻（custom_lcd_display.cc:48）：< 0x7FFF → 黑
            *row++ = (*buffer < 0x7FFF) ? 0 : 255;
            ++buffer;
        }
    }
    lv_display_flush_ready(disp);
}

uint32_t SimApp::LvglTickCb() {
    return self_ ? self_->sim_ms_ : 0;
}

}  // namespace rlcd_sim
