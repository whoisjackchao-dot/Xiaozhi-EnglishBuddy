// 真机宿主壳实现（工单 02 建立；工单 04 接入同源按键状态机 + 控制面）
#include "ui/host/ui_host.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <lvgl.h>

#include <functional>
#include <mutex>

#include "application.h"          // Application::Schedule / GetInstance
#include "custom_lcd_display.h"   // rlcd()（开机对比度）/ 音乐页显隐宿主
#include "display.h"              // DisplayLockGuard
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
#include "ui/apps/settings_model.h"
#include "ui/apps/settings_page.h"
#include "ui/apps/weather_page.h"
#include "ui/apps/webcfg_page.h"
#include "ui/apps/worldclock_page.h"
#include "ui/framework/app_context.h"
#include "ui/framework/key_state_machine.h"
#include "ui/framework/page_registry.h"
#include "ui/framework/ui_router.h"
#include "ui/host/control_plane.h"
#include "ui/host/device_services.h"
#include "ui/host/pic_store.h"
#include "ui/host/web_config_server.h"

#define TAG "UiHost"

namespace rlcd_ui {
namespace host {
namespace {

// 进程生命周期单例（设备从不 teardown；避免堆分配失败路径）
PageRegistry g_registry;
UiRouter* g_router = nullptr;
CustomLcdDisplay* g_display = nullptr;
lv_obj_t* g_ui_root = nullptr;

// 真机 executor：把任务转投 Application 主循环，执行时持显示锁。
// 这是"投递/执行分离"契约的真机侧落点：任务绝不在调用线程内联执行。
void DeviceExecutor(std::function<void()> task) {
    CustomLcdDisplay* display = g_display;
    Application::GetInstance().Schedule([display, task]() {
        DisplayLockGuard guard(display);
        task();
    });
}

// ==================== 按键状态机（工单 04，与模拟器同源） ====================
//
// 链路：iot_button 原始按下/松开（板级 .cc）→ PostRawKey → KeyStateMachine
//       → 语义事件（松手短按 / 双键统一 550ms 长按 / 400ms 窗口双击）
//       → UiRouter::PostKey → 当前页 OnKey → 未消费走路由全局兜底。
// 语义实现与模拟器共享 ui/framework/key_state_machine.cc（同一份规则，
// 边界用例见 sim/tests/test_sim_core.cc）。
//
// 线程：PostRawKey 在 iot_button 回调线程，Tick 在 esp_timer 任务，
// 两者用 g_key_mutex 串行化（host 层允许加锁；framework 依旧绝不自锁）。
// Tick 定时器按需启停：有进行中按键序列才以 10ms 周期跑，空闲即停（零唤醒）。
std::mutex g_key_mutex;
esp_timer_handle_t g_key_timer = nullptr;
bool g_key_timer_running = false;
constexpr int64_t kKeyTickPeriodUs = 10 * 1000;  // 10ms：长按/双击窗口抖动不可感知

void OnSemanticKey(const KeyEvent& event) {
    if (g_router != nullptr) {
        g_router->PostKey(event);  // 框架未激活时内部短路（工单 14 起框架常驻激活）
    }
}

// 阈值（2026-12-19 用户调优两轮终值：双键统一 550ms）/ 双击窗口 400ms
KeyStateMachine g_key_boot{Key::kBoot, KeyStateMachine::Config{550, 400}, OnSemanticKey};
KeyStateMachine g_key_user{Key::kUser, KeyStateMachine::Config{550, 400}, OnSemanticKey};

uint32_t NowMillis() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

void KeyTickTimerCb(void*) {
    std::lock_guard<std::mutex> lock(g_key_mutex);
    const uint32_t now = NowMillis();
    g_key_boot.Tick(now);
    g_key_user.Tick(now);
    // 两键都空闲 → 停掉周期定时器（下次按键事件再启动）
    if (g_key_timer_running && g_key_boot.IsIdle() && g_key_user.IsIdle()) {
        esp_timer_stop(g_key_timer);
        g_key_timer_running = false;
    }
}

void EnsureTickTimerRunning() {
    // 调用方须已持 g_key_mutex
    if (g_key_timer == nullptr) {
        const esp_timer_create_args_t args = {
            .callback = &KeyTickTimerCb,
            .arg = nullptr,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "ui_key_tick",
            .skip_unhandled_events = false,
        };
        if (esp_timer_create(&args, &g_key_timer) != ESP_OK) {
            g_key_timer = nullptr;
            ESP_LOGE(TAG, "按键 Tick 定时器创建失败");
            return;
        }
    }
    if (!g_key_timer_running && (!g_key_boot.IsIdle() || !g_key_user.IsIdle())) {
        if (esp_timer_start_periodic(g_key_timer, kKeyTickPeriodUs) == ESP_OK) {
            g_key_timer_running = true;
        }
    }
}

}  // namespace

void Initialize(CustomLcdDisplay* display) {
    if (g_router != nullptr) {
        ESP_LOGW(TAG, "Initialize 重复调用，忽略");
        return;
    }
    g_display = display;

    // 框架全部 LVGL 操作（建 root / 开机导航）在显示锁内进行；
    // 调用点（CustomLcdDisplay 构造末尾）未持锁，这里自己加。
    DisplayLockGuard guard(display);

    // root 容器：全屏、透明、无边框无内边距。页面根容器建在其下。
    // 保持可见：容器本身不渲染像素，可见性由页面 OnEnter/OnLeave 控制。
    g_ui_root = lv_obj_create(lv_screen_active());
    lv_obj_set_size(g_ui_root, 400, 300);
    lv_obj_set_pos(g_ui_root, 0, 0);
    lv_obj_set_style_bg_opa(g_ui_root, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_ui_root, 0, 0);
    lv_obj_set_style_pad_all(g_ui_root, 0, 0);
    lv_obj_remove_flag(g_ui_root, LV_OBJ_FLAG_SCROLLABLE);

    // 路由 + 服务注入（Page↔Services 唯一新接缝的真机侧绑定）
    static UiRouter router(g_registry, DeviceExecutor, DeviceLog());
    g_router = &router;
    router.SetParent(g_ui_root);
    UiRouter* router_ptr = &router;  // lambda 按指针捕获（static 对象取引用会告警）
    router.SetOnCurrentPageChanged([router_ptr](Page* current) {
        // 工单 14 contract + 工单 43：主页是根页面——返回栈空时退出框架
        //（顶层 back / BOOT 长按兜底）统一回主页，与模拟器 sim_app 同款门面
        // 策略；设备不再有 legacy 默认 UI。回调在 UI 线程执行侧触发，NavigateTo
        // 为投递语义（稍后回主循环执行），不会重入本次 Activate。
        if (current == nullptr) {
            router_ptr->NavigateTo(HomePage::kPageId);
        }
    });
    // 全局兜底（工单 04）：未消费 BOOT 双击 = 开始/停止 AI 对话
    router.SetFallbackAudio(DeviceAudio());
    // 对话流自动导航（工单 06 + 工单 43 主页即对话页）：对话激活（双击/唤醒词）
    // 且不在主页 → 自动进主页（压返回栈）；对话结束**不跳页**（粘性根页模式，
    // sticky=true）——主页自身做两态过渡（清文字/头像缩小/时钟带展开，Q6-A）。
    // 开机期文案（激活/配网/升级）仍经 ChatFeedBridge 映射为对话活跃呈现。
    router.SetChatFlow(DeviceChatFeed(), HomePage::kPageId, /*sticky_chat_page=*/true);

    // SystemControl 绑定（工单 07）：ApplySetting 的 UI 线程动作（对比度 VCOM/
    // 菜单排布重载）经 router PostTask 投递；须在任何页面激活前完成。
    DeviceSystemBind(display, &router, &g_registry);

    AppContext ctx;
    ctx.nav = &router;
    ctx.settings = DeviceSettings();
    ctx.weather = DeviceWeather();
    ctx.calendar = DeviceCalendar();
    ctx.audio = DeviceAudio();
    ctx.chat = DeviceChatFeed();
    ctx.clock = DeviceClock();
    ctx.battery = DeviceBattery();
    ctx.env = DeviceEnv();           // 工单 35：环境温湿度（主菜单状态栏）
    ctx.system = DeviceSystem();
    ctx.webcfg = DeviceWebConfig();  // 工单 08：Web 配置服务（HTTP 按需开启）
    ctx.pics = DevicePics();         // 工单 17：图片浏览（SD JPEG 列表 + esp_new_jpeg 解码）
    ctx.memo = DeviceMemo();         // 工单 43：备忘（NVS JSON 轻量待办）
    ctx.english = DeviceEnglish();   // 英语打卡（NVS english/state）
    ctx.log = DeviceLog();

    // 按键视觉反馈覆盖层（工单 54）：框架级组件（PageChrome 同层），挂 screen
    // 于 ui_root **之后**——页面树全部是 ui_root 子级，覆盖层恒渲染在最上层
    //（页面切换/重建/长按导航瞬间文字牌浮在新页面之上）。事件注入 =
    // UiRouter::ExecuteKey 单点（iot_button → PostRawKey → 状态机 → PostKey 同源）。
    static KeyFeedbackOverlay key_feedback(ctx);
    key_feedback.Build(lv_screen_active());
    router.SetKeyObserver(&key_feedback);

    // 注册内置 App（注册顺序 = 菜单追加段顺序；主菜单最先注册，
    // 槽位排序由 MenuModel 负责，见 ui/apps/menu_model.h）。
    // 菜单页需要注册表指针生成条目（注册表驱动，工单 05）。
    static MenuPage menu_page(ctx, &g_registry);
    if (!g_registry.Register(&menu_page)) {
        ESP_LOGE(TAG, "menu 页注册失败");
    }
    // 主页仪表盘（工单 43）：启动默认页 / 常驻根页 / 对话页三位一体；
    // 菜单首槽位 "home 主页"（工单 05 槽位契约更名）。b2 状态行条件图标
    // 数据源 = DevicePomodoro/DeviceRecorder 只读快照（构造注入）。
    static HomePage home_page(ctx, DevicePomodoro(), DeviceRecorder());
    if (!g_registry.Register(&home_page)) {
        ESP_LOGE(TAG, "home 页注册失败");
    }
    // AI 对话页（工单 06）：工单 47 R3 拆除——工单 43 起主页三位一体承载对话呈现，
    // 本页零运行时消费（串口 screen chat 亦退役；对话演示走 home 对话态）。
    // 设置页（工单 07）：注册即点亮主菜单 "settings" 槽位（README §2.7 契约）
    static SettingsPage settings_page(ctx);
    if (!g_registry.Register(&settings_page)) {
        ESP_LOGE(TAG, "settings 页注册失败");
    }
    // 月历页（工单 10）：注册即点亮主菜单 "calendar" 槽位（README §2.7 契约）。
    // 工单 41：注入注册表指针（KEY 长按查 dayview 页跳转，MenuPage 同款模式）。
    static CalendarPage calendar_page(ctx, &g_registry);
    if (!g_registry.Register(&calendar_page)) {
        ESP_LOGE(TAG, "calendar 页注册失败");
    }
    // 日视图页（工单 41）：Outlook 风格单日时间线，月历的子视图——注册表可达
    // （MCP navigate / 串口 screen dayview），但不进主菜单（MenuModel 隐藏名单）。
    static DayViewPage dayview_page(ctx);
    if (!g_registry.Register(&dayview_page)) {
        ESP_LOGE(TAG, "dayview 页注册失败");
    }
    // 世界时钟页（工单 11）：注册即点亮主菜单 "worldclock" 槽位
    static WorldClockPage worldclock_page(ctx);
    if (!g_registry.Register(&worldclock_page)) {
        ESP_LOGE(TAG, "worldclock 页注册失败");
    }
    // 天气页（工单 12）：注册即点亮主菜单 "weather" 槽位；数据源 DeviceWeather()
    //（QWeatherClient 直连 + AI 覆盖同一缓存）
    static WeatherPage weather_page(ctx);
    if (!g_registry.Register(&weather_page)) {
        ESP_LOGE(TAG, "weather 页注册失败");
    }
    static HelloPage hello_page(ctx);
    if (!g_registry.Register(&hello_page)) {
        ESP_LOGE(TAG, "hello 页注册失败");
    }
    static ListDemoPage list_demo_page(ctx);
    if (!g_registry.Register(&list_demo_page)) {
        ESP_LOGE(TAG, "listdemo 页注册失败");
    }
    // 备忘 App（工单 43）：顶替 listdemo 的菜单位置（listdemo 保留注册进隐藏
    // 名单，框架测试仍用）；注册序 = 菜单追加段序（hello → memo → webcfg）。
    static MemoPage memo_page(ctx);
    if (!g_registry.Register(&memo_page)) {
        ESP_LOGE(TAG, "memo 页注册失败");
    }
    // 番茄钟（工单 13）：槽位 id "pomodoro"（工单 05 契约），注册后主菜单自动点亮。
    // 数据源 = DevicePomodoro()（桥接 PomodoroManager：倒计时/白噪音业务内核复用）。
    static PomodoroPage pomodoro_page(ctx, DevicePomodoro());
    if (!g_registry.Register(&pomodoro_page)) {
        ESP_LOGE(TAG, "pomodoro 页注册失败");
    }
    // 录音机（工单 16）：槽位 id "recorder"（工单 05 契约），注册后主菜单自动点亮。
    // 数据源 = DeviceRecorder()（桥接 RecorderManager：AudioService 旁路采集 /
    // WAV 落盘 /sdcard/record / codec 回放；与唤醒词共存，录音全程可唤醒）。
    static RecorderPage recorder_page(ctx, DeviceRecorder());
    if (!g_registry.Register(&recorder_page)) {
        ESP_LOGE(TAG, "recorder 页注册失败");
    }
    // Web 配置页（工单 08）：非槽位页面，主菜单末尾追加段展示；
    // 三入口（MCP self.webconfig.open / 串口 webcfg on / 设置页 textcfg）开启后跳入
    static WebConfigPage webcfg_page(ctx);
    if (!g_registry.Register(&webcfg_page)) {
        ESP_LOGE(TAG, "webcfg 页注册失败");
    }
    // 音乐 App（工单 15）：槽位 id "music" 点亮主菜单，双源共存——
    // 本地 SD 播放（DeviceMusic → MusicPlayer 解码任务）+ AI 推流歌词
    //（DeviceMusicFeed ← application.cc SetMusic* 桥接）。原位替换工单 14 的
    // legacy 过渡包装页（槽位 id 不变，SwitchToMusicPage 路由到本页）。
    static MusicPage music_page(ctx, DeviceMusic(), DeviceMusicFeed());
    if (!g_registry.Register(&music_page)) {
        ESP_LOGE(TAG, "music 页注册失败");
    }
    // 图片浏览（工单 17）：槽位 id "pics"（§2.7 契约），注册后主菜单自动点亮。
    // 单页面双视图（列表/查看），数据源 DevicePics()（FATFS + esp_new_jpeg）
    static PicsPage pics_page(ctx);
    if (!g_registry.Register(&pics_page)) {
        ESP_LOGE(TAG, "pics 页注册失败");
    }
    // 英语打卡（M1）：独立 App，注册序在末尾（主菜单追加第 13 项）。
    static EnglishPage english_page(ctx);
    if (!g_registry.Register(&english_page)) {
        ESP_LOGE(TAG, "english 页注册失败");
    }

    // Web 配置服务绑定（工单 08）：空闲超时自动关闭时退页/屏上提示需要
    // router/display。须在控制面初始化前完成（串口 webcfg 命令即刻可用）。
    WebConfigServer::Instance().Bind(&router, display);
    LogHeapProbe("ui_pages_registered");  // 工单 25：10 页注册 + 页面对象/模型构造增量

    // 开机恢复屏幕对比度（工单 07：NVS ui/contrast，范围 0x0D-0x15）。
    // 缺省 17=0x11 与 RLCD_Init 初始化序列写入值一致 → 未设置时视觉零变化。
    // 本函数持 DisplayLockGuard，与 lvgl_port flush 任务互斥，SPI 面板写入安全。
    if (display->rlcd() != nullptr) {
        int contrast = DeviceSettings()->GetInt(SettingsModel::kSettingsNs,
                                                SettingsModel::kContrastKey,
                                                SettingsModel::kContrastDefault);
        if (contrast < SettingsModel::kContrastMin) contrast = SettingsModel::kContrastMin;
        if (contrast > SettingsModel::kContrastMax) contrast = SettingsModel::kContrastMax;
        display->rlcd()->SetContrast(static_cast<uint8_t>(contrast));
    }

    // 控制面（工单 04）：MCP self.ui.* 工具 + 串口 screen/back/status/help。
    // 注册须在页面就位之后：MCP 工具描述里带页面 id 枚举。
    InitializeControlPlane(display, &router, &g_registry);

    // 开机默认 = 主页仪表盘（工单 43：启动页/常驻根页/对话页三位一体；
    // 工单 14 contract 的"框架常驻 + 根页面门面"策略不变，根页面由主菜单
    // 换为主页——BOOT 长按回主菜单语义不变）。同步直达：本函数持
    // DisplayLockGuard，满足 Execute* 的"UI 线程 + 调用方持锁"契约。
    router.ExecuteNavigate(HomePage::kPageId);

    ESP_LOGI(TAG, "UI 框架初始化完成：已注册 %u 个页面，开机默认主页",
             static_cast<unsigned>(g_registry.Count()));
    LogHeapProbe("ui_host_init_done");  // 工单 25：控制面 MCP 工具 + 串口任务增量（含开机菜单构建）
}

UiRouter* Router() {
    return g_router;
}

void PostRawKey(Key key, bool pressed) {
    std::lock_guard<std::mutex> lock(g_key_mutex);
    const uint32_t now = NowMillis();
    KeyStateMachine& sm = (key == Key::kBoot) ? g_key_boot : g_key_user;
    if (pressed) {
        sm.OnRawPressDown(now);
    } else {
        sm.OnRawRelease(now);
    }
    // 有进行中的序列（按住/待判定短按）才启动 Tick 定时器；空闲时回调里自停
    EnsureTickTimerRunning();
}

void RequestRedraw() {
    if (g_router == nullptr) {
        return;
    }
    g_router->PostRedraw();  // 无活动页面时内部短路
}

}  // namespace host
}  // namespace rlcd_ui
