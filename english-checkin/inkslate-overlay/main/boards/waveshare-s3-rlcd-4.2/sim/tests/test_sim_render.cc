// 模拟器渲染快照断言测试（MinGW g++ + LVGL，经 sim/CMakeLists.txt 构建）。
//
// 测试接缝（工单 03/04 验收对应）：
// 1. 1-bit 阈值管线：hello 页渲染 N 帧后帧缓冲只含 0/255 两值、黑白像素统计非空
//    ——抓 lv_conf.h 与设备配置漂移导致的渲染缺失/花屏；
// 2. 关键区域像素断言：卡片白底 / 背景黑底 / 标题白字区域——抓布局崩坏；
// 3. 按键→页面联动：BOOT 短按后计数区域像素发生变化（同一份状态机+路由+页面）；
// 4. executor 队列投递语义：PostKey 后 drain 前页面不消费（复用真机契约）；
// 5. listdemo 页（工单 04）：导航分发 / 松手短按 / KEY 长按进待删（行闪烁像素翻转）/
//    再长按真删 / BOOT 短按取消 / 4s 超时自动取消 / BOOT 双击全局兜底 ToggleChat /
//    BOOT 长按全局兜底回主菜单并清栈（工单 30）—— 与真机同一份状态机+路由+页面源码。
// 6. 番茄钟页（工单 13）：菜单槽位自动点亮 / 空闲预览渲染 / 键位（档位循环/白噪音开关/
//    KEY 长按启动 / BOOT 短按暂停恢复 / KEY 长按停止）/ Mock 时钟拨进走秒 /
//    自然结束横幅 + 进度满格 + 8s 自动消除 / SD 降级信息行变化。
//
// 运行：sim/tests/run_sim_tests.ps1（第二阶段，CMake 原生构建）。
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "sim/core/png_writer.h"
#include "sim/core/sim_app.h"
// 工单 60：扫码 URL 生产公式（BuildScanUrl）+ QR 几何（QrGeometryFor）同源断言
#include "ui/apps/webcfg_model.h"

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

using rlcd_sim::SimApp;

struct PixelStats {
    size_t black = 0;
    size_t white = 0;
    size_t other = 0;
};

PixelStats Count(const uint8_t* fb, size_t n) {
    PixelStats s;
    for (size_t i = 0; i < n; ++i) {
        if (fb[i] == 0) ++s.black;
        else if (fb[i] == 255) ++s.white;
        else ++s.other;
    }
    return s;
}

PixelStats CountRegion(const uint8_t* fb, int x1, int y1, int x2, int y2) {
    PixelStats s;
    for (int y = y1; y <= y2; ++y) {
        for (int x = x1; x <= x2; ++x) {
            uint8_t v = fb[static_cast<size_t>(y) * SimApp::kWidth + x];
            if (v == 0) ++s.black;
            else if (v == 255) ++s.white;
            else ++s.other;
        }
    }
    return s;
}

uint8_t Px(const uint8_t* fb, int x, int y) {
    return fb[static_cast<size_t>(y) * SimApp::kWidth + x];
}

// 推进 frames 帧，每帧 33ms（LV_DEF_REFR_PERIOD）
void PumpFrames(SimApp& app, uint32_t& t, int frames) {
    for (int i = 0; i < frames; ++i) {
        t += 33;
        app.Step(t);
    }
}

// 语义按键宏动作（工单 07 设置页走查用；时序与既有断言段一致）
void ShortPress(SimApp& app, uint32_t& t, rlcd_ui::Key key) {
    t += 10; app.PressDown(key, t);
    t += 60; app.PressUp(key, t);
    PumpFrames(app, t, 15);  // 双击窗口(400ms)期满，松手短按生效
}

void LongPress(SimApp& app, uint32_t& t, rlcd_ui::Key key) {
    app.PressDown(key, t);
    PumpFrames(app, t, 25);  // ~825ms：超过双键统一 550ms 长按阈值（2026-12-19 用户调优两轮终值）
    app.PressUp(key, t);
    PumpFrames(app, t, 3);
}

// 双击语义动作（工单 41：月历"回今天"移位 / 日视图滚动走查用）：
// 窗口(400ms)内第二击按下即发 DoubleClick，双击序列不补短按（状态机语义）
void DoublePress(SimApp& app, uint32_t& t, rlcd_ui::Key key) {
    t += 10; app.PressDown(key, t);
    t += 60; app.PressUp(key, t);    // → PendingShort
    t += 50; app.PressDown(key, t);  // 窗口内第二击 → DoubleClick 立即成立
    t += 60; app.PressUp(key, t);    // → Idle
    PumpFrames(app, t, 15);          // 窗口期满，无附加语义事件
}

// 英语打卡验收截图（M1）：写到 RLCD_ENGLISH_SHOT_DIR（缺省当前目录），供交付证据留存。
void SaveEnglishShot(const char* name, const uint8_t* fb) {
    const char* dir = std::getenv("RLCD_ENGLISH_SHOT_DIR");
    char path[640];
    std::snprintf(path, sizeof(path), "%s/%s", (dir != nullptr && dir[0] != '\0') ? dir : ".",
                  name);
    if (rlcd_sim::WritePngFile(path, fb, SimApp::kWidth, SimApp::kHeight)) {
        std::printf("english snapshot: %s\n", path);
    }
}

// 进程时区固定（工单 12 天气页"今天偏移"依赖本地日期；跨机器可复现）
void SetProcessTz(const char* tz) {
#ifdef _WIN32
    _putenv_s("TZ", tz);
    _tzset();
#else
    setenv("TZ", tz, 1);
    tzset();
#endif
}

}  // namespace

int main() {
    // 时区固定 CST-8（与设备默认一致）：MockClock::GetLocalTime 走 localtime，
    // 月历断言（今天标记/分钟窗）需要确定性时区，不随宿主机设置漂移。
#if defined(_WIN32)
    _putenv_s("TZ", "CST-8");
    _tzset();
#else
    setenv("TZ", "CST-8", 1);
    tzset();
#endif

    SimApp app;
    uint32_t t = 0;
    app.Init(t);
    PumpFrames(app, t, 6);  // ~200ms，足够首次全量渲染
    // 工单 54：既有逐字节渲染基线在按键反馈覆盖层**静息态**下跑——覆盖层的
    // 凸起/文字牌像素会改变按键后的帧内容（其存在性/时序/局部刷新由 §22
    // 专段开启验证），静息态与工单 54 前基线逐帧一致（相位零漂移）。
    app.keyfb().SetEnabled(false);

    // 工单 43 起模拟器开机直达主页仪表盘（根页面门面；工单 05-14 为主菜单）；
    // hello 断言段先显式导航（home 压入返回栈）
    CHECK(app.router().current_page() == &app.home());
    app.router().NavigateTo("hello");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.hello());

    const size_t kPixels = static_cast<size_t>(SimApp::kWidth) * SimApp::kHeight;
    const uint8_t* fb = app.framebuffer();

    // ---------- 1. 1-bit 管线：只有 0/255，黑白都非空 ----------
    PixelStats all = Count(fb, kPixels);
    CHECK_EQ_int(all.other, 0);           // 阈值化后无中间灰度
    CHECK(all.white > 20000);             // 白卡片 340×108≈36.7k px + 白字
    CHECK(all.black > 20000);             // 黑底占大头
    CHECK_EQ_int(all.black + all.white, kPixels);

    // ---------- 2. 关键区域像素（hello_page.cc 布局坐标） ----------
    // 背景黑：左上角 (5,5)
    CHECK_EQ_int(Px(fb, 5, 5), 0);
    // 卡片白底：card(30,104,340×108) 内侧、文本上方 (36,108)
    CHECK_EQ_int(Px(fb, 36, 108), 255);
    // 卡片内部大面积白（文字只占小部分）
    PixelStats card = CountRegion(fb, 34, 108, 366, 208);
    CHECK(card.white > card.black * 4);
    // 标题区（HELLO 48px，y≈14..62，居中）：有白字像素也有黑底
    PixelStats title = CountRegion(fb, 100, 16, 300, 60);
    CHECK(title.white > 100);
    CHECK(title.black > 100);
    // 底部提示行（y≈228..270）有白字
    PixelStats hint = CountRegion(fb, 20, 228, 380, 270);
    CHECK(hint.white > 100);

    // ---------- 3. 按键语义时序：短按松手判定 + 双击窗口期满才生效 ----------
    // BOOT 短按：down + up；双击窗口(400ms)期满前计数行不变（松手判定语义），
    // 但原始事件已透传（"按键:"行刷新为 BOOT 松开）
    std::vector<uint8_t> before(fb, fb + kPixels);
    PixelStats counter_before = CountRegion(before.data(), 34, 112, 200, 132);
    PixelStats lastkey_before = CountRegion(before.data(), 34, 142, 250, 162);
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 3);  // 仅 ~100ms：窗口未满
    PixelStats counter_mid = CountRegion(fb, 34, 112, 200, 132);
    CHECK_EQ_int(counter_mid.white, counter_before.white);   // 计数行未变（短按未生效）
    CHECK_EQ_int(counter_mid.black, counter_before.black);
    PixelStats lastkey_mid = CountRegion(fb, 34, 142, 250, 162);
    CHECK(lastkey_mid.white != lastkey_before.white ||
          lastkey_mid.black != lastkey_before.black);        // "按键:"行已刷新（原始事件透传）
    PumpFrames(app, t, 15);  // 再 ~500ms：窗口期满，ShortPress 已执行
    PixelStats counter_after = CountRegion(fb, 34, 112, 200, 132);
    CHECK(counter_before.white != counter_after.white ||
          counter_before.black != counter_after.black);      // "计数: 0"→"计数: 1" 像素变化

    // ---------- 4. 1Hz 周期重绘：开机秒数变化 ----------
    std::vector<uint8_t> before_uptime(fb, fb + kPixels);
    PumpFrames(app, t, 35);  // ~1.15s，跨过 1Hz 重绘
    PixelStats uptime_before = CountRegion(before_uptime.data(), 34, 172, 250, 192);
    PixelStats uptime_after = CountRegion(fb, 34, 172, 250, 192);
    CHECK(uptime_before.white != uptime_after.white ||
          uptime_before.black != uptime_after.black);  // "开机: N 秒" 数字变了

    // ---------- 5. Mock 注入经 AppContext 可达（页面同一份代码在消费） ----------
    app.mocks().battery.Set(7, true);
    CHECK_EQ_int(app.mocks().battery.GetLevelPercent(), 7);
    CHECK(app.mocks().battery.IsCharging());
    CHECK(app.mocks().weather.GetNow().valid);
    CHECK(app.mocks().calendar.List().size() > 0);

    // ---------- 6. listdemo：导航 + 删除节奏全流程 + 全局兜底（工单 04） ----------
    // 导航走 UiRouter::NavigateTo —— MCP 工具 / 串口命令 / WASM 面板的同一投递入口
    app.router().NavigateTo("listdemo");
    PumpFrames(app, t, 3);
    CHECK(app.router().current_page() == &app.listdemo());
    auto& list = app.listdemo();
    CHECK_EQ_int(list.item_count(), 5);
    CHECK_EQ_int(list.selected(), 0);

    // BOOT 短按=下一项：松手判定，双击窗口(400ms)期满才生效
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 3);   // ~100ms：窗口未满
    CHECK_EQ_int(list.selected(), 0);
    PumpFrames(app, t, 15);  // ~500ms：短按生效
    CHECK_EQ_int(list.selected(), 1);

    // KEY 长按（550ms 阈值）→ 进待删，尚未删除
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 25);  // ~825ms > 550ms（统一阈值）
    CHECK(list.delete_pending());
    CHECK_EQ_int(list.item_count(), 5);

    // 行闪烁（渲染级证据）：待删期间选中行区域在"反白/正常"两态间都被观测到
    bool seen_invert = false, seen_normal = false;
    for (int i = 0; i < 20; ++i) {
        PumpFrames(app, t, 2);  // ~66ms 采样步长（闪烁半周期 250ms）
        PixelStats row = CountRegion(fb, 36, 71, 300, 91);  // row1（selected=1）
        if (row.white > row.black) seen_invert = true;
        else seen_normal = true;
        if (seen_invert && seen_normal) break;
    }
    CHECK(seen_invert);
    CHECK(seen_normal);
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 3);

    // 再长按 KEY → 确认真删（5 → 4 项），退待删、选中位保持
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 25);
    CHECK_EQ_int(list.item_count(), 4);
    CHECK(!list.delete_pending());
    CHECK_EQ_int(list.selected(), 1);
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 3);

    // 待删 + BOOT 短按 → 取消（消费该键：选中位不移动、条目不减）
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 25);
    CHECK(list.delete_pending());
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 3);
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 15);  // 窗口期满，BOOT 短按被删除节奏消费
    CHECK(!list.delete_pending());
    CHECK_EQ_int(list.selected(), 1);
    CHECK_EQ_int(list.item_count(), 4);

    // 待删 + 4 秒无操作 → 自动取消（闪烁定时器/1Hz 重绘驱动 Tick）
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 25);
    CHECK(list.delete_pending());
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 160);  // ~5.3s > 4s
    CHECK(!list.delete_pending());
    CHECK_EQ_int(list.item_count(), 4);

    // BOOT 双击 → 全局兜底 ToggleChat（页面不消费；MockAudio 计数可观测）。
    // 工单 06：MockAudio 联动 MockChatFeed → 双击启动脚本化演示对话，
    // ChatFlowPolicy 在下个 1Hz redraw tick 自动进对话页（listdemo 压入返回栈）。
    int toggles = app.mocks().audio.toggle_count();
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 4);   // ~130ms：仍在双击窗口
    t += 100;
    app.PressDown(rlcd_ui::Key::kBoot, t);  // 第二击按下：双击立即成立
    PumpFrames(app, t, 2);
    CHECK_EQ_int(app.mocks().audio.toggle_count(), toggles + 1);
    app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 20);  // 双击序列终结：不再多发 ToggleChat
    CHECK_EQ_int(app.mocks().audio.toggle_count(), toggles + 1);
    CHECK(app.mocks().chat.demo_running());  // 演示对话已启动
    PumpFrames(app, t, 40);  // ~1.3s：跨过 1Hz redraw tick → 自动进对话页
    // 工单 43：对话页 = 主页（chat flow 接 HomePage::kPageId）
    CHECK(app.router().current_page() == &app.home());

    // 播报/聆听中再双击 = 打断（同一 ToggleChat 链路）→ 宽限 3 tick 后**不跳页**
    //（工单 43 粘性根页：主页自身回空闲态，不再 GoBack 回拉起前页面）
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 4);
    t += 100;
    app.PressDown(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 2);
    CHECK_EQ_int(app.mocks().audio.toggle_count(), toggles + 2);
    app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 5);
    CHECK(!app.mocks().chat.demo_running());  // 打断立即生效
    PumpFrames(app, t, 140);  // ~4.6s：3 个不活跃 redraw tick → 粘性留守主页
    CHECK(app.router().current_page() == &app.home());

    // BOOT 长按（550ms，2026-12-19 用户调优两轮终值）→ 全局兜底 = 回主菜单（工单 30 终稿：直达 menu 并清栈，
    // 不再返回上一页 hello）
    app.PressDown(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 30);  // ~1s > 550ms（统一阈值）
    CHECK(app.router().current_page() == &app.menu());
    CHECK_EQ_int(app.router().back_depth(), 0);  // home 清空返回栈
    app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 20);  // 长按松手不补短按（菜单选中位不受扰动）
    CHECK_EQ_int(app.menu().model().selected(), 0);

    // listdemo 可视化产物（人工走查用，非断言）
    app.router().NavigateTo("listdemo");
    PumpFrames(app, t, 3);
    {
        char list_png[512];
        const char* tmp2 = std::getenv("TEMP");
        std::snprintf(list_png, sizeof(list_png), "%s\\rlcd_sim_listdemo_snapshot.png",
                      tmp2 ? tmp2 : ".");
        if (rlcd_sim::WritePngFile(list_png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("listdemo 快照已写出：%s\n", list_png);
        }
    }
    app.router().GoBack();  // 回主菜单（栈 [menu] 弹出）
    PumpFrames(app, t, 3);
    app.router().NavigateTo("hello");  // 供下方 hello PNG 快照
    PumpFrames(app, t, 3);

    // ---------- 7. 可视化产物：当前帧写 PNG 到 TEMP（人工走查用，非断言） ----------
    char png_path[512];
    const char* tmp = std::getenv("TEMP");
    std::snprintf(png_path, sizeof(png_path), "%s\\rlcd_sim_hello_snapshot.png",
                  tmp ? tmp : ".");
    if (rlcd_sim::WritePngFile(png_path, fb, SimApp::kWidth, SimApp::kHeight)) {
        std::printf("快照已写出：%s\n", png_path);
    }

    // ---------- 8. 主菜单（工单 05）：滑动排布 / 弹簧动画 / 置灰拦截 / 网格排布 ----------
    // 返回栈此刻为 [menu]（home 清栈后 menu → hello 压栈）：GoBack 即回主菜单
    app.router().GoBack();
    PumpFrames(app, t, 3);
    CHECK(app.router().current_page() == &app.menu());
    auto& menu = app.menu();

    // 8.1 注册表驱动条目：9 个 spec 槽位 + hello/listdemo/webcfg 追加（menu 自身
    // 排除；chat/pomodoro/calendar/worldclock 槽位经工单 06/13/10/11 注册点亮）。
    CHECK_EQ_int(menu.model().count(), 13);  // 12 + M1 英语打卡追加第 13 项
    CHECK_EQ_int(menu.model().selected(), 0);
    CHECK(menu.model().layout() == rlcd_ui::MenuLayout::kSlide);
    // 工单 43：首槽位更名 home 主页（已注册 → 点亮）；追加段 hello/memo/webcfg
    CHECK_EQ_str(menu.model().At(0).page_id.c_str(), "home");
    CHECK(menu.model().At(0).enabled);
    CHECK_EQ_str(menu.model().At(9).page_id.c_str(), "hello");
    CHECK(menu.model().At(9).enabled);
    CHECK_EQ_str(menu.model().At(11).page_id.c_str(), "webcfg");
    CHECK(menu.model().At(11).enabled);

    // 8.2 滑动排布静止帧：选中卡（card0 居中 x=134..266，y=26..216）反白大面积白
    PixelStats sel0 = CountRegion(fb, 142, 34, 258, 208);
    CHECK(sel0.white > sel0.black * 3);
    // 右邻卡（card1=weather，工单 12 起已注册）：黑底白框白字白图标（白占比低，非置灰抖动）
    PixelStats gray1 = CountRegion(fb, 288, 34, 394, 208);
    CHECK(gray1.white * 4 < gray1.black);

    // 8.3 BOOT 短按 → 弹簧动画：松手判定 + 双击窗口期满后才动
    //（时序：短按在松手后 400ms 窗口期满的首个 Tick 触发 ≈ 第 13 帧@33ms）
    const int strip_start = menu.strip_x();
    CHECK_EQ_int(strip_start, 134);  // sel0 居中位
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 3);  // ~100ms：窗口未满，纹丝不动
    CHECK_EQ_int(menu.model().selected(), 0);
    CHECK_EQ_int(menu.strip_x(), strip_start);
    PumpFrames(app, t, 11);  // ~460ms：短按已生效（第13帧），动画刚起步（滑动中帧）
    CHECK_EQ_int(menu.model().selected(), 1);
    CHECK(menu.slide_anim_running());
    CHECK(menu.strip_x() < strip_start);  // 正在向左滑动
    // 动画中帧 ≠ 静止帧：卡片区域像素持续变化（渲染级证据）
    std::vector<uint8_t> frame_a(fb, fb + kPixels);
    PumpFrames(app, t, 2);
    CHECK(std::memcmp(frame_a.data(), fb, kPixels) != 0);
    // 动画结束（480ms 弹簧 + 帧量化余量）：精确落位 sel1 居中位，反白卡换到 card1
    PumpFrames(app, t, 15);
    CHECK(!menu.slide_anim_running());
    CHECK_EQ_int(menu.strip_x(), 134 - 148);
    PixelStats sel1 = CountRegion(fb, 142, 34, 258, 208);
    CHECK(sel1.white > sel1.black * 3);

    // 8.4 已注册槽位进入（工单 12：weather 点亮）：KEY 长按 → 进天气页；
    //      BOOT 长按 → 全局兜底回菜单（选中位保持）
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 25);  // ~825ms > 550ms（统一阈值）
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 3);
    CHECK(app.router().current_page() == &app.weather());
    app.PressDown(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 30);  // ~990ms > 550ms（统一阈值）
    app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 3);
    CHECK(app.router().current_page() == &app.menu());
    CHECK_EQ_int(menu.model().selected(), 1);

    // 8.4b P2 三件套齐交付（工单 15/16/17 合并态）：主菜单 9/9 槽位全点亮——
    //      模拟器里最后一个置灰槽（music，工单 15 前 legacy 页仅真机注册）已点亮；
    //      置灰拦截机制本身由宿主 TestMenuModelEnterGating 以部分注册表覆盖。
    for (int i = 0; i < 9; ++i) {
        CHECK(menu.model().At(i).enabled);
    }
    CHECK_EQ_int(menu.model().count(), 13);  // 9 槽位 + hello/memo/webcfg/english 追加段

    // 8.5 连按 BOOT 短按 ×8 → 选中追加段 hello（已注册，可进入；selected 1→9）
    for (int i = 0; i < 8; ++i) {
        t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
        t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 15);  // ~500ms：窗口期满 + 动画基本落位
    }
    CHECK_EQ_int(menu.model().selected(), 9);
    CHECK_EQ_str(menu.model().SelectedPageId(), "hello");
    // KEY 长按 → 进入 hello（NavigateTo 同一投递入口）
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 25);
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 3);
    CHECK(app.router().current_page() == &app.hello());
    // BOOT 长按（550ms）→ 全局兜底返回主菜单（App 内返回链路）
    app.PressDown(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 30);  // ~990ms > 550ms（统一阈值）
    app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 3);
    CHECK(app.router().current_page() == &app.menu());
    // 重进菜单：选中位保持，条目带直接落位（不播动画）
    CHECK_EQ_int(menu.model().selected(), 9);
    CHECK_EQ_int(menu.strip_x(), 134 - 9 * 148);
    CHECK(!menu.slide_anim_running());

    // 8.6 网格排布：走控制面同路径（写 SettingsStore + PostTask 重读）
    app.mocks().settings.SetString("ui", "menu_layout", "grid");
    app.router().PostTask([&app] { app.menu().ReloadLayoutFromSettings(); });
    PumpFrames(app, t, 3);
    CHECK(menu.model().layout() == rlcd_ui::MenuLayout::kGrid);
    // 网格静止帧：选中格 cell9（第2行第1列，x=105..195, y=184..254）反白
    PixelStats cell9 = CountRegion(fb, 111, 190, 189, 248);
    CHECK(cell9.white > cell9.black * 3);
    // 已注册格 cell0（chat，x=5..95, y=28..98）：黑底白框白图标（工单 06 起点亮）
    PixelStats cell0 = CountRegion(fb, 11, 34, 89, 92);
    CHECK(cell0.white * 4 < cell0.black);
    // 已注册未选中格 cell10（listdemo，第2行第2列）：黑底白图标白框（白占比低）
    PixelStats cell10 = CountRegion(fb, 211, 190, 289, 248);
    CHECK(cell10.white * 4 < cell10.black);
    // 持久化：NVS 契约 ns="ui" key="menu_layout"（Mock 与真机 Settings 同一路径）
    CHECK_EQ_str(app.mocks().settings.GetString("ui", "menu_layout", "").c_str(), "grid");
    // 网格导航：BOOT 短按 → 选中 cell10 反白、cell9 恢复黑底
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 15);
    CHECK_EQ_int(menu.model().selected(), 10);
    PixelStats cell10sel = CountRegion(fb, 211, 190, 289, 248);
    CHECK(cell10sel.white > cell10sel.black * 3);
    PixelStats cell9now = CountRegion(fb, 111, 190, 189, 248);
    CHECK(cell9now.white * 4 < cell9now.black);

    // 工单 35：网格仅小图标无文字——单元格两侧带（图标 bbox 之外、旧标题文字
    // 宽度范围之内）必须零白像素（CJK 文字若渲染必落带内）；小图标墨迹在位
    PixelStats t0a = CountRegion(fb, 26, 55, 33, 71);    // cell0 "AI对话" 文字带左段
    PixelStats t0b = CountRegion(fb, 67, 55, 74, 71);    // 右段
    CHECK_EQ_int(t0a.white + t0b.white, 0);
    PixelStats t7a = CountRegion(fb, 318, 133, 333, 149);  // cell7 "图片浏览" 文字带左段
    PixelStats t7b = CountRegion(fb, 367, 133, 382, 149);  // 右段
    CHECK_EQ_int(t7a.white + t7b.white, 0);
    PixelStats ic0 = CountRegion(fb, 34, 47, 66, 79);    // cell0 小图标 bbox
    CHECK(ic0.white > 100);
    // 网格排布隐藏进度点（工单 35 决策：位置由反白格表达；点行带与网格第三行
    // 重叠，像素断言无干净区域，走可见性观测面）
    CHECK(!menu.dots_visible());

    // 网格可视化产物（人工走查用，非断言）
    {
        char grid_png[512];
        std::snprintf(grid_png, sizeof(grid_png), "%s\\rlcd_sim_menu_grid_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(grid_png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("menu 网格快照已写出：%s\n", grid_png);
        }
    }

    // 8.7 切回滑动排布：条目带直接落位 sel10 居中位，选中卡反白
    app.mocks().settings.SetString("ui", "menu_layout", "slide");
    app.router().PostTask([&app] { app.menu().ReloadLayoutFromSettings(); });
    PumpFrames(app, t, 3);
    CHECK(menu.model().layout() == rlcd_ui::MenuLayout::kSlide);
    CHECK_EQ_int(menu.strip_x(), 134 - 10 * 148);
    PixelStats sel10 = CountRegion(fb, 142, 34, 258, 208);
    CHECK(sel10.white > sel10.black * 3);

    // ---------- 8.8 工单 35 视觉重做：状态栏 / 进度点 / 提示行 / 图标方块 ----------
    // 状态栏三区（Build/OnEnter 即刷；Mock env 默认 24.5C/60%）
    CHECK_EQ_str(menu.status_mid().c_str(), "24.5C 60%");
    CHECK(menu.dots_visible());
    // 电量：前段测试可能改过 Mock；显式定标 + 等页面侧 10s 缓存过期重采
    app.mocks().battery.Set(88, 0);
    PumpFrames(app, t, 320);  // ~10.6s
    CHECK_EQ_str(menu.status_right().c_str(), "88%");
    {
        const std::string left = menu.status_left();
        CHECK_EQ_int(static_cast<int>(left.size()), 12);  // "14:30 Mon 08" 定长
        CHECK(left[2] == ':' && left[5] == ' ' && left[9] == ' ');
    }
    PixelStats bar = CountRegion(fb, 0, 0, 399, 21);
    CHECK(bar.white > 150);                    // 三区文字 + WiFi 图标墨迹
    const PixelStats wifi_on = CountRegion(fb, 306, 1, 326, 20);
    CHECK(wifi_on.white > 40);
    // env 注入在下个 1Hz OnRedraw 生效（页面"文本变化才写"）
    app.mocks().env.Set(31.0f, 42.0f);
    PumpFrames(app, t, 40);
    CHECK_EQ_str(menu.status_mid().c_str(), "31.0C 42%");
    app.mocks().env.Set(24.5f, 60.0f);
    PumpFrames(app, t, 40);
    CHECK_EQ_str(menu.status_mid().c_str(), "24.5C 60%");
    // WiFi 断开 → 图标换态（off 带斜杠，墨迹量不同）
    app.mocks().system.SetWifiConnected(false);
    PumpFrames(app, t, 40);
    const PixelStats wifi_off = CountRegion(fb, 306, 1, 326, 20);
    CHECK(wifi_off.white != wifi_on.white);
    app.mocks().system.SetWifiConnected(true);
    PumpFrames(app, t, 40);

    // 进度点：点行 + 胶囊落在选中点（sel10 → 左缘 145+100-6=239）
    CHECK_EQ_int(menu.dot_capsule_x(), 239);
    PixelStats dots = CountRegion(fb, 143, 232, 256, 235);
    CHECK(dots.white > 120);                   // 11 点 + 胶囊墨迹
    // BOOT 短按 → 胶囊跟随弹簧动画实时移动（动画中已动、落位精确）
    const int cap0 = menu.dot_capsule_x();
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 14);                    // 短按生效 + 动画进行中
    CHECK(menu.slide_anim_running());
    CHECK(menu.dot_capsule_x() != cap0);
    PumpFrames(app, t, 15);
    CHECK(!menu.slide_anim_running());
    CHECK_EQ_int(menu.model().selected(), 11);
    CHECK_EQ_int(menu.dot_capsule_x(), 249);   // sel11 → 145+110-6

    // 提示行：5×7 单像素笔画（Round 2 用户批注上移 2px：y289，字形 7 行 290..296）
    PixelStats hint_row = CountRegion(fb, 0, 290, 399, 296);
    CHECK(hint_row.white > 100);
    // 字形完整：顶行/底行都有墨（底笔画不被 300px 边界或标签盒裁切）
    CHECK(CountRegion(fb, 0, 290, 399, 290).white > 0);
    CHECK(CountRegion(fb, 0, 296, 399, 296).white > 0);
    // Round 5 逐字符列剖面探针：字形位流尾 3 位（row6 col2..4 = 每字符右下角）
    // 曾因尾字节右对齐打包全丢（用户目视系统性右下缺笔画）；逐像素探针防回归。
    // 文本居中实测左缘 x0=95（LVGL 文本宽度量）；cell i 列 c → x = 95 + 6i + c
    CHECK_EQ_int(Px(fb, 98, 296), 255);   // 'B'(i0) row6 col3
    CHECK_EQ_int(Px(fb, 111, 296), 255);  // 'K'(i2) row6 col4
    CHECK_EQ_int(Px(fb, 121, 296), 255);  // 'm'(i4) row6 col2
    CHECK_EQ_int(Px(fb, 133, 296), 255);  // 'v'(i6) row6 col2
    CHECK_EQ_int(Px(fb, 176, 296), 255);  // 'd'(i13) row6 col3
    PixelStats hint_above = CountRegion(fb, 0, 280, 399, 289);
    CHECK_EQ_int(hint_above.white, 0);
    PixelStats hint_below = CountRegion(fb, 0, 297, 399, 299);
    CHECK_EQ_int(hint_below.white, 0);

    // 图标方块：选中反白卡 = 白底黑图标墨迹；未选中黑底卡 = 白图标墨迹
    //（sel11 居中 x=134..266 → 图标 bbox 168..232；左邻 card10 x=-14..118 → 20..84）
    PixelStats icon_sel = CountRegion(fb, 168, 60, 232, 124);
    CHECK(icon_sel.black > 300);
    PixelStats icon_nb = CountRegion(fb, 20, 60, 84, 124);
    CHECK(icon_nb.white > 300);

    // 滑动排布可视化产物（人工走查用，非断言）
    {
        char menu_png[512];
        std::snprintf(menu_png, sizeof(menu_png), "%s\\rlcd_sim_menu_slide_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(menu_png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("menu 滑动快照已写出：%s\n", menu_png);
        }
    }

    // 9. 脚本化演示对话全流程（交付物 8；47 R3 旧 ChatPage 拆除后本段 = 主页
    //    对话态唯一渲染断言段）：menu 双击 → 自动进主页（对话页，工单 43）→
    //    脚本推进（状态迁移+情绪切换+消息序列）→ 播报中 →
    //    结束宽限后**粘性留守主页**（不跳页，Q6-A 两态过渡）
    app.router().SetChatFlow(&app.mocks().chat, rlcd_ui::HomePage::kPageId, true);
    auto& feed = app.mocks().chat;
    feed.Clear();
    const int toggles9 = app.mocks().audio.toggle_count();
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 4);
    t += 100;
    app.PressDown(rlcd_ui::Key::kBoot, t);  // 双击成立 → ToggleChat → 演示对话启动
    PumpFrames(app, t, 2);
    app.PressUp(rlcd_ui::Key::kBoot, t);
    CHECK_EQ_int(app.mocks().audio.toggle_count(), toggles9 + 1);
    CHECK(feed.demo_running());
    PumpFrames(app, t, 40);  // ~1.3s：1Hz tick → 自动进主页（对话态）
    CHECK(app.router().current_page() == &app.home());
    CHECK(app.home().chat_mode());
    PumpFrames(app, t, 150);  // ~5s：脚本进入播报段
    CHECK(feed.GetState() == rlcd_ui::ChatState::kSpeaking);
    PixelStats trans_demo = CountRegion(fb, 6, 132, 190, 262);  // 主页左列对话文字区
    CHECK(trans_demo.white > 100);
    PumpFrames(app, t, 250);  // ~8.3s：脚本自然结束 + 3 个不活跃 tick → 粘性留守
    CHECK(feed.GetState() == rlcd_ui::ChatState::kIdle);
    CHECK(app.router().current_page() == &app.home());
    CHECK(!app.home().chat_mode());  // 回空闲大钟态（清文字/头像缩小/时钟带展开）
    // ---------- 9. 设置页（工单 07）：列表态/编辑态/系统信息页 + Mock 全条目可操作 ----------
    using SettingsState = rlcd_ui::SettingsModel::State;
    app.router().NavigateTo("settings");
    PumpFrames(app, t, 3);
    CHECK(app.router().current_page() == &app.settings());
    auto& settings = app.settings();
    CHECK(settings.model().state() == SettingsState::kList);
    CHECK_EQ_int(settings.model().selected(), 0);
    CHECK(!settings.info_view_visible());

    // 9.1 列表态渲染：选中行 row0（工单 46 让位状态栏后 y=52..78）反白大面积白；
    //     row1 黑底白字
    PixelStats srow0 = CountRegion(fb, 32, 54, 368, 76);
    CHECK(srow0.white > srow0.black * 3);
    PixelStats srow1 = CountRegion(fb, 32, 81, 368, 103);
    CHECK(srow1.black > srow1.white * 3);
    CHECK(srow1.white > 50);  // 行文本可见
    // 9.1b 工单 47 R0：试点字体 Unifont CJK 字形逐像素断言——标题"设置" @ (30,30)，
    //      16×16 全角盒与 subset-cjk.hex 源位图逐位一致（SPARSE_TINY cmap 路径实证）
    {
        auto check_glyph16 = [&](int x0, int y0, const uint8_t* rows) {
            for (int r = 0; r < 16; ++r) {
                for (int b = 0; b < 16; ++b) {
                    const int expect =
                        (rows[r * 2 + b / 8] >> (7 - b % 8)) & 1 ? 255 : 0;
                    CHECK_EQ_int(Px(fb, x0 + b, y0 + r), expect);
                }
            }
        };
        static const uint8_t kUniShe[32] = {  // 设 U+8BBE
            0x00, 0x00, 0x21, 0xF0, 0x11, 0x10, 0x11, 0x10, 0x01, 0x10, 0x02, 0x0E,
            0xF4, 0x00, 0x13, 0xF8, 0x11, 0x08, 0x11, 0x10, 0x10, 0x90, 0x14, 0xA0,
            0x18, 0x40, 0x10, 0xA0, 0x03, 0x18, 0x0C, 0x06};
        static const uint8_t kUniZhi[32] = {  // 置 U+7F6E
            0x7F, 0xFC, 0x44, 0x44, 0x44, 0x44, 0x7F, 0xFC, 0x01, 0x00, 0xFF, 0xFE,
            0x02, 0x00, 0x1F, 0xF0, 0x10, 0x10, 0x1F, 0xF0, 0x10, 0x10, 0x1F, 0xF0,
            0x10, 0x10, 0x1F, 0xF0, 0x10, 0x10, 0xFF, 0xFE};
        check_glyph16(30, 30, kUniShe);
        check_glyph16(46, 30, kUniZhi);
    }
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_settings_list_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("settings 列表快照已写出：%s\n", png);
        }
    }

    // 9.2 BOOT 短按=下一项：反白行下移（窗口滚动前的常规导航）
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    CHECK_EQ_int(settings.model().selected(), 1);
    PixelStats srow1sel = CountRegion(fb, 32, 81, 368, 103);
    CHECK(srow1sel.white > srow1sel.black * 3);
    ShortPress(app, t, rlcd_ui::Key::kUser);  // KEY 短按=上一项
    CHECK_EQ_int(settings.model().selected(), 0);

    // 9.3 编辑态（volume，row0）：KEY 长按进入；BOOT 短按=减；渲染像素变化
    std::vector<uint8_t> before_edit(fb, fb + kPixels);
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(settings.model().state() == SettingsState::kEdit);
    CHECK_EQ_str(settings.model().EditedKey(), "volume");
    // 选中行进入编辑显示（"70"→"<70>"），像素必然变化（编辑态渲染证据）
    CHECK(std::memcmp(before_edit.data(), fb, kPixels) != 0);
    const int vol_before = settings.model().edit_int();
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // BOOT 短按 = 减 step(5)
    CHECK_EQ_int(settings.model().edit_int(), vol_before - 5);
    ShortPress(app, t, rlcd_ui::Key::kUser);  // KEY 短按 = 加
    CHECK_EQ_int(settings.model().edit_int(), vol_before);
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_settings_edit_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("settings 编辑快照已写出：%s\n", png);
        }
    }
    // BOOT 短按减 5 → KEY 长按确认：MockAudio 生效 + ApplySetting 记录 + 回列表
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(settings.model().state() == SettingsState::kList);
    CHECK_EQ_int(app.mocks().audio.GetVolume(), vol_before - 5);
    CHECK_EQ_int(app.mocks().system.apply_count(), 1);
    CHECK_EQ_str(app.mocks().system.last_applied_key().c_str(), "volume");
    // 持久化语义：volume 走 AudioControl（MockAudio 活值），列表行显示新值
    const std::string vol_text = settings.model().ValueText(0);
    CHECK_EQ_str(vol_text.c_str(), std::to_string(vol_before - 5).c_str());

    // 9.4 取消语义：contrast 编辑中 BOOT 长按 → 放弃回列表，NVS 无写入
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // selected=1（contrast）
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(settings.model().state() == SettingsState::kEdit);
    ShortPress(app, t, rlcd_ui::Key::kUser);  // 17 → 18（候选）
    LongPress(app, t, rlcd_ui::Key::kBoot);   // BOOT 长按 = 取消
    CHECK(settings.model().state() == SettingsState::kList);
    const std::string contrast_after_cancel =
        app.mocks().settings.GetString("ui", "contrast", "");
    CHECK_EQ_str(contrast_after_cancel.c_str(), "");

    // 9.5 菜单排布联动（工单 05 契约互通）：menu_layout 改 grid → 菜单页即时重读
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // selected=2（menu_layout）
    LongPress(app, t, rlcd_ui::Key::kUser);
    ShortPress(app, t, rlcd_ui::Key::kUser);  // slide → grid
    LongPress(app, t, rlcd_ui::Key::kUser);   // 确认
    const std::string layout_after = app.mocks().settings.GetString("ui", "menu_layout", "");
    CHECK_EQ_str(layout_after.c_str(), "grid");
    CHECK(app.menu().model().layout() == rlcd_ui::MenuLayout::kGrid);
    CHECK_EQ_str(app.mocks().system.last_applied_key().c_str(), "menu_layout");

    // 9.6 动作条目：WiFi 断开 + SD 重挂载（含失败屏上提示，验收项 5）
    for (int i = 0; i < 3; ++i) ShortPress(app, t, rlcd_ui::Key::kBoot);  // selected=5（wifi）
    LongPress(app, t, rlcd_ui::Key::kUser);
    ShortPress(app, t, rlcd_ui::Key::kUser);  // reconfig → disconnect
    LongPress(app, t, rlcd_ui::Key::kUser);   // 执行
    CHECK_EQ_int(app.mocks().system.wifi_disconnect_count(), 1);
    CHECK(settings.status_text().find("断开") != std::string::npos);
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // selected=6（sdcard）
    app.mocks().system.SetSdRemountFails(true);  // 模拟无卡
    LongPress(app, t, rlcd_ui::Key::kUser);
    LongPress(app, t, rlcd_ui::Key::kUser);   // 进入（单选项）→ 执行
    CHECK_EQ_int(app.mocks().system.sd_remount_count(), 1);
    CHECK(settings.status_text().find("失败") != std::string::npos);
    // 错误提示行渲染证据：状态行区域（47 R0 行高栅格后 y=246..261）出现白字
    PixelStats err_line = CountRegion(fb, 10, 246, 390, 261);
    CHECK(err_line.white > 50);
    app.mocks().system.SetSdRemountFails(false);

    // 9.7 系统信息页：selected=7（sysinfo）→ KEY 长按进信息视图，快照断言
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // selected=7
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(settings.model().state() == SettingsState::kInfo);
    CHECK(settings.info_view_visible());
    PixelStats info_area = CountRegion(fb, 20, 42, 380, 260);
    CHECK(info_area.white > 500);              // 信息文本行（CPU/SRAM/电池/WiFi）
    CHECK(info_area.black > info_area.white);  // 黑底为主
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_settings_sysinfo_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("settings 系统信息快照已写出：%s\n", png);
        }
    }
    // KEY 长按 = 返回列表；BOOT 长按在列表态不消费 → 全局兜底返回主菜单
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(settings.model().state() == SettingsState::kList);
    CHECK(!settings.info_view_visible());
    LongPress(app, t, rlcd_ui::Key::kBoot);
    CHECK(app.router().current_page() == &app.menu());

    // 9.8 重进设置页：残留编辑/信息态被复位（外部可预期）
    app.router().NavigateTo("settings");
    PumpFrames(app, t, 3);
    CHECK(settings.model().state() == SettingsState::kList);
    CHECK_EQ_int(settings.model().selected(), 7);  // 选中位保留（与菜单页语义一致）

    // ---------- 10. 月历页（工单 10）：网格+农历标签+日程高亮+底部条反白+翻月 ----------
    // 时钟注入：2026-12-05 08:30 CST-8（epoch = 1767225600 + 338d + 30min）。
    // MockCalendar 默认假日程：12-05 09:00 晨会（30 分钟后 → 反白）、
    // 12-05 全天样例、12-07 14:30 牙医 → 底部 3 行全满。
    app.mocks().clock.SetUnixSeconds(1796430600);
    app.router().NavigateTo("calendar");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.calendar());
    auto& calendar = app.calendar();
    CHECK_EQ_int(calendar.view_year(), 2026);
    CHECK_EQ_int(calendar.view_month(), 12);
    CHECK_EQ_int(calendar.grid_rows(), 5);  // 2026-12：1 空位 + 31 天 = 5 行

    // 10.1 网格档0（默认收起，格高 41px）：今天（12-05 = 格5，row0 col5）整格反白；
    //      12-04（格4）黑底白字
    PixelStats today_cell = CountRegion(fb, 5 * 57 + 3, 43, 6 * 57 - 4, 77);
    CHECK(today_cell.white > today_cell.black * 2);
    PixelStats plain_cell = CountRegion(fb, 4 * 57 + 3, 43, 5 * 57 - 4, 77);
    CHECK(plain_cell.black > plain_cell.white * 2);
    CHECK(plain_cell.white > 20);  // 日号 + 农历标签文字可见

    // 10.1c 工单 47 R1：月历农历标签 CJK 逐位断言——今天格（反白=黑字）农历
    //      "廿七" @ (297,61)/(313,61)（格5 居中 32px 文本、tier0 行容器 pad2+格 pad3
    //      第二行顶 y61），与 subset-cjk3500.hex 源位图逐位一致（反白区期望取反）。
    {
        auto check_cjk_inv = [&](int x0, int y0, const uint8_t* rows) {
            for (int r = 0; r < 16; ++r) {
                for (int b = 0; b < 16; ++b) {
                    const int bit = (rows[r * 2 + b / 8] >> (7 - b % 8)) & 1;
                    CHECK_EQ_int(Px(fb, x0 + b, y0 + r), bit ? 0 : 255);
                }
            }
        };
        static const uint8_t kUniNian[32] = {  // 廿 U+5EFF
            0x08, 0x10, 0x08, 0x10, 0x08, 0x10, 0x08, 0x10, 0x08, 0x10, 0xFF, 0xFE,
            0x08, 0x10, 0x08, 0x10, 0x08, 0x10, 0x08, 0x10, 0x08, 0x10, 0x08, 0x10,
            0x08, 0x10, 0x08, 0x10, 0x0F, 0xF0, 0x08, 0x10};
        static const uint8_t kUniQi[32] = {  // 七 U+4E03（2026-12-05 农历=廿七）
            0x02, 0x00, 0x02, 0x00, 0x02, 0x00, 0x02, 0x00, 0x02, 0x00, 0x02, 0x3c,
            0x07, 0xc0, 0xfa, 0x00, 0x02, 0x00, 0x02, 0x00, 0x02, 0x00, 0x02, 0x04,
            0x02, 0x04, 0x02, 0x04, 0x01, 0xfc, 0x00, 0x00};
        check_cjk_inv(297, 61, kUniNian);
        check_cjk_inv(313, 61, kUniQi);
    }

    // 10.1b 农历/节气标签完整渲染（工单 41 R2 需求 1）：格高 41px = 16px 字体两行
    //       （line_height 20×2）+ 1px 余量。格7（大雪，row1 col0，y81..121）农历墨迹
    //       下半（y103..118）必须在（旧 32px 格在此裁切）；格8（无描边）格底留白
    //       无墨迹溢出（格7 底缘有描边行，取样避开）。
    PixelStats lunar_low = CountRegion(fb, 3, 103, 53, 118);
    CHECK(lunar_low.white > 20);        // 农历下半墨迹在（修复前该带被裁）
    PixelStats lunar_pad = CountRegion(fb, 60, 120, 110, 121);
    CHECK_EQ_int(lunar_pad.white, 0);   // 格底留白无溢出
    // 提示行（R2 需求 2）：5×7 键位文案贴底（y289..297）
    PixelStats cal_hint = CountRegion(fb, 60, 289, 340, 296);
    CHECK(cal_hint.white > 20);

    // 10.2 日程高亮：12-07（格7 = row1 col0）白描边；12-08（格8 = row1 col1）无描边。
    //      取两格左缘中段（x=1 / x=58，y=101 = row1 垂直中线）：描边列纯白 vs 纯黑
    CHECK_EQ_int(Px(fb, 1, 101), 255);   // 格7 左描边 = 白（有日程）
    CHECK_EQ_int(Px(fb, 58, 101), 0);    // 格8 左缘内侧 = 黑（无描边）

    // 10.3 日程条默认收起（R2 需求 3）：bar_visible()=false（收起态网格档0 占满
    //      y40..285，条区像素断言无意义——隐藏语义由访问器 + 展开态对照覆盖）；
    //      imminent 信息走标题行右反白紧凑行（08:30 → 晨会 +30min）
    CHECK(!calendar.bar_visible());
    PixelStats imm_hdr = CountRegion(fb, 194, 3, 390, 18);
    CHECK(imm_hdr.white > imm_hdr.black * 2); // 反白紧凑行"今09:00晨会"
    // KEY 双击 = 展开日程条（档1）：行0（晨会 imminent）反白、行1（全天样例）普通、
    // 行2 空；网格换档格高 31 仅公历日（格8 单行日号下无农历墨迹）
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK(calendar.bar_visible());
    PixelStats bar0 = CountRegion(fb, 10, 229, 390, 244);
    PixelStats bar1 = CountRegion(fb, 10, 249, 390, 264);
    PixelStats bar2 = CountRegion(fb, 10, 269, 390, 284);
    CHECK(bar0.white > bar0.black * 2);   // imminent → 白底黑字
    CHECK(bar1.black > bar1.white * 2);   // 全天条目永不反白
    CHECK(bar2.black > bar2.white * 2);
    CHECK(bar0.white > bar1.white * 2);
    PixelStats today_t1 = CountRegion(fb, 5 * 57 + 3, 42, 6 * 57 - 4, 68);
    CHECK(today_t1.white > today_t1.black * 2);  // 档1 今天格仍反白
    PixelStats lunar_t1 = CountRegion(fb, 60, 92, 110, 100);
    CHECK(lunar_t1.white < 10);            // 档1 农历 intentional 让位（单行日号）
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_calendar_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("calendar 月历快照已写出：%s\n", png);
        }
    }

    // 10.4 时间推进 2 小时（10:30）：晨会已过 → 行0 变"全天样例"（不再反白），
    //      行2 清空。经 1Hz OnRedraw 分钟 tick 刷新（展开态跨分钟缓存重读）。
    app.mocks().clock.SetUnixSeconds(1796430600 + 7200);
    PumpFrames(app, t, 35);  // >1s 仿真时间，触发一次周期重绘
    PixelStats bar0b = CountRegion(fb, 10, 229, 390, 244);
    PixelStats bar2b = CountRegion(fb, 10, 269, 390, 284);
    CHECK(bar0b.black > bar0b.white * 2);  // 反白消失
    CHECK(bar2b.white < 10);               // 只剩 2 条 → 行2 空
    // 收起：条隐藏（访问器）。工单 46：月标题迁入反色状态栏中区（白底黑字），
    // 收起无 imminent → 中区 = "2026年12月"；条区像素断言由展开态对照覆盖。
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK(!calendar.bar_visible());
    PixelStats cal_center = CountRegion(fb, 125, 4, 275, 20);
    CHECK(cal_center.white > cal_center.black);  // 反色栏白底为主
    CHECK(cal_center.black > 20);                // 中区月份文本（黑字）

    // 10.5 翻月：BOOT 短按 = 下月 → 2027-01（跨年），网格整片重绘
    std::vector<uint8_t> fb_before(fb, fb + kPixels);
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    PumpFrames(app, t, 4);
    CHECK_EQ_int(calendar.view_year(), 2027);
    CHECK_EQ_int(calendar.view_month(), 1);
    size_t changed = 0;
    for (size_t i = 0; i < kPixels; ++i) {
        if (fb_before[i] != fb[i]) ++changed;
    }
    CHECK(changed > 500);
    // KEY 短按 = 上月 → 回 2026-12（跨年回绕）
    ShortPress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(calendar.view_year(), 2026);
    CHECK_EQ_int(calendar.view_month(), 12);

    // 10.6 KEY 双击 = 日程条开关往返像素稳定（工单 41 R2：原"回今天"键移除——
    //      OnEnter 恒回今天所在月 + 标题行恒显今天 + 日视图往返亦回今天，决策记录）：
    //      展开→收起 往返后与往返前逐像素一致（const 样式换档零残留）
    std::vector<uint8_t> fb_tier(fb, fb + kPixels);
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK(calendar.bar_visible());
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK(!calendar.bar_visible());
    size_t tier_changed = 0;
    for (size_t i = 0; i < kPixels; ++i) {
        if (fb_tier[i] != fb[i]) ++tier_changed;
    }
    CHECK_EQ_int(tier_changed, 0);

    // 10.6b KEY 长按 = 跳转日视图（工单 41）：视图月 == 今天所在月 → 目标日 = 今天；
    //       日视图 KEY 长按 = 返回月历（GoBack 语义，往返栈深一致）
    const size_t depth_before_jump = app.router().back_depth();
    LongPress(app, t, rlcd_ui::Key::kUser);
    PumpFrames(app, t, 4);
    CHECK(app.router().current_page() == &app.dayview());
    CHECK_EQ_int(app.dayview().view_year(), 2026);
    CHECK_EQ_int(app.dayview().view_month(), 12);
    CHECK_EQ_int(app.dayview().view_day(), 5);
    LongPress(app, t, rlcd_ui::Key::kUser);
    PumpFrames(app, t, 4);
    CHECK(app.router().current_page() == &app.calendar());
    CHECK_EQ_int(app.router().back_depth(), depth_before_jump);
    // 月历驱逐重建后 OnEnter 契约不变：回今天所在月
    CHECK_EQ_int(calendar.view_year(), 2026);
    CHECK_EQ_int(calendar.view_month(), 12);

    // 10.7 BOOT 长按不消费 → 全局兜底 = 回主菜单（工单 30；旧语义为返回上一页）
    LongPress(app, t, rlcd_ui::Key::kBoot);
    CHECK(app.router().current_page() == &app.menu());
    CHECK_EQ_int(app.router().back_depth(), 0);  // home 清空返回栈

    // 10.8 边界注入①空日程：重进页面（OnEnter 全量刷新 + 收起复位）→ 状态栏中区
    //      显示视图月（无 imminent）；展开后行0"暂无日程"、行1 空
    app.mocks().calendar.Clear();
    app.router().NavigateTo("calendar");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.calendar());
    CHECK(!calendar.bar_visible());  // OnEnter 复位收起（不持久化）
    PixelStats empty_center = CountRegion(fb, 125, 4, 275, 20);
    CHECK(empty_center.white > empty_center.black);  // 反色栏白底
    CHECK(empty_center.black > 20);                  // 无 imminent → 中区月份文本
    DoublePress(app, t, rlcd_ui::Key::kUser);
    PixelStats empty0 = CountRegion(fb, 10, 229, 390, 244);
    PixelStats empty1 = CountRegion(fb, 10, 249, 390, 264);
    CHECK(empty0.white > 50);   // "暂无日程" 文本行
    CHECK(empty1.white < 10);   // 行1 空
    DoublePress(app, t, rlcd_ui::Key::kUser);  // 收起还原

    // 10.9 边界注入②单日多条 + 跨月：12-09 三条（格9 高亮）、2027-01-02 一条。
    //      经控制面同款投递路径刷新（PostTask → InvalidateEvents，分钟未变也即时生效）。
    auto mk = [](int y, int mo, int d, int h, int mi, const char* c) {
        rlcd_ui::CalendarEvent e;
        e.year = y; e.month = mo; e.day = d; e.hour = h; e.minute = mi; e.content = c;
        return e;
    };
    app.mocks().calendar.SetEvents({
        mk(2026, 12, 9, 9, 0, "评审一"),
        mk(2026, 12, 9, 14, 0, "评审二"),
        mk(2026, 12, 9, -1, -1, "评审三全天"),
        mk(2027, 1, 2, 8, 0, "跨月条目"),
    });
    app.router().PostTask([&app] { app.calendar().InvalidateEvents(); });
    PumpFrames(app, t, 4);
    // 格9 = row1 col2（x=114..171）：档0 row1 顶描边 y81
    CHECK_EQ_int(Px(fb, 2 * 57 + 28, 81), 255);
    // 展开后 3 行全满（12-09 三条入选，跨月条目被截断在第 4 条）
    DoublePress(app, t, rlcd_ui::Key::kUser);
    PixelStats m0 = CountRegion(fb, 10, 229, 390, 244);
    PixelStats m1 = CountRegion(fb, 10, 249, 390, 264);
    PixelStats m2 = CountRegion(fb, 10, 269, 390, 284);
    CHECK(m0.white > 50);
    CHECK(m1.white > 50);
    CHECK(m2.white > 50);
    DoublePress(app, t, rlcd_ui::Key::kUser);  // 收起还原
    // 翻到 2027-01 后跨月条目所在日（01-02 = 格5：4 空位+第 2 天，row0 col5）高亮
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // 2026-12 → 2027-01
    CHECK_EQ_int(calendar.view_month(), 1);
    CHECK_EQ_int(Px(fb, 5 * 57 + 28, 40), 255);  // 格5 顶部描边 = 白

    // 排布还原（后续人工走查从默认态开始）
    app.mocks().settings.SetString("ui", "menu_layout", "slide");
    app.router().PostTask([&app] { app.menu().ReloadLayoutFromSettings(); });
    PumpFrames(app, t, 3);

    // ---------- 10D. 日视图页（工单 41）：时间轴渲染 / 当前时间线 / 反白 /
    //                全天区 / 滚动窗 / 键位 / 月历跳转 / 驱逐重建 ----------
    // 时钟注入：2026-12-05 08:30 CST（月历段同款锚点）。日程注入覆盖边界：
    // 全天 ×1（大雪）/ imminent 09:00（+30min 反白）/ 重叠对 14:00+14:15（并排
    // 2 车道）/ 跨窗 20:00 / 日末 23:45（块高裁剪）/ 他日干扰条目（12-07）。
    app.mocks().clock.SetUnixSeconds(1796430600);
    app.mocks().calendar.SetEvents({
        mk(2026, 12, 5, 9, 0, "晨会"),
        mk(2026, 12, 5, 14, 0, "评审会"),
        mk(2026, 12, 5, 14, 15, "并行讨论"),
        mk(2026, 12, 5, 20, 0, "跨窗长日程"),
        mk(2026, 12, 5, 23, 45, "深夜"),
        mk(2026, 12, 5, -1, -1, "大雪节气"),
        mk(2026, 12, 7, 14, 30, "他日干扰"),
    });
    app.router().NavigateTo("dayview");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.dayview());
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);  // 常驻预算：单树
    auto& dayview = app.dayview();
    using rlcd_ui::DayViewModel;

    // 10D.1 视图日 = 今天（无目标注入）；全天区 1 行 → 视口档位 1（y42 h242）
    CHECK_EQ_int(dayview.view_year(), 2026);
    CHECK_EQ_int(dayview.view_month(), 12);
    CHECK_EQ_int(dayview.view_day(), 5);
    CHECK_EQ_int(dayview.band_rows(), 1);
    CHECK_EQ_int(dayview.viewport_y(), 42);
    CHECK_EQ_int(dayview.viewport_h(), 242);
    CHECK_EQ_int(dayview.layout().allday.size(), 1);
    CHECK_EQ_int(dayview.layout().blocks.size(), 5);  // 他日条目排除

    // 10D.2 时间→像素线性映射 + 车道分配 + 日末裁剪（与宿主断言共用同一模型）
    CHECK_EQ_int(dayview.layout().blocks[0].y, 360);   // 09:00 = 540*2/3
    CHECK_EQ_int(dayview.layout().blocks[0].h, 20);    // 默认 30 分钟块
    CHECK_EQ_int(dayview.layout().blocks[1].y, 560);   // 14:00
    CHECK_EQ_int(dayview.layout().blocks[2].y, 570);   // 14:15
    CHECK_EQ_int(dayview.layout().blocks[3].y, 800);   // 20:00
    CHECK_EQ_int(dayview.layout().blocks[4].y, 950);   // 23:45
    CHECK_EQ_int(dayview.layout().blocks[4].h, 10);    // 裁剪到内容底 960
    CHECK_EQ_int(dayview.layout().blocks[0].lanes, 1); // 09:00 独立簇整宽
    CHECK_EQ_int(dayview.layout().blocks[1].lanes, 2); // 14:00/14:15 重叠簇并排
    CHECK_EQ_int(dayview.layout().blocks[2].lanes, 2);
    CHECK(dayview.layout().blocks[1].lane != dayview.layout().blocks[2].lane);
    // imminent：仅 09:00（08:30 → +30min ∈ [0,60)）；14:00=+330min 不反白
    CHECK(dayview.layout().blocks[0].imminent);
    CHECK(!dayview.layout().blocks[1].imminent);
    CHECK(!dayview.layout().blocks[4].imminent);

    // 10D.3 滚动锚点：今天 → now(08:30=510) 居中 = 510 - 363/2 = 329
    CHECK_EQ_int(dayview.scroll_min(), 510 - DayViewModel::WindowMinutes(242) / 2);
    const int scroll_px = DayViewModel::MinuteToContentY(dayview.scroll_min());  // 219

    // 10D.4 当前时间线像素：screen y = 42 + y(510=340) - 219 = 163（2px 线 162..163）
    const int line_sy = dayview.viewport_y() + DayViewModel::MinuteToContentY(510) -
                        scroll_px;
    CHECK_EQ_int(line_sy, 163);
    CHECK_EQ_int(Px(fb, 200, line_sy), 255);
    CHECK_EQ_int(Px(fb, 200, line_sy - 1), 255);
    CHECK_EQ_int(Px(fb, 390, line_sy), 255);      // 横贯到右缘
    PixelStats now_chip = CountRegion(fb, 2, line_sy - 7, 43, line_sy + 6);
    CHECK(now_chip.white > now_chip.black);       // 时刻牌反白（白底黑字 08:30）
    CHECK(dayview.now_line_visible());

    // 10D.5 块渲染：晨会 imminent 反白（screen y = 42+360-219 = 183..202）；
    //       小时刻度线/标签；全天区；标题（今天前缀 + 农历）；提示行
    PixelStats imm_block = CountRegion(fb, 52, 186, 388, 199);
    CHECK(imm_block.white > imm_block.black * 2);  // 白底黑字（反白）
    CHECK_EQ_int(Px(fb, 20, 183), 255);            // 09:00 时刻线（块外左段）
    CHECK_EQ_int(Px(fb, 20, 143), 255);            // 08:00 时刻线（42+320-219）
    PixelStats hour_text = CountRegion(fb, 2, 185, 42, 199);
    CHECK(hour_text.white > 20);                   // "09:00" 刻度标签
    PixelStats allday_band = CountRegion(fb, 10, 24, 300, 39);
    CHECK(allday_band.white > 30);                 // "全天 大雪节气"
    // 工单 46：标题（日期+星期+农历）迁入反色状态栏中区（白底黑字）
    PixelStats center_title = CountRegion(fb, 125, 4, 275, 20);
    CHECK(center_title.white > center_title.black);  // 反色栏白底为主
    CHECK(center_title.black > 20);                  // 中区日期+农历文本（黑字）
    PixelStats hint_area = CountRegion(fb, 100, 289, 300, 296);
    CHECK(hint_area.white > 20);                   // 5×7 提示行
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_dayview_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("dayview 日视图快照已写出：%s\n", png);
        }
    }

    // 10D.6 分钟级移动 + 局部刷新：+3min（08:33）→ 线 162..163 → 164..165，
    //       带外像素逐一相等（不整页重排 = "不许全屏闪"的渲染级证据）
    std::vector<uint8_t> fb_before_tick(fb, fb + kPixels);
    app.mocks().clock.SetUnixSeconds(1796430600 + 180);
    PumpFrames(app, t, 35);  // >1s：PageTickTimer(1s) 与 1Hz OnRedraw 都触发过
    CHECK_EQ_int(dayview.scroll_min(), 510 - DayViewModel::WindowMinutes(242) / 2);
    CHECK_EQ_int(Px(fb, 200, 165), 255);   // 新线位（513*2/3=342 → 164..165）
    CHECK_EQ_int(Px(fb, 200, 164), 255);
    CHECK_EQ_int(Px(fb, 200, 162), 0);     // 旧线位已清（背景黑）
    CHECK_EQ_int(Px(fb, 200, 163), 0);
    {
        size_t outside_changed = 0, inside_changed = 0;
        for (int y = 0; y < SimApp::kHeight; ++y) {
            for (int x = 0; x < SimApp::kWidth; ++x) {
                const size_t i = static_cast<size_t>(y) * SimApp::kWidth + x;
                if (fb_before_tick[i] == fb[i]) continue;
                // 工单 46：分钟 tick 同时驱动时刻牌/线移动带（y150..177）与反色
                // 状态栏（y0..23）的时钟跳字；两者之外零变化 = 时间轴局部刷新证据
                if ((y >= 150 && y <= 177) || y < 24) ++inside_changed;
                else ++outside_changed;
            }
        }
        CHECK_EQ_int(outside_changed, 0);   // 带外零变化（局部脏区）
        CHECK(inside_changed > 0);
    }

    // 10D.7 KEY 双击 = 下滚 3h（两档：329→509→689）；重叠对并排渲染
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(dayview.scroll_min(), 509);
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(dayview.scroll_min(), 689);
    {
        // 14:00（lane0 x48..217）screen y = 42+560-459 = 143；14:15（lane1
        // x222..391）y = 153。普通态：黑底白框白字（对照 10D.5 反白块）。
        CHECK_EQ_int(Px(fb, 100, 143), 255);  // lane0 顶框
        CHECK_EQ_int(Px(fb, 300, 153), 255);  // lane1 顶框
        PixelStats lane0_in = CountRegion(fb, 52, 146, 213, 160);
        PixelStats lane1_in = CountRegion(fb, 226, 156, 388, 170);
        CHECK(lane0_in.black > lane0_in.white * 2);
        CHECK(lane1_in.black > lane1_in.white * 2);
        CHECK_EQ_int(Px(fb, 219, 155), 0);    // 车道间 4px 隙（背景黑）
    }

    // 10D.8 滚动触底回绕：689→869→1049→(1229 > max 1077)→0；顶格见 00:00 刻度
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(dayview.scroll_min(), 869);
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(dayview.scroll_min(), 1049);
    CHECK_EQ_int(DayViewModel::MaxScroll(242), 1077);
    DoublePress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(dayview.scroll_min(), 0);    // 回绕 0:00
    CHECK_EQ_int(Px(fb, 200, 42), 255);       // 0 点时刻线（视口顶）
    PixelStats hour0_text = CountRegion(fb, 2, 44, 42, 59);
    CHECK(hour0_text.white > 20);             // "00:00" 刻度标签

    // 10D.9 BOOT/KEY 短按 = 切日：12-06（空日：无全天区、锚 6:00、无时间线）
    //       → 12-05（回今天：全天区/锚点/时间线全恢复）
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    CHECK_EQ_int(dayview.view_day(), 6);
    CHECK_EQ_int(dayview.band_rows(), 0);
    CHECK_EQ_int(dayview.viewport_y(), 22);   // 视口档位 0（全天区收起）
    CHECK_EQ_int(dayview.viewport_h(), 262);
    CHECK_EQ_int(dayview.scroll_min(), 360);  // 他日无日程 → 6:00
    CHECK(!dayview.now_line_visible());       // 非今天无时间线
    CHECK_EQ_int(Px(fb, 200, 22), 255);       // 6 点时刻线在视口顶（22+240-240）
    ShortPress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(dayview.view_day(), 5);
    CHECK_EQ_int(dayview.band_rows(), 1);
    CHECK_EQ_int(dayview.scroll_min(), 513 - DayViewModel::WindowMinutes(242) / 2);
    CHECK(dayview.now_line_visible());

    // 10D.10 KEY 长按 = 返回月历；月历 BOOT 短按翻月后 KEY 长按 → 日视图
    //        目标 = 视图月 1 日（非今天所在月的选中日期规则）
    LongPress(app, t, rlcd_ui::Key::kUser);
    PumpFrames(app, t, 4);
    CHECK(app.router().current_page() == &app.calendar());
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // 2026-12 → 2027-01
    CHECK_EQ_int(app.calendar().view_month(), 1);
    LongPress(app, t, rlcd_ui::Key::kUser);
    PumpFrames(app, t, 4);
    CHECK(app.router().current_page() == &app.dayview());
    CHECK_EQ_int(dayview.view_year(), 2027);
    CHECK_EQ_int(dayview.view_month(), 1);
    CHECK_EQ_int(dayview.view_day(), 1);
    CHECK_EQ_int(dayview.band_rows(), 0);
    CHECK_EQ_int(dayview.scroll_min(), 360);  // 01-01 无日程（01-02 才有）→ 6:00
    CHECK(!dayview.now_line_visible());
    LongPress(app, t, rlcd_ui::Key::kUser);   // 返回月历
    PumpFrames(app, t, 4);
    CHECK(app.router().current_page() == &app.calendar());
    CHECK_EQ_int(app.calendar().view_month(), 12);  // 重进回今天所在月（既有契约）

    // 10D.11 BOOT 长按不消费 → 全局兜底回主菜单（工单 30 语义在日视图同样成立）
    app.router().NavigateTo("dayview");
    PumpFrames(app, t, 4);
    LongPress(app, t, rlcd_ui::Key::kBoot);
    CHECK(app.router().current_page() == &app.menu());
    CHECK_EQ_int(app.router().back_depth(), 0);

    // 10D.12 空日程边界：Clear → 重进（OnEnter 全量刷新）→ 无块无全天区，
    //        今天锚点 = now 居中（513 - 393/2 = 317），时间线仍显示
    app.mocks().calendar.Clear();
    app.router().NavigateTo("dayview");
    PumpFrames(app, t, 6);
    CHECK(dayview.layout().blocks.empty());
    CHECK_EQ_int(dayview.band_rows(), 0);
    CHECK_EQ_int(dayview.viewport_y(), 22);
    CHECK_EQ_int(dayview.scroll_min(), 513 - DayViewModel::WindowMinutes(262) / 2);
    CHECK(dayview.now_line_visible());
    PixelStats no_band = CountRegion(fb, 100, 24, 390, 40);
    CHECK(no_band.white < 10);              // 原全天区位置纯背景（无残影；工单 46：
                                            // 起 y24 避开反色状态栏底行，且避开左缘
                                            // 被视口裁半的 "05:00" 刻度文本）

    // 10D.13 控制面投递路径：SetEvents + PostTask → InvalidateEvents，
    //        不重进页面块即出现，滚动位保持（数据刷新不重锚）
    app.mocks().calendar.SetEvents({mk(2026, 12, 5, 10, 0, "临时会")});
    app.router().PostTask([&app] { app.dayview().InvalidateEvents(); });
    PumpFrames(app, t, 4);
    CHECK_EQ_int(dayview.layout().blocks.size(), 1);
    CHECK_EQ_int(dayview.layout().blocks[0].y, 400);  // 10:00 = 600*2/3
    CHECK_EQ_int(dayview.scroll_min(), 513 - DayViewModel::WindowMinutes(262) / 2);

    // 10D.14 驱逐重建（工单 23 LRU cap=1）：销毁 → 重进 → 视图态复位、渲染自洽
    app.router().NavigateTo("hello");       // dayview 被驱逐销毁
    PumpFrames(app, t, 4);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    app.router().NavigateTo("dayview");     // 重建
    PumpFrames(app, t, 6);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    CHECK_EQ_int(dayview.view_day(), 5);    // 重进 = 今天（OnEnter 契约）
    CHECK_EQ_int(dayview.layout().blocks.size(), 1);
    CHECK(dayview.now_line_visible());
    PixelStats rebuilt_vp = CountRegion(fb, 0, 22, 399, 283);
    CHECK(rebuilt_vp.white > 100);          // 重建后时间轴有内容（不白屏/空白）

    // 10D.15 可视化产物：恢复富样例（08:30 + 7 条边界日程）→ 常规态 + 滚动态
    //        （重叠并排）两张 PNG 供人工走查
    app.mocks().clock.SetUnixSeconds(1796430600);
    app.mocks().calendar.SetEvents({
        mk(2026, 12, 5, 9, 0, "晨会"),
        mk(2026, 12, 5, 14, 0, "评审会"),
        mk(2026, 12, 5, 14, 15, "并行讨论"),
        mk(2026, 12, 5, 20, 0, "跨窗长日程"),
        mk(2026, 12, 5, 23, 45, "深夜"),
        mk(2026, 12, 5, -1, -1, "大雪节气"),
        mk(2026, 12, 7, 14, 30, "他日干扰"),
    });
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 4);
    app.router().NavigateTo("dayview");     // 驱逐重进 → OnEnter 重读数据
    PumpFrames(app, t, 8);
    DoublePress(app, t, rlcd_ui::Key::kUser);
    DoublePress(app, t, rlcd_ui::Key::kUser);  // 滚动两档：14:00/14:15 并排入窗
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_dayview_scrolled_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("dayview 滚动态快照已写出：%s\n", png);
        }
    }
    // 状态还原：时钟回 10:30（10.4 之后原基线），回主菜单，后续节不受影响
    app.mocks().clock.SetUnixSeconds(1796430600 + 7200);
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 4);

    // ---------- 10. 番茄钟页（工单 13）：槽位点亮 / 倒计时渲染 / 键位 / 暂停 / 结束横幅 ----------
    // 区域比较助手：整帧快照与当前帧在指定区域逐像素对比
    auto RegionEquals = [&](const std::vector<uint8_t>& frame, int x1, int y1, int x2, int y2) {
        for (int y = y1; y <= y2; ++y) {
            for (int x = x1; x <= x2; ++x) {
                if (frame[static_cast<size_t>(y) * SimApp::kWidth + x] != Px(fb, x, y)) {
                    return false;
                }
            }
        }
        return true;
    };

    // 10.1 菜单槽位自动点亮（工单 05 注册表驱动契约：注册 pomodoro 页后菜单代码零改动）
    CHECK_EQ_int(menu.model().count(), 13);  // 槽位命中不新增条目（+webcfg + M1 english）
    CHECK_EQ_str(menu.model().At(5).page_id.c_str(), "pomodoro");
    CHECK(menu.model().At(5).enabled);       // 已注册 → 不再置灰

    // 10.2 导航进入（与 MCP/串口同一投递入口）
    app.router().NavigateTo("pomodoro");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.pomodoro());
    auto& pomo_page = app.pomodoro();
    auto& pomo_src = app.mocks().pomodoro;

    // 10.3 空闲态渲染：默认 25 分钟预览（倒计时区大字），黑底 + 白字 + 白卡
    CHECK_EQ_int(pomo_page.selected_minutes(), 25);
    PixelStats countdown_idle = CountRegion(fb, 80, 74, 320, 148);
    CHECK(countdown_idle.white > 500);                   // 大字数字笔画
    CHECK(countdown_idle.black > countdown_idle.white);  // 黑底为主
    PixelStats pomo_card = CountRegion(fb, 20, 208, 380, 252);
    CHECK(pomo_card.white > pomo_card.black * 3);        // AI 状态卡白底

    // 10.4 空闲键位：BOOT 短按=分钟档循环（25→45），持久化 SettingsStore（NVS 同 ns/key）
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 15);
    CHECK_EQ_int(pomo_page.selected_minutes(), 45);
    CHECK_EQ_int(app.mocks().settings.GetInt("pomodoro", "minutes", 0), 45);
    // KEY 短按=白噪音开关（开→关→开），同样持久化
    t += 10; app.PressDown(rlcd_ui::Key::kUser, t);
    t += 60; app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 15);
    CHECK(!pomo_page.noise_enabled());
    CHECK(!app.mocks().settings.GetBool("pomodoro", "noise", true));
    t += 10; app.PressDown(rlcd_ui::Key::kUser, t);
    t += 60; app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 15);
    CHECK(pomo_page.noise_enabled());

    // 10.5 KEY 长按=启动倒计时（业务内核在 source 侧，页面只做键位映射）
    const int starts_before = pomo_src.start_count();
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 25);  // ~825ms > KEY 长按阈值 550ms
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 3);
    CHECK_EQ_int(pomo_src.start_count(), starts_before + 1);
    auto run_snap = pomo_src.GetSnapshot();
    CHECK(run_snap.state == rlcd_ui::PomodoroState::kCounting);
    CHECK_EQ_int(run_snap.minutes, 45);
    CHECK_EQ_int(run_snap.total_seconds, 45 * 60);

    // 10.6 倒计时走字：1 秒后倒计时区域像素变化（渲染级证据），秒数递减
    PumpFrames(app, t, 2);
    std::vector<uint8_t> frame_cd(fb, fb + kPixels);
    t += 1100; app.Step(t);  // Mock 时钟直接跳进（模拟时间可加速）
    PumpFrames(app, t, 3);
    CHECK(!RegionEquals(frame_cd, 80, 74, 320, 148));
    CHECK_EQ_int(pomo_src.GetSnapshot().remaining_seconds, 45 * 60 - 1);

    // 10.7 BOOT 短按=暂停：走秒冻结（倒计时区域像素不再变化）
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 15);
    CHECK(pomo_src.GetSnapshot().state == rlcd_ui::PomodoroState::kPaused);
    PumpFrames(app, t, 3);
    std::vector<uint8_t> frame_paused(fb, fb + kPixels);
    // 暂停冻结用**相对**断言（暂停瞬间剩余秒为基准）：绝对秒数依赖长按阈值相位
    //（550/600/700 调优会平移启动时刻），冻结语义本身与阈值无关
    const int rem_at_pause = pomo_src.GetSnapshot().remaining_seconds;
    t += 5000; app.Step(t);
    PumpFrames(app, t, 3);
    CHECK_EQ_int(pomo_src.GetSnapshot().remaining_seconds, rem_at_pause);
    CHECK(RegionEquals(frame_paused, 80, 74, 320, 148));

    // 10.8 BOOT 短按=恢复；KEY 长按=停止（回空闲，不触发结束横幅）
    t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
    t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
    PumpFrames(app, t, 15);
    CHECK(pomo_src.GetSnapshot().state == rlcd_ui::PomodoroState::kCounting);
    const int finished_before_stop = pomo_src.finished_count();
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 25);
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 3);
    CHECK(pomo_src.GetSnapshot().state == rlcd_ui::PomodoroState::kIdle);
    CHECK_EQ_int(pomo_src.finished_count(), finished_before_stop);  // 手动停止不算自然结束
    CHECK(!pomo_page.finished_banner_visible());

    // 10.9 自然结束：1 分钟轮（对位 MCP 工具启动路径：同一 source 对象）→ 拨钟 61s →
    //     结束横幅（屏幕提醒）+ 进度条拉满；8 秒后横幅自动消除
    pomo_src.Start(1, true);
    PumpFrames(app, t, 3);
    t += 61000; app.Step(t);
    PumpFrames(app, t, 3);
    CHECK_EQ_int(pomo_src.finished_count(), finished_before_stop + 1);
    CHECK(pomo_src.GetSnapshot().state == rlcd_ui::PomodoroState::kIdle);
    CHECK(pomo_page.finished_banner_visible());
    PixelStats banner_line = CountRegion(fb, 0, 42, 399, 58);  // 状态行出现横幅文案
    CHECK(banner_line.white > 50);
    PixelStats bar_full = CountRegion(fb, 40, 163, 360, 169);  // 进度条满格=黑填充
    CHECK(bar_full.black > bar_full.white * 3);
    t += 8500; app.Step(t);
    PumpFrames(app, t, 3);
    CHECK(!pomo_page.finished_banner_visible());

    // 10.10 SD 降级：白噪音不可用时信息行文案变化（文案映射在宿主模型测试断言，
    //      这里验证渲染层跟随 + 无卡不崩溃）。noise_available 缓存在进页时刷新。
    pomo_src.SetSdAvailable(false);
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 3);
    app.router().NavigateTo("pomodoro");
    PumpFrames(app, t, 4);
    std::vector<uint8_t> frame_info(fb, fb + kPixels);
    pomo_src.SetSdAvailable(true);
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 3);
    app.router().NavigateTo("pomodoro");
    PumpFrames(app, t, 4);
    CHECK(!RegionEquals(frame_info, 0, 180, 399, 196));  // 信息行（y=180..196）像素变化

    // 番茄钟可视化产物（人工走查用，非断言）
    {
        char pomo_png[512];
        std::snprintf(pomo_png, sizeof(pomo_png), "%s\\rlcd_sim_pomodoro_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(pomo_png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("番茄钟快照已写出：%s\n", pomo_png);
        }
    }
    // ---------- 11. 世界时钟页（工单 11+45）：昼夜地图/标点/三城市列/UTC行/跨日/局部刷新 ----------
    app.router().NavigateTo("worldclock");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.worldclock());
    auto& wc = app.worldclock();

    // 11.1 默认三城市（spec 用户故事 22）+ 主菜单槽位点亮（注册即点亮，工单 05 契约）
    CHECK_EQ_str(wc.model().city(0)->zh, "北京");
    CHECK_EQ_str(wc.model().city(1)->zh, "新德里");
    CHECK_EQ_str(wc.model().city(2)->zh, "柏林");
    bool slot_enabled = false;
    for (size_t i = 0; i < app.menu().model().count(); ++i) {
        const auto& e = app.menu().model().At(i);
        if (e.page_id == "worldclock") slot_enabled = e.enabled;
    }
    CHECK(slot_enabled);

    // 11.2 注入确定性时刻（2026-07-01T12:00Z，subsolar≈+1° δ≈+23.1°）：
    //      昼夜地图 1-bit 纯两值 + 四象限密度契约（对齐 4×4 块，与模型宿主断言同口径）
    app.mocks().clock.SetUnixSeconds(1782907200);
    app.mocks().clock.SetTimeSynced(true);
    PumpFrames(app, t, 40);  // 跨过 1Hz OnRedraw → 昼夜合成生效
    CHECK(wc.night_overlay_active());
    auto count_block = [&](int x0, int y0) {
        int w = 0;
        for (int y = y0; y < y0 + 4; ++y)
            for (int x = x0; x < x0 + 4; ++x)
                if (Px(fb, x, y) == 255) ++w;
        return w;
    };
    // 全图仅黑白两值（1-bit 阈值管线）
    PixelStats map_area = CountRegion(fb, 0, 0, 399, 159);
    CHECK_EQ_int(map_area.other, 0);
    CHECK(map_area.white > 4000);
    CHECK(map_area.black > 30000);
    // 昼侧陆地（中非 lon~20 lat~4，subsolar 侧）= 实心 16/16 白
    CHECK_EQ_int(count_block(220, 88), 16);
    // 夜侧陆地（澳洲内陆 lon~135 lat~-25）= 点状 4/16 白
    CHECK_EQ_int(count_block(348, 120), 4);
    // 昼侧海洋（北大西洋 lon~-44 lat~30）= 0/16 白
    CHECK_EQ_int(count_block(148, 60), 0);
    // 夜侧海洋（东南太平洋 lon~-128 lat~-32）= 稀疏 1/16 白
    CHECK_EQ_int(count_block(56, 128), 1);

    // 11.3 晨昏线随 UTC 线性西移：同一昼侧陆地像素 (222,89) 在 12:00Z=白（昼），
    //      00:00Z（subsolar 移到 ~180°）翻为夜侧陆地、该 Bayer 格熄灭=黑。
    CHECK_EQ_int(Px(fb, 222, 89), 255);
    app.mocks().clock.SetUnixSeconds(1782864000);  // 2026-07-01T00:00Z
    PumpFrames(app, t, 40);
    CHECK_EQ_int(Px(fb, 222, 89), 0);
    app.mocks().clock.SetUnixSeconds(1782907200);  // 复位 12:00Z
    PumpFrames(app, t, 40);

    // 11.4 夜半球抖动确定性：同一时刻重进页面两次，地图区（y24..159，避开状态栏
    //      分钟跳字）逐字节一致（同帧确定性，渲染管线级证据）
    std::vector<uint8_t> map_a(fb + 24 * 400, fb + 160 * 400);
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 3);
    app.router().NavigateTo("worldclock");
    PumpFrames(app, t, 8);
    std::vector<uint8_t> map_b(fb + 24 * 400, fb + 160 * 400);
    CHECK(std::memcmp(map_a.data(), map_b.data(), map_a.size()) == 0);

    // 11.5 三城市标点：反白圆点落投影中心，昼夜两区都可读（静区保底图为昼，
    //      标点白盘盖其上 → 中心恒白）
    for (int i = 0; i < 3; ++i) {
        const rlcd_ui::MapPoint p = wc.marker_point(i);
        CHECK_EQ_int(Px(fb, p.x, p.y), 255);
    }

    // 11.6 三城市列（工单 45 R2 英文化/图标化）：当地 HH:MM + DST + 日期周 +
    //      出/落图标数字 + 昼长图标数字（本地天文计算，零 API）。北京/新德里/柏林 @12:00Z。
    CHECK_EQ_str(wc.time_text(0).c_str(), "20:00");   // 北京 CST
    CHECK_EQ_str(wc.time_text(1).c_str(), "17:30");   // 新德里 IST（半小时区）
    CHECK_EQ_str(wc.time_text(2).c_str(), "14:00");   // 柏林 CEST
    CHECK_EQ_str(wc.dst_text(0).c_str(), "");         // 北京无 DST
    CHECK_EQ_str(wc.dst_text(2).c_str(), "DST");      // 柏林 7 月 CEST（R2 英文标记）
    CHECK_EQ_str(wc.offset_text(1).c_str(), "UTC+5:30");
    CHECK_EQ_str(wc.offset_text(0).c_str(), "UTC+8");
    // 日出日落对 astral 参考值（北京 7-01：04:49:38/19:46:34，昼长 896min）
    CHECK_EQ_str(wc.sun_text(0).c_str(), "04:49 19:46");
    CHECK(wc.daylen_text(0).rfind("14:", 0) == 0);   // 北京 7-01 昼长 14:5x
    CHECK(wc.sun_text(2).rfind("04:", 0) == 0);      // 柏林日出 04:xx
    CHECK(wc.daylen_text(2).rfind("16:", 0) == 0);   // 柏林 7-01 昼长 16:4x
    // Unifont 1bpp 字形逐像素断言（R3）：时间列 "20:00" @ (4,186)，8px 前进、
    // 16 行字盒顶对齐 label y——与 assets/unifont subset.hex 源位图逐位一致
    // （'2'=0x32 / '0'=0x30 / ':'=0x3A 机械转录）。
    auto check_glyph = [&](int x0, int y0, const uint8_t* rows16) {
        for (int r = 0; r < 16; ++r) {
            for (int b = 0; b < 8; ++b) {
                const int expect = (rows16[r] >> (7 - b)) & 1 ? 255 : 0;
                CHECK_EQ_int(Px(fb, x0 + b, y0 + r), expect);
            }
        }
    };
    static const uint8_t kUni2[16] = {0x00, 0x00, 0x00, 0x00, 0x3C, 0x42, 0x42,
                                      0x02, 0x0C, 0x10, 0x20, 0x40, 0x40, 0x7E,
                                      0x00, 0x00};
    static const uint8_t kUni0[16] = {0x00, 0x00, 0x00, 0x00, 0x18, 0x24, 0x42,
                                      0x46, 0x4A, 0x52, 0x62, 0x42, 0x24, 0x18,
                                      0x00, 0x00};
    static const uint8_t kUniC[16] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18,
                                      0x18, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00,
                                      0x00, 0x00};
    check_glyph(4, 186, kUni2);    // '2'
    check_glyph(12, 186, kUni0);   // '0'
    check_glyph(20, 186, kUniC);   // ':'
    check_glyph(28, 186, kUni0);   // '0'
    // UTC 行首字 'U'（19 字符 ×8px 居中 → x=124）
    static const uint8_t kUniU[16] = {0x00, 0x00, 0x00, 0x00, 0x42, 0x42, 0x42,
                                      0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C,
                                      0x00, 0x00};
    check_glyph(124, 272, kUniU);
    // 出/昼长图标渲染（12×10 白-on-黑，行3/行5 垂直居中 y+3）：白像素计数非空
    PixelStats ic_sr = CountRegion(fb, 4, 211, 15, 220);
    CHECK(ic_sr.white >= 30 && ic_sr.white <= 70 && ic_sr.other == 0);
    PixelStats ic_dl = CountRegion(fb, 4, 255, 15, 264);
    CHECK(ic_dl.white >= 30 && ic_dl.white <= 70 && ic_dl.other == 0);

    // 11.7 UTC 行（居中，工单 45 底部三项之一；R2 英文星期）
    CHECK_EQ_str(wc.utc_text().c_str(), "UTC 12:00 07-01 Wed");

    // 11.8 城市行跨日期变更线（悉尼 vs 洛杉矶）：2026-07-01T23:00Z →
    //      悉尼已跨日 07-02 周四、LA 仍 07-01 周三（南半球冬令时=无 DST）
    app.mocks().settings.SetString("ui", "clock.city1", "悉尼");
    app.mocks().settings.SetString("ui", "clock.city2", "洛杉矶");
    app.router().PostTask([&app] { app.worldclock().ReloadCities(); });
    app.mocks().clock.SetUnixSeconds(1782946800);  // 2026-07-01T23:00Z
    PumpFrames(app, t, 40);
    // R3：每城日期行已删（用户批注）；跨日期变更线的日期/星期串断言由宿主
    // TestWorldClockUtcLineAndDateRow 承载（FormatDate 同口径），渲染层校时/DST。
    CHECK_EQ_str(wc.time_text(0).c_str(), "09:00");
    CHECK_EQ_str(wc.dst_text(0).c_str(), "");            // 悉尼 7 月=冬，无 DST
    CHECK_EQ_str(wc.time_text(1).c_str(), "16:00");
    CHECK_EQ_str(wc.dst_text(1).c_str(), "DST");         // LA 7 月=PDT

    // 11.9 改城市（控制面同路径）+ 标点随配置移动到太平洋夜区反白
    app.mocks().settings.SetString("ui", "clock.city1", "檀香山");
    app.router().PostTask([&app] { app.worldclock().ReloadCities(); });
    app.mocks().clock.SetUnixSeconds(1782907200);  // 复位 12:00Z
    PumpFrames(app, t, 8);
    CHECK_EQ_str(wc.model().city(0)->zh, "檀香山");
    CHECK_EQ_str(wc.offset_text(0).c_str(), "UTC-10");
    {
        const rlcd_ui::MapPoint p = wc.marker_point(0);
        CHECK_EQ_int(p.x, 25);
        CHECK_EQ_int(p.y, 71);
        CHECK_EQ_int(Px(fb, p.x, p.y), 255);  // 静区+白盘：夜区海洋上仍反白可读
    }

    // 11.10 未同步降级（交付物 7 + 工单 45 R2）：时间列"Syncing"、天文/UTC 行"--"、
    //       地图退回纯底图（不叠加昼夜）。
    app.mocks().settings.SetString("ui", "clock.city1", "北京");  // 还原槽位 1
    app.router().PostTask([&app] { app.worldclock().ReloadCities(); });
    PumpFrames(app, t, 6);
    app.mocks().clock.SetTimeSynced(false);
    PumpFrames(app, t, 40);
    CHECK_EQ_str(wc.time_text(0).c_str(), "Syncing");  // R2 全英文降级文案
    CHECK_EQ_str(wc.sun_text(0).c_str(), "--");
    CHECK_EQ_str(wc.daylen_text(0).c_str(), "--");
    CHECK_EQ_str(wc.utc_text().c_str(), "UTC --");
    CHECK(!wc.night_overlay_active());
    // 未同步：昼长图标隐藏（行5 图标区 x4..15 全黑；行3 由 "--" 兜底文案占用）
    PixelStats ic_off = CountRegion(fb, 4, 255, 15, 264);
    CHECK_EQ_int(ic_off.white, 0);
    // 纯底图：夜侧海洋块（56,128）恢复 0/16（无 1/16 昼夜稀疏点）
    CHECK_EQ_int(count_block(56, 128), 0);
    // 昼侧陆地块（220,88）底图仍实心 16
    CHECK_EQ_int(count_block(220, 88), 16);
    app.mocks().clock.SetTimeSynced(true);
    PumpFrames(app, t, 40);

    // 11.11 每分钟跳字不全屏闪（工单 45）：+60s 后底部时间列像素变化（分钟进位），
    //       但地图区（y24..159）仅晨昏线细带移动——绝大多数像素逐字节不变
    //       （diff < 4000px，证明非整屏重抖动；旧工单 11 静态地图断言已升级）。
    app.mocks().clock.SetUnixSeconds(1782907200);  // 北京 20:00
    PumpFrames(app, t, 40);
    CHECK_EQ_str(wc.time_text(0).c_str(), "20:00");
    std::vector<uint8_t> before_tick(fb, fb + kPixels);
    app.mocks().clock.SetUnixSeconds(1782907260);  // 北京 20:01
    PumpFrames(app, t, 40);
    CHECK_EQ_str(wc.time_text(0).c_str(), "20:01");
    // 底部时间列（y183..202，行2 HH:MM）像素变化
    PixelStats t_before = CountRegion(before_tick.data(), 4, 186, 396, 201);
    PixelStats t_after = CountRegion(fb, 4, 186, 396, 201);
    CHECK(t_before.white != t_after.white || t_before.black != t_after.black);
    // 地图区（y24..159）逐像素 diff 上界：晨昏线细带，非整屏
    int map_diff = 0;
    for (size_t i = 24 * 400; i < 160 * 400; ++i) {
        if (before_tick[i] != fb[i]) ++map_diff;
    }
    CHECK(map_diff > 0);        // 确有移动（分钟 tick 触发重合成）
    CHECK(map_diff < 4000);     // 但仅细带（<< 400×136=54400 全区）

    // 可视化产物（人工辨识度走查用，非断言）
    {
        char wc_png[512];
        std::snprintf(wc_png, sizeof(wc_png), "%s\\rlcd_sim_worldclock_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(wc_png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("worldclock 快照已写出：%s\n", wc_png);
        }
    }
    app.mocks().clock.SetUnixSeconds(-1);  // 还原跟随宿主墙钟
    app.router().GoBack();                 // 回主菜单（后续人工走查起点）
    PumpFrames(app, t, 3);
    // ---------- 12. webcfg 页（工单 08；工单 60：QR 编码带会话 token 的扫码 URL） ----------
    // 12.1 设置页 textcfg（selected=9）：KEY 长按=进入编辑 → KEY 长按=确认 →
    //      Mock 服务开启 + 跳转 webcfg 页（三入口同分发的设置页路径）
    app.router().NavigateTo("settings");
    PumpFrames(app, t, 3);
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // 7 → 8
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // 8 → 9 = textcfg
    CHECK_EQ_int(settings.model().selected(), 9);
    app.mocks().webcfg.SetUrl("http://10.0.0.23/");
    app.mocks().webcfg.SetToken("0a1b2c3d4e5f");  // 工单 60：确定性 mock token（基线可复现）
    LongPress(app, t, rlcd_ui::Key::kUser);   // 进入编辑态（动作条目）
    CHECK(settings.model().state() == SettingsState::kEdit);
    CHECK_EQ_str(settings.model().EditedKey(), "textcfg");
    LongPress(app, t, rlcd_ui::Key::kUser);   // 确认 → ExecuteAction(textcfg, open)
    PumpFrames(app, t, 6);
    CHECK_EQ_int(app.mocks().webcfg.open_count(), 1);
    CHECK(app.mocks().webcfg.IsRunning());
    CHECK(app.router().current_page() == &app.webcfg());

    // 12.2 QR + URL 渲染断言（工单 31 几何 + 工单 60 v3 复核）：
    //      屏显文本 = **裸地址**（token 不上文本行）；QR 编码 = **扫码串**（裸 + ?t=token）。
    //      几何：32B → v3 / 29 模块 / 模块 4px / 画布居中余量 4px → 模块区起点
    //      (36+4, 72+4)；静区 = 白底环 20px + 余量 4px = 6 模块 ≥ ISO 18004 的 4。
    //      逐模块矩阵与独立基准（python-qrcode）的比对在 tests/verify_qr.py。
    auto& webcfg = app.webcfg();
    CHECK(webcfg.showing_running());
    CHECK_EQ_str(webcfg.url_text().c_str(), "http://10.0.0.23/");
    const std::string scan = webcfg.scan_url_text();
    CHECK_EQ_str(scan.c_str(), "http://10.0.0.23/?t=0a1b2c3d4e5f");
    // Mock 与生产公式同源（防口径漂移：设备侧扫码串 = WebConfigModel::BuildScanUrl）
    CHECK_EQ_str(scan.c_str(),
                 rlcd_ui::WebConfigModel::BuildScanUrl("http://10.0.0.23/", "0a1b2c3d4e5f")
                     .c_str());
    const auto geo = rlcd_ui::WebConfigModel::QrGeometryFor(scan.size());
    CHECK_EQ_int(geo.version, 3);
    CHECK_EQ_int(geo.grid, 29);
    CHECK_EQ_int(geo.module_px, 4);
    CHECK_EQ_int(geo.margin_px, 4);
    CHECK(geo.quiet_modules >= 4);
    const int mod = geo.module_px;
    const int grid = geo.grid;
    const int qr_w = mod * grid;                    // 模块区边长（116）
    const int qx = 36 + geo.margin_px;              // 模块区左上（画布 (36,72) + 余量）
    const int qy = 72 + geo.margin_px;
    int ring_nonwhite = 0;
    for (int y = 52; y < 52 + 165; ++y) {
        for (int x = 16; x < 16 + 165; ++x) {
            const bool in_qr = x >= qx && x < qx + qr_w && y >= qy && y < qy + qr_w;
            if (!in_qr && Px(fb, x, y) != 255) ++ring_nonwhite;
        }
    }
    CHECK_EQ_int(ring_nonwhite, 0);  // 静区（环 + 画布余量）全白
    // 定位图案中心模块恒暗：v3 → finder 位于模块 (3,3)/(25,3)/(3,25)
    CHECK_EQ_int(Px(fb, qx + 3 * mod + mod / 2, qy + 3 * mod + mod / 2), 0);      // 左上
    CHECK_EQ_int(Px(fb, qx + 25 * mod + mod / 2, qy + 3 * mod + mod / 2), 0);     // 右上
    CHECK_EQ_int(Px(fb, qx + 3 * mod + mod / 2, qy + 25 * mod + mod / 2), 0);     // 左下
    PixelStats qr_area = CountRegion(fb, qx, qy, qx + qr_w, qy + qr_w);
    CHECK(qr_area.black > 500);   // QR 暗模块
    CHECK(qr_area.white > 500);   // QR 亮模块
    PixelStats url_area = CountRegion(fb, 196, 52, 396, 128);
    CHECK(url_area.white > 100);  // "访问地址" + URL 文本（裸地址，不含 token）
    PixelStats status_area = CountRegion(fb, 196, 130, 396, 182);
    CHECK(status_area.white > 30);  // 状态行（服务运行中）
    // 模块矩阵指纹（FNV-1a 逐模块中心采样）：形态断言的"图案确实随 token 变"判据
    auto module_hash = [&](void) {
        unsigned long long h = 1469598103934665603ULL;
        for (int r = 0; r < grid; ++r) {
            for (int c = 0; c < grid; ++c) {
                const bool dark =
                    Px(fb, qx + c * mod + mod / 2, qy + r * mod + mod / 2) < 128;
                h = (h ^ (dark ? 1ULL : 0ULL)) * 1099511628211ULL;
            }
        }
        return h;
    };
    const unsigned long long hash_a = module_hash();
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_webcfg_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("webcfg 页快照已写出：%s\n", png);
        }
        // 工单 60：QR 实际内容一并写出 → verify_qr.py 以它为基准串（消除"测试注入
        // URL vs 验证脚本默认 URL"的口径漂移；token 化后两者必须同源）
        char txt[512];
        std::snprintf(txt, sizeof(txt), "%s\\rlcd_sim_webcfg_url.txt", tmp ? tmp : ".");
        if (std::FILE* fh = std::fopen(txt, "wb")) {
            std::fwrite(scan.data(), 1, scan.size(), fh);
            std::fclose(fh);
            std::printf("webcfg QR 内容已写出：%s（%s）\n", txt, scan.c_str());
        }
    }

    // 12.2b **形态断言**（工单 60 基线语义核定）：真机每次 Start 的 token 随机 →
    //      QR 字节不可复现，故 23 号基线的"每次不同"维度改由形态守门：换 token
    //      重渲染后 ① 几何形态恒定（版本/模块/静区/finder 位置/环全白）② 模块图案
    //      改变（token 确实进了 QR）。字节基线本身仍保留（mock token 确定性）。
    app.mocks().webcfg.SetToken("ffffffffffff");
    webcfg.OnEnter();  // 强制 Refresh（不动服务开/关计数，不改路由栈）
    PumpFrames(app, t, 4);
    CHECK_EQ_str(webcfg.scan_url_text().c_str(), "http://10.0.0.23/?t=ffffffffffff");
    const auto geo_b = rlcd_ui::WebConfigModel::QrGeometryFor(webcfg.scan_url_text().size());
    CHECK_EQ_int(geo_b.version, geo.version);        // 版本恒定（token 长度固定 → 包络内）
    CHECK_EQ_int(geo_b.module_px, geo.module_px);    // 模块尺寸恒定（4px）
    CHECK_EQ_int(geo_b.margin_px, geo.margin_px);
    CHECK_EQ_int(geo_b.quiet_modules, geo.quiet_modules);
    int ring_b = 0;
    for (int y = 52; y < 52 + 165; ++y) {
        for (int x = 16; x < 16 + 165; ++x) {
            const bool in_qr = x >= qx && x < qx + qr_w && y >= qy && y < qy + qr_w;
            if (!in_qr && Px(fb, x, y) != 255) ++ring_b;
        }
    }
    CHECK_EQ_int(ring_b, 0);
    CHECK_EQ_int(Px(fb, qx + 3 * mod + mod / 2, qy + 3 * mod + mod / 2), 0);
    CHECK_EQ_int(Px(fb, qx + 25 * mod + mod / 2, qy + 25 * mod + mod / 2), 0);
    const unsigned long long hash_b = module_hash();
    CHECK(hash_a != hash_b);  // 图案随 token 改变（QR 内容确实是扫码串）
    app.mocks().webcfg.SetToken("0a1b2c3d4e5f");  // 还原（后续断言/截图用确定性 token）
    webcfg.OnEnter();
    PumpFrames(app, t, 4);
    CHECK_EQ_int(module_hash(), hash_a);  // 同 token → 同图案（渲染确定性）

    // 12.3 页内 KEY 长按 = 关闭服务（状态行同步）
    LongPress(app, t, rlcd_ui::Key::kUser);
    PumpFrames(app, t, 4);
    CHECK_EQ_int(app.mocks().webcfg.close_count(), 1);
    CHECK(!app.mocks().webcfg.IsRunning());
    CHECK(!webcfg.showing_running());

    // 12.4 KEY 长按 = 重新开启；BOOT 长按不消费 → 全局兜底 = 回主菜单（工单 30，
    //      旧语义为返回设置页）
    LongPress(app, t, rlcd_ui::Key::kUser);
    PumpFrames(app, t, 4);
    CHECK(app.mocks().webcfg.IsRunning());
    CHECK(webcfg.showing_running());
    LongPress(app, t, rlcd_ui::Key::kBoot);
    PumpFrames(app, t, 4);
    CHECK(app.router().current_page() == &app.menu());
    CHECK_EQ_int(app.router().back_depth(), 0);  // home 清空返回栈

    // ---------- 13. 天气页（工单 12）：布局/6 类图标/降级状态机/刷新键位 ----------
    // 进程 TZ 固定为 UTC+8：预报列"今天偏移"依赖本地日期，跨机器可复现
    SetProcessTz("CST-8");
    app.router().NavigateTo("weather");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.weather());
    auto& wx = app.weather();
    const size_t kPixelsWx = static_cast<size_t>(SimApp::kWidth) * SimApp::kHeight;

    // 13.1 主菜单槽位点亮（注册即点亮，工单 05 契约）+ 默认 Mock → kLive
    {
        bool slot_enabled = false;
        for (size_t i = 0; i < app.menu().model().count(); ++i) {
            const auto& e = app.menu().model().At(i);
            if (e.page_id == "weather") slot_enabled = e.enabled;
        }
        CHECK(slot_enabled);
    }
    const std::vector<rlcd_ui::WeatherHour> default_hourly =
        app.mocks().weather.GetHourly();  // 13.7 边界态注入后还原用
    app.mocks().clock.SetUnixSeconds(1796428800);  // 2026-12-05T00:00Z = 北京 08:00
    app.mocks().clock.SetTimeSynced(true);
    PumpFrames(app, t, 40);
    CHECK(wx.status() == rlcd_ui::WeatherStatus::kLive);
    CHECK(!wx.guide_visible());
    CHECK_EQ_str(wx.city_text().c_str(), "上海市");
    // 工单 44 ①：城市迁入 PageChrome 状态栏中区（kCustom）
    CHECK_EQ_str(wx.chrome().center_text().c_str(), "上海市");
    CHECK_EQ_str(wx.temp_text().c_str(), "12°");
    CHECK_EQ_str(wx.feels_text().c_str(), "体感 4°");
    CHECK_EQ_str(wx.status_text().c_str(), "08:00 更新");  // fetched 未知 → HH:MM 标记
    // 工单 48 R2 终选：增强信息图标化并入头部指标格（独立增强行已拆除）
    CHECK_EQ_str(wx.metric_humidity().c_str(), "100%");
    CHECK_EQ_str(wx.metric_uv().c_str(), "UV--");
    CHECK_EQ_str(wx.metric_wind().c_str(), "东北风33");
    CHECK_EQ_str(wx.metric_sunrise().c_str(), "06:32");
    CHECK_EQ_str(wx.metric_sunset().c_str(), "16:51");
    // 5 列：今天/明天/周一/周二/周三（2026-12-05 周六起算）
    CHECK_EQ_str(wx.day_text(0).c_str(), "今天");
    CHECK_EQ_str(wx.day_text(1).c_str(), "明天");
    CHECK_EQ_str(wx.day_text(2).c_str(), "周一");
    CHECK_EQ_str(wx.day_text(4).c_str(), "周三");
    // 工单 44 ③：高低温合并行 "14°/8°"
    CHECK_EQ_str(wx.temps_text(0).c_str(), "14°/8°");
    CHECK_EQ_str(wx.temps_text(3).c_str(), "2°/-9°");  // 极寒边界
    // 图标归并：101→多云 100→晴 302 雷阵雨→雨 404 雨夹雪→雪 501→雾
    CHECK(wx.now_icon() == rlcd_ui::WeatherIcon::kPartly);
    CHECK(wx.col_icon(0) == rlcd_ui::WeatherIcon::kPartly);
    CHECK(wx.col_icon(1) == rlcd_ui::WeatherIcon::kClear);
    CHECK(wx.col_icon(2) == rlcd_ui::WeatherIcon::kRain);
    CHECK(wx.col_icon(3) == rlcd_ui::WeatherIcon::kSnow);
    CHECK(wx.col_icon(4) == rlcd_ui::WeatherIcon::kFog);

    // 13.1b 工单 44 ④：24h 折线图观测面（默认 Mock：0 时起 24 条，温度 2..15，
    //       午后降水带；时钟北京 08:00 → 标记插在样本 8 上）。几何期望值全部
    //       按 HourChartModel 契约手工核算：Y 轴 NiceScale(2,15) → [0,15] step5；
    //       绘图区原点 = 页面 (4,202，工单 48 R2 头部让位上移) + 组件内 (4,2)；
    //       绘图区高 = h86-34 = 52（工单 48 R2 加高）。
    {
        auto& chart = wx.chart();
        CHECK(chart.visible());
        CHECK_EQ_int(chart.point_count(), 24);
        CHECK_EQ_int(chart.scale_min(), 0);
        CHECK_EQ_int(chart.scale_max(), 15);
        // 最高温 15°（样本 12，首现）→ 绘图区顶 y = 202+2 = 204
        CHECK_EQ_int(chart.point_y(12), 204);
        // 最低温 2°（样本 3）→ y = 202 + 2+52 - round(2*52/15=6.93→7) = 249
        CHECK_EQ_int(chart.point_y(3), 249);
        // x 槽中心：slot=384/24=16，x(i) = 4(页原点) + 4(组件内) + 16i + 8
        CHECK_EQ_int(chart.point_x(0), 16);
        CHECK_EQ_int(chart.point_x(23), 384);
        // 当前时刻标记：base=0，now=08:00 → f=8 → 组件内 x=4+16*8.5=140 → 绝对 144
        CHECK_EQ_int(chart.marker_x(), 144);
        // 时间标签每 3h 抽稀（"HH" 两位补零）
        CHECK_EQ_str(chart.label_text(0).c_str(), "00");
        CHECK_EQ_str(chart.label_text(2).c_str(), "06");
        CHECK_EQ_str(chart.label_text(7).c_str(), "21");
        // 降水柱：pop90（样本 12）→ round(90*14/100)=13；pop0 → 0
        CHECK_EQ_int(chart.bar_height(12), 13);
        CHECK_EQ_int(chart.bar_height(0), 0);
    }

    // 13.2 渲染级：1-bit 全页仅黑白；① 反色实况行（白底黑字：大温度/反色图标/
    //      更新戳墨迹）；③ 5 列图标（白底黑字区外，白像素）两两互异；
    //      ④ 折线图区：折线/降水柱/基线/时间标签/当前时刻虚线标记均有墨迹
    {
        PixelStats page_all = CountRegion(fb, 0, 0, 399, 299);
        CHECK_EQ_int(page_all.other, 0);
        // ① 反色状态栏区（y0..83 白底为主：chrome 栏 + 实况行）
        PixelStats head = CountRegion(fb, 0, 0, 399, 83);
        CHECK(head.white > head.black * 3);
        // 48px 大温度（黑字白底，x62..174）
        PixelStats temp_area = CountRegion(fb, 62, 27, 174, 79);
        CHECK(temp_area.black > 60);
        // 48px 反色点阵图标（黑图形白底，x8..56）
        PixelStats now_icon = CountRegion(fb, 8, 30, 56, 78);
        CHECK(now_icon.black > 100);
        // 更新戳（右对齐黑字，行 1）
        PixelStats stamp = CountRegion(fb, 240, 28, 394, 48);
        CHECK(stamp.black > 20);
        // ③ 5 列图标（白图形黑底，y115..162，工单 48 R2 上移）两两像素互异（6 类点阵资产）
        std::vector<std::vector<uint8_t>> col_snips;
        for (int i = 0; i < 5; ++i) {
            const int x0 = i * 80 + 16;
            PixelStats ic = CountRegion(fb, x0, 115, x0 + 47, 162);
            CHECK(ic.white > 60);  // 每列图标非空
            std::vector<uint8_t> snip(48 * 48);
            for (int y = 0; y < 48; ++y) {
                std::memcpy(snip.data() + y * 48,
                            fb + static_cast<size_t>(115 + y) * SimApp::kWidth + x0, 48);
            }
            col_snips.push_back(std::move(snip));
        }
        for (int a = 0; a < 5; ++a) {
            for (int b = a + 1; b < 5; ++b) {
                CHECK(col_snips[a] != col_snips[b]);  // 5 类图标像素互异
            }
        }
        // ④ 折线图区（y202..287，工单 48 R2 上移加高）：温度折线绘图带有白墨迹
        PixelStats plot = CountRegion(fb, 8, 204, 392, 256);
        CHECK(plot.white > 30);
        // 降水柱（样本 12：pop90 → 高 13，柱区 x204..212, y265..277 近全白）
        PixelStats bar12 = CountRegion(fb, 204, 265, 212, 277);
        CHECK(bar12.white > 80);
        // 降水基线（1px 白线横贯绘图宽）
        PixelStats baseline = CountRegion(fb, 8, 278, 392, 278);
        CHECK(baseline.white > 300);
        // 当前时刻标记（x=144 竖虚线 dash3/3：有墨迹但明显少于实线）
        PixelStats marker_col = CountRegion(fb, 144, 212, 144, 277);
        CHECK(marker_col.white > 15);
        CHECK(marker_col.white < 55);
        // 时间标签行（5×7 白字，y280..287）
        PixelStats hour_labels = CountRegion(fb, 8, 280, 392, 287);
        CHECK(hour_labels.white > 10);
    }

    // 13.3 过期降级（断网/超时语义）：fetched 拨旧 2h → kStale + "缓存 ·" 前缀，
    //      数据照常显示（不白屏）。更新戳 = 绝对时间（工单 40）：fetched =
    //      12-04T22:00Z = 北京 12-05 06:00，now = 北京 08:00 → 当天形态
    {
        rlcd_ui::WeatherNow stale = app.mocks().weather.GetNow();
        stale.fetched_unix = 1796428800 - 2 * 3600;
        app.mocks().weather.SetNow(stale);
        PumpFrames(app, t, 40);
        CHECK(wx.status() == rlcd_ui::WeatherStatus::kStale);
        CHECK_EQ_str(wx.status_text().c_str(), "缓存 · 更新于 06:00");
        CHECK_EQ_str(wx.temp_text().c_str(), "12°");  // 缓存数据仍在
        PixelStats data_area = CountRegion(fb, 0, 0, 399, 299);
        CHECK(data_area.white > 500);

        // 跨日 + 新鲜（工单 40）：墙钟拨到北京 12-05 00:10、fetched = 北京 12-04
        // 23:50 → "12-04 23:50 更新"（含日期、无缓存前缀）——走查页面时区反推链路
        app.mocks().clock.SetUnixSeconds(1796400600);   // 北京 12-05 00:10
        stale.fetched_unix = 1796399400;                // 北京 12-04 23:50
        app.mocks().weather.SetNow(stale);
        PumpFrames(app, t, 40);
        CHECK(wx.status() == rlcd_ui::WeatherStatus::kLive);
        CHECK_EQ_str(wx.status_text().c_str(), "12-04 23:50 更新");
        app.mocks().clock.SetUnixSeconds(1796428800);   // 还原本节 08:00 锚点
    }

    // 13.4 缺字段边界：湿度/UV/风/日出日落全缺 → "--" 占位单行；长城市名在
    //      状态栏中区截断不溢出
    {
        rlcd_ui::WeatherNow bare;
        bare.city = "内蒙古自治区呼和浩特市赛罕区";  // 长城市名边界（中区截断不溢出）
        bare.text = "晴";
        bare.temp_c = 40.0f;      // 极热边界
        bare.feels_like_c = 40.0f;
        bare.valid = true;
        bare.icon_code = 100;
        bare.update_time = "07:55";
        app.mocks().weather.SetNow(bare);
        // 47 R3：pump 覆盖 ≥1 个 1Hz OnRedraw（SetCenterText 清缓存后由 Refresh
        // 回填 center_cache_；旧 §9 拆除后定时器相位变化，40 帧可能踩空）
        PumpFrames(app, t, 120);
        CHECK_EQ_str(wx.temp_text().c_str(), "40°");
        CHECK_EQ_str(wx.city_text().c_str(), "内蒙古自治区呼和浩特市赛罕区");
        CHECK_EQ_str(wx.chrome().center_text().c_str(),
                     "内蒙古自治区呼和浩特市赛罕区");  // 中区 LONG_CLIP 截断渲染
        // 工单 48 R2：缺字段指标格 "--" 占位（湿度/UV/风），日出日落空串隐藏
        CHECK_EQ_str(wx.metric_humidity().c_str(), "--");
        CHECK_EQ_str(wx.metric_uv().c_str(), "UV--");
        CHECK_EQ_str(wx.metric_wind().c_str(), "--");
        CHECK(wx.metric_sunrise().empty());
        CHECK(wx.metric_sunset().empty());
        PixelStats city_area = CountRegion(fb, 125, 4, 275, 20);  // 中区（白底黑字）
        CHECK(city_area.black > 40);  // 长名截断后仍有渲染
    }

    // 13.5 未配置引导页（无 Key 且无数据）：居中引导 + 数据控件隐藏（含反色实况行
    //      与折线图区，工单 44）
    {
        rlcd_ui::WeatherNow none;  // valid=false
        app.mocks().weather.SetNow(none);
        app.mocks().weather.SetConfigured(false);
        PumpFrames(app, t, 40);
        CHECK(wx.status() == rlcd_ui::WeatherStatus::kUnconfigured);
        CHECK(wx.guide_visible());
        CHECK(!wx.chart().visible());  // 引导态折线图隐藏
        PixelStats guide_title = CountRegion(fb, 100, 110, 300, 136);
        CHECK(guide_title.white > 40);  // "天气未配置"
        // 反色实况行隐藏（y24..83 回归黑底；chrome 白栏在 y0..23 不受影响）
        PixelStats now_block_area = CountRegion(fb, 0, 24, 399, 83);
        CHECK_EQ_int(now_block_area.white, 0);
        // 预报列图标区隐藏（避开居中引导文案的 x 范围取左缘窄条）
        PixelStats col0_icon = CountRegion(fb, 2, 123, 48, 171);
        CHECK_EQ_int(col0_icon.white, 0);
        // 恢复：配置回来 + 有数据 → 回数据模式
        app.mocks().weather.SetConfigured(true);
        rlcd_ui::WeatherNow back;
        back.city = "苏州";
        back.text = "阴";
        back.temp_c = 9.0f;
        back.feels_like_c = 7.0f;
        back.valid = true;
        back.icon_code = 104;
        app.mocks().weather.SetNow(back);
        PumpFrames(app, t, 40);
        CHECK(wx.status() == rlcd_ui::WeatherStatus::kLive);
        CHECK(!wx.guide_visible());
        CHECK(wx.now_icon() == rlcd_ui::WeatherIcon::kOvercast);
        CHECK(wx.chart().visible());  // 数据模式恢复 → 折线图重现（24h 数据仍在）
    }

    // 13.6 已配置无数据 = kNoData（获取中/暂不可用）；KEY 长按 = 手动刷新投递
    {
        rlcd_ui::WeatherNow none;
        app.mocks().weather.SetNow(none);
        app.mocks().weather.SetRefreshing(true);
        PumpFrames(app, t, 40);
        CHECK(wx.status() == rlcd_ui::WeatherStatus::kNoData);
        CHECK(wx.guide_visible());
        const int before = app.mocks().weather.refresh_count();
        LongPress(app, t, rlcd_ui::Key::kUser);  // KEY 长按 = 手动刷新（消费）
        CHECK_EQ_int(app.mocks().weather.refresh_count(), before + 1);
        app.mocks().weather.SetRefreshing(false);
        rlcd_ui::WeatherNow ok;
        ok.city = "苏州";
        ok.text = "多云";
        ok.temp_c = 12.0f;
        ok.feels_like_c = 10.0f;
        ok.valid = true;
        ok.icon_code = 101;
        ok.update_time = "08:00";
        app.mocks().weather.SetNow(ok);
        PumpFrames(app, t, 40);
        CHECK(wx.status() == rlcd_ui::WeatherStatus::kLive);
    }

    // 13.7 工单 44 ④：折线图边界态与降级（缺数据/全零降水/恒温/零下/极值/标记移动）
    {
        auto& chart = wx.chart();
        auto mk_hours = [](const float* temps, const int* pops, int n, int base_hour) {
            std::vector<rlcd_ui::WeatherHour> v;
            for (int i = 0; i < n; ++i) {
                rlcd_ui::WeatherHour h;
                h.hour = (base_hour + i) % 24;
                h.temp_c = temps[i];
                h.pop = pops ? pops[i] : 0;
                v.push_back(h);
            }
            return v;
        };

        // a) 缺 24h 数据 / 接口失败（缓存为空）→ 折线图区隐藏，其余四段照常
        app.mocks().weather.SetHourly({});
        PumpFrames(app, t, 40);
        CHECK(!chart.visible());
        CHECK_EQ_int(chart.point_count(), 0);
        rlcd_ui::WeatherNow ok = app.mocks().weather.GetNow();
        CHECK(ok.valid);  // 数据模式未受 24h 缺失影响

        // b) 恒温 + 全零降水：NiceScale(12,12) → [12,12] step1 → 折线走绘图区中线
        //    （y = 202 + 2 + 52/2 = 230，工单 48 R2 加高后）；柱全 0
        {
            float flat[24];
            for (int i = 0; i < 24; ++i) flat[i] = 12.0f;
            app.mocks().weather.SetHourly(mk_hours(flat, nullptr, 24, 0));
            PumpFrames(app, t, 40);
            CHECK(chart.visible());
            CHECK_EQ_int(chart.scale_min(), 12);
            CHECK_EQ_int(chart.scale_max(), 12);
            CHECK_EQ_int(chart.point_y(0), 230);
            CHECK_EQ_int(chart.point_y(23), 230);
            bool any_bar = false;
            for (int i = 0; i < 24; ++i) any_bar |= chart.bar_height(i) > 0;
            CHECK(!any_bar);
        }

        // c) 全零下：-9..-2 → NiceScale → [-10,-2] step2；-9° 点 y = 249（手算）
        {
            float cold[8] = {-9, -8, -7, -5, -4, -3, -2, -6};
            app.mocks().weather.SetHourly(mk_hours(cold, nullptr, 8, 0));
            PumpFrames(app, t, 40);
            CHECK_EQ_int(chart.point_count(), 8);
            CHECK_EQ_int(chart.scale_min(), -10);
            CHECK_EQ_int(chart.scale_max(), -2);
            CHECK_EQ_int(chart.point_y(0), 249);
            CHECK_EQ_int(chart.point_y(6), 204);  // -2° → 绘图区顶
        }

        // d) 极值跨度：-9..40 → NiceScale → [-10,40] step10
        {
            float extreme[4] = {-9, 40, 12, 25};
            app.mocks().weather.SetHourly(mk_hours(extreme, nullptr, 4, 0));
            PumpFrames(app, t, 40);
            CHECK_EQ_int(chart.scale_min(), -10);
            CHECK_EQ_int(chart.scale_max(), 40);
        }

        // e) 当前时刻标记随分钟 tick 移动（局部刷新：08:00 → 08:30 标记右移半槽）
        app.mocks().weather.SetHourly(default_hourly);
        PumpFrames(app, t, 40);
        CHECK_EQ_int(chart.marker_x(), 144);            // 08:00（本节锚点）
        app.mocks().clock.SetUnixSeconds(1796428800 + 1800);  // 北京 08:30
        PumpFrames(app, t, 40);
        CHECK_EQ_int(chart.marker_x(), 152);            // f=8.5 → 4+round(16*9)=148 → 绝对 152
        // 墙钟未同步 → 标记隐藏（-1），折线本体照常
        app.mocks().clock.SetTimeSynced(false);
        PumpFrames(app, t, 40);
        CHECK_EQ_int(chart.marker_x(), -1);
        CHECK(chart.visible());
        app.mocks().clock.SetTimeSynced(true);
        app.mocks().clock.SetUnixSeconds(1796428800);   // 还原 08:00 锚点
        PumpFrames(app, t, 40);
        CHECK_EQ_int(chart.marker_x(), 144);
    }

    // 可视化产物（人工走查用，非断言）
    {
        char wx_png[512];
        std::snprintf(wx_png, sizeof(wx_png), "%s\\rlcd_sim_weather_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(wx_png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("weather 快照已写出：%s\n", wx_png);
        }
    }
    app.mocks().clock.SetUnixSeconds(-1);  // 还原跟随宿主墙钟
    app.router().GoBack();
    PumpFrames(app, t, 3);

    // ---------- 14. 页面常驻内存预算（工单 23）：离页销毁 / 重进重建 / 状态策略 ----------
    // 确定性起点：还原时钟（月历/世界时钟断言用固定时刻）
    app.SetTimeScale(1.0f);
    app.mocks().clock.SetUnixSeconds(1796430600);  // 2026-12-05 08:30 CST（月历段同款）
    app.mocks().clock.SetTimeSynced(true);

    // 14.1 离页销毁：cap=1（kMaxResidentPages）——稳定态 ui_root 下至多一棵页面对象树，
    //      resident_count 同步收敛（destroy-before-build：切换峰值也不叠加两棵树）
    app.router().NavigateTo("calendar");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.calendar());
    CHECK_EQ_int(app.router().resident_count(), 1);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);

    // 月历状态策略：翻月 → 离开（销毁）→ 重进（重建）→ 视图复位今天所在月
    //（CalendarPage::OnEnter 既有契约"翻月残留视图不跨会话保留"，重建后依然成立）
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // 2026-12 → 2027-01
    PumpFrames(app, t, 3);
    CHECK_EQ_int(app.calendar().view_month(), 1);
    app.router().NavigateTo("hello");         // calendar 被驱逐销毁
    PumpFrames(app, t, 4);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    app.router().NavigateTo("calendar");      // 重建
    PumpFrames(app, t, 6);
    CHECK_EQ_int(app.calendar().view_year(), 2026);
    CHECK_EQ_int(app.calendar().view_month(), 12);
    // 重建后的网格渲染正确：今天格（12-05）反白、普通格（12-04）黑底白字
    //（档0 格高 41px：row0 = y40..80，工单 41 R2 两档几何）
    PixelStats today14 = CountRegion(fb, 5 * 57 + 3, 43, 6 * 57 - 4, 77);
    CHECK(today14.white > today14.black * 2);
    PixelStats plain14 = CountRegion(fb, 4 * 57 + 3, 43, 5 * 57 - 4, 77);
    CHECK(plain14.black > plain14.white * 2);
    CHECK(plain14.white > 20);

    // 14.2 worldclock 重建不空白："文本变化才写"渲染缓存必须随 Destroy 清空，
    //      否则重建后 SetLabel 全部跳过 → 城市行留白（本断言即抓该回归）。
    //      工单 45 R2：三城市列布局，行2（HH:MM+DST）= y183..202。
    app.router().NavigateTo("worldclock");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.worldclock());
    PixelStats wc_row1 = CountRegion(fb, 4, 186, 396, 201);  // 行2 时间文本区
    CHECK(wc_row1.white > 50);
    app.router().NavigateTo("settings");      // worldclock 被驱逐销毁
    PumpFrames(app, t, 4);
    app.router().NavigateTo("worldclock");    // 重建
    PumpFrames(app, t, 6);
    PixelStats wc_row2 = CountRegion(fb, 4, 186, 396, 201);
    CHECK(wc_row2.white > 50);
    CHECK_EQ_str(app.worldclock().time_text(0).c_str(), "08:30");  // 北京 08:30

    // 14.3 天气页（工单 12 合并适配）：销毁/重建后数据区照常渲染（降级状态机不卡死）
    app.router().NavigateTo("weather");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.weather());
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    app.router().NavigateTo("menu");          // weather 被驱逐销毁
    PumpFrames(app, t, 4);
    app.router().NavigateTo("weather");       // 重建
    PumpFrames(app, t, 8);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    PixelStats wx_rebuild = CountRegion(fb, 0, 0, 399, 299);
    CHECK(wx_rebuild.white > 500);            // 重建后页面有内容（不白屏）

    // 14.4 listdemo 逻辑状态跨重建保持：Destroy 只清视图，条目/选中位不随 Build 重置
    //     （演示数据初始化在构造函数——Build 可重入契约）
    app.router().NavigateTo("listdemo");
    PumpFrames(app, t, 4);
    const size_t items_before = app.listdemo().item_count();
    const int sel_before = app.listdemo().selected();
    app.router().NavigateTo("hello");         // listdemo 被驱逐销毁
    PumpFrames(app, t, 4);
    app.router().NavigateTo("listdemo");      // 重建
    PumpFrames(app, t, 4);
    CHECK_EQ_int(app.listdemo().item_count(), items_before);
    CHECK_EQ_int(app.listdemo().selected(), sel_before);
    PixelStats row14 = CountRegion(fb, 36, 45, 300, 65);  // row0 文本渲染非空
    CHECK(row14.white > 30);

    // 14.5 退出框架 → 全量销毁；模拟器宿主回调自动回菜单（重建路径），树不残留
    while (app.router().back_depth() > 0) {
        app.router().GoBack();
        PumpFrames(app, t, 3);
    }
    app.router().GoBack();                    // 空栈 → 退出框架 → EvictAllResident
    PumpFrames(app, t, 8);
    // 工单 43：退出框架的宿主回调自动回**主页**（根页面门面，真机 ui_host 同款）
    CHECK(app.router().current_page() == &app.home());
    CHECK_EQ_int(app.router().resident_count(), 1);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    PixelStats card14 = CountRegion(fb, 0, 0, 400, 136);  // 空闲大钟态时钟带（大字+日期+天气）
    CHECK(card14.white > 2000);

    // 14.6 多轮销毁重建循环：对象树数量恒定（无泄漏残留、无重复树、定时器随页回收）
    for (int i = 0; i < 3; ++i) {
        app.router().NavigateTo("calendar");
        PumpFrames(app, t, 3);
        CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
        app.router().NavigateTo("weather");
        PumpFrames(app, t, 3);
        CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
        app.router().NavigateTo("worldclock");
        PumpFrames(app, t, 3);
        CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
        app.router().NavigateTo("chat");
        PumpFrames(app, t, 3);
        CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    }
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 6);
    CHECK_EQ_int(app.router().resident_count(), 1);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);

    // 14.7 月历页视觉态跨重建 characterization（工单 25 瘦身重构护栏）：
    //      今天+有日程格（反白+描边）、纯日程格（白描边）、底部条 imminent 反白
    //      三种视觉态在 销毁→重建 前后必须逐像素一致（抓"格/条视觉态缓存未随
    //      Destroy 复位 → 重建后状态样式漏套"的回归）。
    //      时钟沿用 14 节起点 2026-12-05 08:30（12-05 09:00 晨会 = 30 分钟后 → 反白）。
    app.mocks().calendar.SetEvents({
        mk(2026, 12, 5, 9, 0, "晨会"),
        mk(2026, 12, 9, -1, -1, "评审全天"),
    });
    app.router().NavigateTo("calendar");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.calendar());
    // 断言函数：三种视觉态的像素特征（重建前后各跑一遍，逐像素等价）。
    //      日程条需先 KEY 双击展开（OnEnter 复位收起，工单 41 R2）；展开态网格
    //      为档1（格高 31px：row0 = y40..70，row1 = y71..101）。
    auto calendar_visual_states_ok = [&]() {
        DoublePress(app, t, rlcd_ui::Key::kUser);  // 展开日程条
        CHECK(calendar.bar_visible());
        // 今天+日程格（12-05 = row0 col5，档1）：整格反白（白底黑字，含黑色描边）
        PixelStats today_ev = CountRegion(fb, 5 * 57 + 3, 42, 6 * 57 - 4, 68);
        CHECK(today_ev.white > today_ev.black * 2);
        // 纯日程格（12-09 = row1 col2）：顶描边白（row1 顶 y71）
        CHECK_EQ_int(Px(fb, 2 * 57 + 28, 71), 255);
        // 无日程格（12-08 = row1 col1）：左缘内侧黑（无描边）
        CHECK_EQ_int(Px(fb, 58, 86), 0);
        // 日程条行0（晨会 imminent）：反白；行1（全天条目）：黑底
        PixelStats bar0 = CountRegion(fb, 10, 229, 390, 244);
        PixelStats bar1 = CountRegion(fb, 10, 249, 390, 264);
        CHECK(bar0.white > bar0.black * 2);
        CHECK(bar1.black > bar1.white * 2);
        DoublePress(app, t, rlcd_ui::Key::kUser);  // 收起还原（OnEnter 同态）
        CHECK(!calendar.bar_visible());
    };
    calendar_visual_states_ok();
    app.router().NavigateTo("hello");   // calendar 驱逐销毁
    PumpFrames(app, t, 4);
    app.router().NavigateTo("calendar");  // 重建
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.calendar());
    calendar_visual_states_ok();

    // ---------- 15. 录音机页（工单 16）：槽位点亮 / 列表渲染 / 删除节奏 / 回放状态 /
    //               录音视图（走时+电平条）/ 对话自动暂停 / 无卡拒录 / 10 分钟上限 ----------
    {
        auto mk_entry = [](const char* n, uint32_t dur, uint32_t size) {
            rlcd_ui::RecordingEntry e;
            e.name = n;
            e.duration_seconds = dur;
            e.size_bytes = size;
            return e;
        };
        app.mocks().recorder.SeedEntries({
            mk_entry("rec_0001.wav", 3, 44 + 96000),
            mk_entry("rec_0002.wav", 83, 44 + 2656000),
            mk_entry("rec_0003.wav", 600, 44 + 19200000),
        });

        // 15.1 菜单槽位自动点亮（注册表驱动契约，工单 05；条目数不因槽位命中增加）
        CHECK_EQ_int(menu.model().count(), 13);
        CHECK_EQ_str(menu.model().At(6).page_id.c_str(), "recorder");
        CHECK(menu.model().At(6).enabled);

        // 15.2 导航进入 + 列表视图渲染（动作行 + 3 文件行）
        app.router().NavigateTo("recorder");
        PumpFrames(app, t, 4);
        CHECK(app.router().current_page() == &app.recorder());
        auto& rec_page = app.recorder();
        auto& rec_src = app.mocks().recorder;
        CHECK(!rec_page.in_recording_view());
        CHECK_EQ_int(rec_page.entry_count(), 3);
        CHECK_EQ_int(rec_page.selected(), 0);
        // 标题行 + 行区白字像素（4 行文本渲染非空）
        PixelStats rec_title = CountRegion(fb, 20, 8, 200, 28);
        CHECK(rec_title.white > 30);
        PixelStats rec_rows = CountRegion(fb, 20, 32, 380, 128);
        CHECK(rec_rows.white > 200);
        // 动作行选中反白（row0 y=32..55：白多于黑）
        PixelStats rec_row0 = CountRegion(fb, 20, 32, 380, 55);
        CHECK(rec_row0.white > rec_row0.black);

        // 15.3 BOOT 短按=下一项：反白移到文件行 1
        ShortPress(app, t, rlcd_ui::Key::kBoot);
        CHECK_EQ_int(rec_page.selected(), 1);
        PixelStats rec_row0b = CountRegion(fb, 20, 32, 380, 55);
        CHECK(rec_row0b.black > rec_row0b.white);
        PixelStats rec_row1 = CountRegion(fb, 20, 56, 380, 79);
        CHECK(rec_row1.white > rec_row1.black);

        // 15.4 删除节奏（文件行）：KEY 长按进待删（行闪烁像素证据）→ 再长按真删
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 25);  // ~825ms > KEY 550ms 长按阈值
        bool rec_seen_inv = false, rec_seen_norm = false;
        for (int i = 0; i < 20; ++i) {
            PumpFrames(app, t, 2);  // ~66ms 采样步长（闪烁半周期 250ms）
            PixelStats r = CountRegion(fb, 20, 56, 380, 79);
            if (r.white > r.black) rec_seen_inv = true;
            else rec_seen_norm = true;
            if (rec_seen_inv && rec_seen_norm) break;
        }
        CHECK(rec_seen_inv);
        CHECK(rec_seen_norm);
        CHECK_EQ_int(rec_page.entry_count(), 3);  // 待删态尚未真删
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 3);
        LongPress(app, t, rlcd_ui::Key::kUser);   // 再长按 KEY = 确认真删
        CHECK_EQ_int(rec_page.entry_count(), 2);
        CHECK_EQ_int(rec_src.ListRecordings().size(), 2);
        CHECK(rec_src.ListRecordings()[0].name == "rec_0002.wav");

        // 15.5 BOOT 短按取消待删（统一节奏）：条目数不变
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 25);
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 3);
        ShortPress(app, t, rlcd_ui::Key::kBoot);  // 节奏消费 = 取消
        CHECK_EQ_int(rec_page.entry_count(), 2);

        // 15.6 KEY 双击=播放选中文件：状态行出现播放进度，再双击停止
        std::vector<uint8_t> frame_status(fb, fb + kPixels);
        auto key_double_click = [&]() {
            t += 10; app.PressDown(rlcd_ui::Key::kUser, t);
            t += 60; app.PressUp(rlcd_ui::Key::kUser, t);
            t += 100; app.PressDown(rlcd_ui::Key::kUser, t);
            PumpFrames(app, t, 3);   // 双击窗口内第二击按下即发
            t += 60; app.PressUp(rlcd_ui::Key::kUser, t);
            PumpFrames(app, t, 15);  // 窗口期满，无附加短按
        };
        key_double_click();
        CHECK(rec_src.GetSnapshot().state == rlcd_ui::RecorderState::kPlaying);
        CHECK_EQ_int(rec_src.GetSnapshot().track_index, 0);  // selected=1 → 文件下标 0
        CHECK_EQ_int(rec_src.GetSnapshot().total_ms, 83000);
        CHECK(!RegionEquals(frame_status, 10, 204, 390, 224));  // 状态行像素变化
        PumpFrames(app, t, 12);  // ~400ms 播放进度
        CHECK(rec_src.GetSnapshot().elapsed_ms > 0);
        key_double_click();
        CHECK(rec_src.GetSnapshot().state == rlcd_ui::RecorderState::kIdle);
        CHECK_EQ_int(rec_src.GetSnapshot().track_index, -1);

        // 15.7 动作行 KEY 长按=开始录音 → 切录音视图（走时大字 + REC 标 + 电平条）
        ShortPress(app, t, rlcd_ui::Key::kUser);  // 回动作行（selected 0）
        CHECK_EQ_int(rec_page.selected(), 0);
        LongPress(app, t, rlcd_ui::Key::kUser);
        CHECK(rec_page.in_recording_view());
        CHECK(rec_src.GetSnapshot().state == rlcd_ui::RecorderState::kRecording);
        PumpFrames(app, t, 3);
        // 走时大字区（alibaba_black_64，47 R4 回退 B5 后 ink y85..129）白字像素
        PixelStats rec_time = CountRegion(fb, 80, 84, 320, 148);
        CHECK(rec_time.white > 200);
        CHECK(rec_time.black > rec_time.white);  // 黑底为主

        // 15.8 电平条随注入电平伸缩（渲染级证据）：满格白填充 / 零格黑轨
        //（页内刷新定时器 250ms 周期，pump 需跨周期）
        rec_src.SetLevel(100);
        PumpFrames(app, t, 10);
        PixelStats bar_hi = CountRegion(fb, 43, 185, 357, 194);
        CHECK(bar_hi.white > bar_hi.black * 4);
        rec_src.SetLevel(0);
        PumpFrames(app, t, 10);
        PixelStats bar_lo = CountRegion(fb, 43, 185, 357, 194);
        CHECK(bar_lo.black > bar_lo.white * 4);

        // 15.9 录音走时随 Mock 时钟推进（拨钟即加速）
        const uint32_t elapsed_t0 = rec_src.GetSnapshot().elapsed_ms;
        t += 5000; app.Step(t);
        PumpFrames(app, t, 3);
        CHECK(rec_src.GetSnapshot().elapsed_ms >= elapsed_t0 + 4900);
        PumpFrames(app, t, 6);  // 排空拨钟产生的 1Hz 补偿 tick（防注入聆听态窗口内误触 redraw）

        // 15.10 对话自动暂停（工单 16 决策）：对话激活 → kPaused 冻结走时；
        //      结束 → 自动续录。用 SetState 注入而非 StartDemo；工单 43 起对话
        //      激活会经 ChatFlowPolicy 自动进主页（拨钟补偿 tick 可能落在注入
        //      窗口内），本段只验证暂停语义本身——暂断对话流，段末恢复。
        app.router().SetChatFlow(nullptr);
        app.mocks().chat.SetState(rlcd_ui::ChatState::kListening);
        app.Step(t += 33);   // 单帧：Step 内的暂停接线生效
        PumpFrames(app, t, 2);
        CHECK(rec_src.GetSnapshot().state == rlcd_ui::RecorderState::kPaused);
        const uint32_t frozen_ms = rec_src.GetSnapshot().elapsed_ms;
        app.mocks().chat.SetState(rlcd_ui::ChatState::kIdle);
        t += 3000; app.Step(t);   // 对话已 idle：拨钟 3s 结算恢复判定
        // 暂停期间零收录：3s 全在暂停窗内（SetChatPaused 切换时先结算再冻结）；
        // 恢复判定与冻结断言用同一次快照（Step 后首帧前零推进）
        auto snap_resumed = rec_src.GetSnapshot();
        CHECK(snap_resumed.state == rlcd_ui::RecorderState::kRecording);
        CHECK_EQ_int(snap_resumed.elapsed_ms, frozen_ms);
        PumpFrames(app, t, 2);
        app.router().SetChatFlow(&app.mocks().chat, rlcd_ui::HomePage::kPageId, true);

        // 15.11 KEY 长按=停止并保存 → 切回列表视图，新条目进列表（rec_0004）
        LongPress(app, t, rlcd_ui::Key::kUser);
        CHECK(!rec_page.in_recording_view());
        CHECK_EQ_int(rec_page.entry_count(), 3);
        CHECK(rec_src.ListRecordings().back().name == "rec_0004.wav");

        // 15.12 无 SD 卡降级：动作行 KEY 长按被拒（不切视图），状态行出现提示文案
        rec_src.SetSdAvailable(false);
        std::vector<uint8_t> frame_nosd(fb, fb + kPixels);
        LongPress(app, t, rlcd_ui::Key::kUser);
        CHECK(!rec_page.in_recording_view());
        CHECK(rec_src.GetSnapshot().message.find("SD") != std::string::npos);
        CHECK(!RegionEquals(frame_nosd, 10, 204, 390, 224));  // 状态行像素变化（拒录提示）
        PixelStats nosd_status = CountRegion(fb, 10, 204, 390, 224);
        CHECK(nosd_status.white > 50);
        rec_src.SetSdAvailable(true);

        // 15.13 10 分钟上限自动收尾（×60 加速）：到点保存并自动切回列表视图
        CHECK_EQ_int(rec_page.selected(), 0);
        LongPress(app, t, rlcd_ui::Key::kUser);   // 开始录音（rec_0005）
        CHECK(rec_page.in_recording_view());
        app.SetTimeScale(60.0f);
        PumpFrames(app, t, 310);                  // 310×33ms×60 ≈ 614s 仿真时间
        app.SetTimeScale(1.0f);
        CHECK(rec_src.GetSnapshot().state == rlcd_ui::RecorderState::kIdle);
        CHECK(!rec_page.in_recording_view());
        CHECK_EQ_int(rec_src.ListRecordings().back().duration_seconds, 600);
        CHECK(rec_src.ListRecordings().back().name == "rec_0005.wav");
        CHECK(rec_src.GetSnapshot().message.find("上限") != std::string::npos);

        // 15.14 驱逐重建（工单 23 常驻预算）：销毁→重建后列表/选中位保持，渲染非空
        const size_t entries_before_evict = rec_page.entry_count();
        app.router().NavigateTo("hello");         // recorder 被驱逐销毁
        PumpFrames(app, t, 4);
        app.router().NavigateTo("recorder");      // 重建
        PumpFrames(app, t, 4);
        CHECK(app.router().current_page() == &app.recorder());
        CHECK_EQ_int(app.recorder().entry_count(), entries_before_evict);
        CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
        PixelStats rec_rows2 = CountRegion(fb, 20, 32, 380, 152);
        CHECK(rec_rows2.white > 200);

        // 15.15 录音中驱逐重建（工单 37 缺陷 1）：录音视图可见性必须随重建恢复。
        // 缺陷签名：rec_view_ 逻辑位跨 Destroy 滞留 true，重建后 Build 的新控件树
        // 默认"列表可见/录音隐藏"，Refresh 差分判定（want != rec_view_）跳过可见性
        // 恢复 → 录音中重进只见空列表。像素证据：电平条白描边区域 (40,182)-(360,198)
        // 仅录音视图存在；列表视图该区全黑（行区最末 y≤176、状态行 y=204）。
        rec_src.StartRecording(nullptr);
        rec_src.SetLevel(0);
        PumpFrames(app, t, 10);              // 跨 250ms 页内定时器 → 切录音视图
        CHECK(rec_page.in_recording_view());
        PixelStats bar_pre = CountRegion(fb, 40, 182, 360, 198);
        CHECK(bar_pre.white > 300);          // 驱逐前描边在位 = 判据有效
        app.router().NavigateTo("hello");    // 录音中被驱逐销毁（LRU cap=1）
        PumpFrames(app, t, 4);
        app.router().NavigateTo("recorder"); // 重建 + OnEnter
        PumpFrames(app, t, 4);
        CHECK(app.router().current_page() == &app.recorder());
        CHECK(rec_page.in_recording_view());
        PixelStats bar_post = CountRegion(fb, 40, 182, 360, 198);
        CHECK(bar_post.white > 300);         // 修复前 RED：列表视图占屏，电平条区全黑
        rec_src.StopRecording();
        PumpFrames(app, t, 3);

        // 录音机可视化产物（人工走查用，非断言）：列表视图
        {
            char rec_png[512];
            std::snprintf(rec_png, sizeof(rec_png), "%s\\rlcd_sim_recorder_snapshot.png",
                          tmp ? tmp : ".");
            if (rlcd_sim::WritePngFile(rec_png, fb, SimApp::kWidth, SimApp::kHeight)) {
                std::printf("录音机快照已写出：%s\n", rec_png);
            }
        }
        // 录音视图快照（人工目视电平条/走时布局）：直调 source 启动后需跨
        // 250ms 页内定时器周期才会切换到录音视图
        rec_src.StartRecording(nullptr);
        rec_src.SetLevel(70);
        PumpFrames(app, t, 10);
        {
            char rec_png2[512];
            std::snprintf(rec_png2, sizeof(rec_png2), "%s\\rlcd_sim_recording_snapshot.png",
                          tmp ? tmp : ".");
            if (rlcd_sim::WritePngFile(rec_png2, fb, SimApp::kWidth, SimApp::kHeight)) {
                std::printf("录音视图快照已写出：%s\n", rec_png2);
            }
        }
        rec_src.StopRecording();
        PumpFrames(app, t, 3);
    }

    // ---------- 16. 图片浏览页（工单 17）：列表/查看/抖动稳定性/cover-contain/删除节奏/降级 ----------
    // 双击助手：窗口(400ms)内第二击按下即发 DoubleClick（key_state_machine 语义）
    auto DoublePress = [&app](uint32_t& tt, rlcd_ui::Key key) {
        tt += 10; app.PressDown(key, tt);
        tt += 60; app.PressUp(key, tt);    // → PendingShort
        tt += 50; app.PressDown(key, tt);  // 窗口内第二击 → DoubleClick
        tt += 60; app.PressUp(key, tt);    // → Idle（双击序列不补短按）
        PumpFrames(app, tt, 6);
    };
    const size_t kCanvasPx = static_cast<size_t>(SimApp::kWidth) * 244;  // canvas 区（244 行）
    // 工单 46：查看画布下移让位反色状态栏，canvas 现落在 fb 的 y24..267 行。
    const size_t kBarBytes = static_cast<size_t>(SimApp::kWidth) * 24;   // 跳过状态栏 24 行

    app.mocks().pics.Reset();
    app.mocks().pics.SetSdPresent(true);
    app.router().NavigateTo("pics");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.pics());

    // 15.1 列表视图：5 个 fixture（big/broken/lines/photo/tiny 升序）、标题/行区白字、
    //      常驻预算（仅 1 棵页面树）
    CHECK(!app.pics().viewer_active());
    CHECK_EQ_int(app.pics().item_count(), 5);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    PixelStats pics_title = CountRegion(fb, 30, 8, 220, 26);
    CHECK(pics_title.white > 30);
    PixelStats pics_row0 = CountRegion(fb, 36, 37, 300, 57);  // row0 = "> big.jpg" 反白
    CHECK(pics_row0.white > 100);
    {
        char png[512];
        const char* tmpd = std::getenv("TEMP");
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_pics_list_snapshot.png",
                      tmpd ? tmpd : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("pics 列表快照已写出：%s\n", png);
        }
    }

    // 15.2 选中 photo.jpg（index 3）→ KEY 双击打开查看视图：
    //      照片类自动判别 = Floyd；contain 左右留边全黑；解码计数 +1
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    CHECK_EQ_int(app.pics().current_index(), 3);
    const int dec_before = app.mocks().pics.decode_count();
    DoublePress(t, rlcd_ui::Key::kUser);
    CHECK(app.pics().viewer_active());
    CHECK_EQ_int(app.pics().current_index(), 3);
    CHECK_EQ_int(app.mocks().pics.decode_count(), dec_before + 1);
    CHECK(app.pics().dither_effective() == rlcd_ui::PicDither::kFloyd);  // 照片→Floyd
    CHECK(app.pics().viewer_error().empty());
    PixelStats photo_cv = CountRegion(fb, 0, 24, 399, 267);
    CHECK(photo_cv.white > 5000);   // 照片抖动：黑白共存
    CHECK(photo_cv.black > 5000);
    // contain 几何：640×480 → dst 325×244 @ x=37 → 左带 [0,36] 纯黑留边
    PixelStats letterbox = CountRegion(fb, 0, 24, 36, 267);
    CHECK_EQ_int(letterbox.white, 0);
    const std::vector<uint8_t> shot_photo(fb + kBarBytes, fb + kBarBytes + kCanvasPx);  // 基准帧（字节级）
    {
        char png[512];
        const char* tmpd = std::getenv("TEMP");
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_pics_snapshot.png",
                      tmpd ? tmpd : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("pics 查看快照已写出：%s\n", png);
        }
    }

    // 15.3 抖动稳定性①（缓存命中）：BOOT 长按回列表 → KEY 双击重进 →
    //      同图同参数逐字节一致，且零重解码
    LongPress(app, t, rlcd_ui::Key::kBoot);
    CHECK(!app.pics().viewer_active());
    DoublePress(t, rlcd_ui::Key::kUser);
    CHECK(app.pics().viewer_active());
    CHECK_EQ_int(app.mocks().pics.decode_count(), dec_before + 1);  // 缓存命中，未再解码
    CHECK(std::vector<uint8_t>(fb + kBarBytes, fb + kBarBytes + kCanvasPx) == shot_photo);

    // 15.4 抖动稳定性②（驱逐重建 + 重解码）：navigate hello（pics Destroy 释放
    //      canvas/解码缓存）→ navigate pics（重建 + OnEnter 重解码渲染）→ 仍逐字节一致
    app.router().NavigateTo("hello");
    PumpFrames(app, t, 4);
    app.router().NavigateTo("pics");
    PumpFrames(app, t, 8);
    CHECK(app.pics().viewer_active());  // 查看态是逻辑状态，跨重建保持
    CHECK_EQ_int(app.mocks().pics.decode_count(), dec_before + 2);  // 重解码一次
    CHECK(std::vector<uint8_t>(fb + kBarBytes, fb + kBarBytes + kCanvasPx) == shot_photo);

    // 15.5 cover/contain 切换（KEY 长按）：cover 满幅（左带出现内容）且与
    //      contain 帧字节级不同；切回 contain 精确还原基准帧（缓存命中零重解码）
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(app.pics().fit() == rlcd_ui::PicFit::kCover);
    CHECK_EQ_int(app.mocks().pics.decode_count(), dec_before + 2);
    const std::vector<uint8_t> shot_cover(fb + kBarBytes, fb + kBarBytes + kCanvasPx);
    CHECK(shot_cover != shot_photo);
    PixelStats cover_left = CountRegion(fb, 0, 24, 36, 267);
    CHECK(cover_left.white > 0);    // 左带被图像内容覆盖（照片左缘有中间调）
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(app.pics().fit() == rlcd_ui::PicFit::kContain);
    CHECK(std::vector<uint8_t>(fb + kBarBytes, fb + kBarBytes + kCanvasPx) == shot_photo);

    // 15.6 抖动模式循环（KEY 双击：自动→Floyd→Bayer→自动）：
    //      photo 的 auto 解析即 Floyd → 第一跳字节不变；Bayer 帧不同；回 auto 还原
    DoublePress(t, rlcd_ui::Key::kUser);
    CHECK(app.pics().dither_pref() == rlcd_ui::PicDither::kFloyd);
    CHECK(std::vector<uint8_t>(fb + kBarBytes, fb + kBarBytes + kCanvasPx) == shot_photo);
    DoublePress(t, rlcd_ui::Key::kUser);
    CHECK(app.pics().dither_pref() == rlcd_ui::PicDither::kBayer);
    const std::vector<uint8_t> shot_bayer(fb + kBarBytes, fb + kBarBytes + kCanvasPx);
    CHECK(shot_bayer != shot_photo);
    PixelStats bayer_cv = CountRegion(fb, 0, 24, 399, 267);
    CHECK(bayer_cv.white > 5000);
    CHECK(bayer_cv.black > 5000);
    DoublePress(t, rlcd_ui::Key::kUser);
    CHECK(app.pics().dither_pref() == rlcd_ui::PicDither::kAuto);
    CHECK(std::vector<uint8_t>(fb + kBarBytes, fb + kBarBytes + kCanvasPx) == shot_photo);

    // 15.7 线稿类自动判别 = Bayer（lines.jpg，index 2；查看页 KEY 短按 = 上一张）
    ShortPress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(app.pics().current_index(), 2);
    CHECK(app.pics().viewer_error().empty());
    CHECK(app.pics().dither_effective() == rlcd_ui::PicDither::kBayer);  // 线稿→Bayer
    PixelStats lines_cv = CountRegion(fb, 0, 24, 399, 267);
    CHECK(lines_cv.white > 5000);   // 白底黑线：白占多数但黑白共存
    CHECK(lines_cv.black > 500);

    // 15.8 损坏文件优雅报错（broken.jpg，index 1）：错误态 + canvas 全黑 +
    //      错误文案白字，不崩溃；BOOT 短按可继续切换
    ShortPress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(app.pics().current_index(), 1);
    CHECK(!app.pics().viewer_error().empty());
    PixelStats err_text = CountRegion(fb, 20, 110, 380, 174);
    CHECK(err_text.white > 50);   // "无法显示 + 原因" 白字
    PixelStats broken_cv = CountRegion(fb, 0, 24, 399, 267);
    // canvas 全黑：画布区白像素只可能来自错误文案标签
    CHECK_EQ_int(broken_cv.white, err_text.white);
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // → index 2 lines.jpg 恢复显示
    CHECK_EQ_int(app.pics().current_index(), 2);
    CHECK(app.pics().viewer_error().empty());

    // 15.9 极小图（tiny.jpg 24×24，index 4）：contain 不放大原尺寸居中
    //      （画布几乎全黑，仅中心 24×24 有内容）；cover 最近邻放大铺满
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // 2 → 3
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // 3 → 4
    CHECK_EQ_int(app.pics().current_index(), 4);
    PixelStats tiny_cv = CountRegion(fb, 0, 24, 399, 267);
    CHECK(tiny_cv.white <= 24 * 24);   // 白像素不超过原尺寸棋盘白格
    CHECK(tiny_cv.white > 0);
    PixelStats tiny_outside = CountRegion(fb, 0, 24, 180, 267);  // 居中位 (188,134) 之外
    CHECK_EQ_int(tiny_outside.white, 0);
    LongPress(app, t, rlcd_ui::Key::kUser);  // → cover：放大铺满（棋盘 ≈50% 白）
    CHECK(app.pics().fit() == rlcd_ui::PicFit::kCover);
    PixelStats tiny_cover = CountRegion(fb, 0, 24, 399, 267);
    CHECK(tiny_cover.white > 20000);
    LongPress(app, t, rlcd_ui::Key::kUser);  // 还原 contain（后续段几何复位）
    CHECK(app.pics().fit() == rlcd_ui::PicFit::kContain);

    // 15.10 大图（big.jpg 1600×1200，index 0）：共享缩放管线降采样渲染正常
    LongPress(app, t, rlcd_ui::Key::kBoot);  // 回列表（选中位保持 tiny=4）
    CHECK(!app.pics().viewer_active());
    CHECK_EQ_int(app.pics().current_index(), 4);
    ShortPress(app, t, rlcd_ui::Key::kBoot);  // 环绕 → 0（big.jpg）
    CHECK_EQ_int(app.pics().current_index(), 0);
    DoublePress(t, rlcd_ui::Key::kUser);
    CHECK(app.pics().viewer_active());
    CHECK(app.pics().viewer_error().empty());
    CHECK(app.pics().dither_effective() == rlcd_ui::PicDither::kFloyd);  // 大图渐变=照片类
    PixelStats big_cv = CountRegion(fb, 0, 24, 399, 267);
    CHECK(big_cv.white > 5000);
    CHECK(big_cv.black > 5000);

    // 15.11 删除节奏（列表视图）：KEY 长按进待删（行闪烁像素翻转）→
    //       再长按真删（fixture 5→4，Mock 计数 +1）
    LongPress(app, t, rlcd_ui::Key::kBoot);  // 回列表
    CHECK(!app.pics().viewer_active());
    const std::vector<uint8_t> row_before(fb + kBarBytes, fb + kBarBytes + kCanvasPx);
    LongPress(app, t, rlcd_ui::Key::kUser);  // 进待删（选中行闪烁启动）
    // 工单 43 R2：待删提示移行内→底部提示行，行内首帧可能零变化；闪烁相位
    // 翻转（选中行反白释放）在数个半周期内必可观测
    bool seen_diff = false;
    for (int i = 0; i < 12 && !seen_diff; ++i) {
        PumpFrames(app, t, 2);
        if (std::vector<uint8_t>(fb + kBarBytes, fb + kBarBytes + kCanvasPx) != row_before) {
            seen_diff = true;
        }
    }
    CHECK(seen_diff);
    const std::vector<uint8_t> pend_a(fb + kBarBytes, fb + kBarBytes + kCanvasPx);
    PumpFrames(app, t, 10);                  // ~330ms > 250ms 半周期 → 闪烁相位翻转
    CHECK(std::vector<uint8_t>(fb + kBarBytes, fb + kBarBytes + kCanvasPx) != pend_a);
    LongPress(app, t, rlcd_ui::Key::kUser);  // 确认 → 真删 big.jpg
    CHECK_EQ_int(app.pics().item_count(), 4);
    CHECK_EQ_int(app.mocks().pics.file_count(), 4);
    CHECK_EQ_int(app.mocks().pics.remove_count(), 1);

    // 15.12 无卡降级：拔卡重进 → 空列表 + "未检测到 SD 卡"状态行，查看不可达
    app.mocks().pics.SetSdPresent(false);
    app.router().NavigateTo("hello");
    PumpFrames(app, t, 4);
    app.router().NavigateTo("pics");
    PumpFrames(app, t, 6);
    CHECK_EQ_int(app.pics().item_count(), 0);
    CHECK(app.pics().list_status().find("SD") != std::string::npos);
    DoublePress(t, rlcd_ui::Key::kUser);     // 空列表 KEY 双击 → 不开查看
    CHECK(!app.pics().viewer_active());
    PixelStats status_row = CountRegion(fb, 10, 234, 390, 252);
    CHECK(status_row.white > 30);            // 状态行白字（降级提示可见）
    app.mocks().pics.SetSdPresent(true);
    app.mocks().pics.Reset();

    // 15.13 全局不变量：全程阈值管线后帧缓冲只有 0/255
    PixelStats pics_all = Count(fb, kPixels);
    CHECK_EQ_int(pics_all.other, 0);
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 6);
    // ---------- 17. 音乐 App（工单 15）：双源三视图 / 列表删除节奏 / 播放状态机 / 推流歌词 ----------
    app.router().NavigateTo("music");
    PumpFrames(app, t, 6);
    CHECK(app.router().current_page() == &app.music());
    auto& music = app.music();
    auto& mus_src = app.mocks().music;
    auto& mus_feed = app.mocks().music_feed;
    using MusicView = rlcd_ui::MusicPage::View;

    // 17.1 槽位点亮（注册即点亮，工单 05 契约）+ 默认列表视图（Mock 6 首）
    {
        bool slot_enabled = false;
        for (size_t i = 0; i < app.menu().model().count(); ++i) {
            const auto& e = app.menu().model().At(i);
            if (e.page_id == "music") slot_enabled = e.enabled;
        }
        CHECK(slot_enabled);
    }
    CHECK(music.view() == MusicView::kList);
    CHECK_EQ_int(music.track_count(), 6);
    CHECK_EQ_int(music.selected(), 0);
    // 列表渲染：row0 选中反白（y=34..60），row1 黑底白字
    PixelStats mrow0 = CountRegion(fb, 14, 37, 386, 57);
    CHECK(mrow0.white > mrow0.black * 3);
    PixelStats mrow1 = CountRegion(fb, 14, 65, 386, 85);
    CHECK(mrow1.black > mrow1.white * 3);
    CHECK(mrow1.white > 50);  // 行文本可见
    // 状态行（模式/计数）+ 键位提示行有白字
    PixelStats mstatus = CountRegion(fb, 10, 210, 390, 228);
    CHECK(mstatus.white > 50);
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_music_list_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("music 列表快照已写出：%s\n", png);
        }
    }

    // 17.2 列表导航：BOOT 短按=下一项（反白行下移）；KEY 短按=上一项（回绕到行5）
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    CHECK_EQ_int(music.selected(), 1);
    PixelStats mrow1sel = CountRegion(fb, 14, 65, 386, 85);
    CHECK(mrow1sel.white > mrow1sel.black * 3);
    ShortPress(app, t, rlcd_ui::Key::kUser);
    ShortPress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(music.selected(), 5);  // 0-1 回绕到末行（6 首）

    // 17.3 KEY 双击 = 播放选中曲 → 播放视图（曲名/进度/状态渲染）
    {
        const int plays = mus_src.play_count();
        t += 10; app.PressDown(rlcd_ui::Key::kUser, t);
        t += 60; app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 4);   // ~130ms：仍在双击窗口
        t += 100;
        app.PressDown(rlcd_ui::Key::kUser, t);  // 第二击按下：双击立即成立
        PumpFrames(app, t, 2);
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 6);
        CHECK_EQ_int(mus_src.play_count(), plays + 1);
    }
    CHECK(music.view() == MusicView::kLocal);
    CHECK(mus_src.GetSnapshot().state == rlcd_ui::LocalMusicState::kPlaying);
    CHECK_EQ_int(mus_src.GetSnapshot().track_index, 5);
    // 播放视图渲染：曲名行 + 48px 已播时长 + 状态行都有白像素
    PixelStats mname = CountRegion(fb, 12, 44, 388, 66);
    CHECK(mname.white > 50);
    PixelStats mpos = CountRegion(fb, 56, 76, 240, 124);
    CHECK(mpos.white > 100);
    PixelStats mstate = CountRegion(fb, 10, 168, 390, 188);
    CHECK(mstate.white > 50);
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_music_local_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("music 播放快照已写出：%s\n", png);
        }
    }

    // 17.4 走时与进度：拨钟 30s → position 前进（Mock 时钟驱动，浏览器可加速走查）
    t += 30000; app.Step(t);
    PumpFrames(app, t, 3);
    CHECK(mus_src.GetSnapshot().position_ms >= 29000);
    // BOOT 短按 = 暂停：position 冻结；再按恢复
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    CHECK(mus_src.GetSnapshot().state == rlcd_ui::LocalMusicState::kPaused);
    const uint32_t paused_pos = mus_src.GetSnapshot().position_ms;
    t += 5000; app.Step(t);
    PumpFrames(app, t, 3);
    CHECK_EQ_int(mus_src.GetSnapshot().position_ms, paused_pos);
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    CHECK(mus_src.GetSnapshot().state == rlcd_ui::LocalMusicState::kPlaying);
    // KEY 短按 = 下一曲（回绕：5 → 0，position 归零重新走时）
    ShortPress(app, t, rlcd_ui::Key::kUser);
    CHECK_EQ_int(mus_src.GetSnapshot().track_index, 0);
    CHECK(mus_src.GetSnapshot().position_ms < 5000);
    // KEY 双击 = 模式循环（缺省 loop → once），NVS 契约 ns="music" key="mode" 持久化
    t += 10; app.PressDown(rlcd_ui::Key::kUser, t);
    t += 60; app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 4);
    t += 100;
    app.PressDown(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 2);
    app.PressUp(rlcd_ui::Key::kUser, t);
    PumpFrames(app, t, 6);
    CHECK(mus_src.GetMode() == rlcd_ui::MusicPlayMode::kOnce);
    CHECK_EQ_str(app.mocks().settings.GetString("music", "mode", "").c_str(), "once");

    // 17.5 让路（spec 用户故事 32）：对话开始 → 自动暂停画面（状态行像素变化），
    //      position 冻结；对话结束 → 自动恢复走时
    std::vector<uint8_t> frame_before_yield(fb, fb + kPixels);
    mus_src.SetYielded(true);
    PumpFrames(app, t, 4);  // >250ms tick：状态行改"会话中 · 自动暂停"
    CHECK(mus_src.GetSnapshot().yielded);
    {
        // 状态行区域像素变化（渲染级证据）
        bool changed = false;
        for (int y = 168; y <= 188 && !changed; ++y) {
            for (int x = 10; x <= 390; ++x) {
                if (frame_before_yield[static_cast<size_t>(y) * SimApp::kWidth + x] !=
                    Px(fb, x, y)) {
                    changed = true;
                    break;
                }
            }
        }
        CHECK(changed);
    }
    const uint32_t yield_pos = mus_src.GetSnapshot().position_ms;
    t += 8000; app.Step(t);
    PumpFrames(app, t, 3);
    CHECK_EQ_int(mus_src.GetSnapshot().position_ms, yield_pos);  // 让路期间冻结
    mus_src.SetYielded(false);
    t += 3000; app.Step(t);
    PumpFrames(app, t, 3);
    CHECK(mus_src.GetSnapshot().position_ms > yield_pos);        // 自动恢复

    // 17.6 KEY 长按 = 回列表（播放继续，后台出声；列表行有 ♪ 播放标记）
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(music.view() == MusicView::kList);
    CHECK(mus_src.GetSnapshot().state == rlcd_ui::LocalMusicState::kPlaying);
    PixelStats play_row = CountRegion(fb, 14, 37, 386, 57);  // row0 = 播放中曲目
    CHECK(play_row.white > 100);

    // 17.7 删除节奏接入（spec 用户故事 36 统一节奏）：
    //      KEY 长按进待删（行闪烁）→ 再长按真删 → 计数减一
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(music.delete_pending());
    CHECK_EQ_int(music.track_count(), 6);  // 待删未删
    // 行闪烁（渲染级证据）：待删期间选中行在"反白/正常"两态间都被观测到
    bool m_seen_invert = false, m_seen_normal = false;
    for (int i = 0; i < 20; ++i) {
        PumpFrames(app, t, 2);  // ~66ms 采样步长（闪烁半周期 250ms）
        PixelStats row = CountRegion(fb, 14, 37, 386, 57);
        if (row.white > row.black) m_seen_invert = true;
        else m_seen_normal = true;
        if (m_seen_invert && m_seen_normal) break;
    }
    CHECK(m_seen_invert);
    CHECK(m_seen_normal);
    const int deletes = mus_src.delete_count();
    LongPress(app, t, rlcd_ui::Key::kUser);  // 再长按 = 确认真删
    CHECK_EQ_int(mus_src.delete_count(), deletes + 1);
    CHECK(!music.delete_pending());
    // 删的是正在播放曲目（row0）→ 引擎停止 → 播放视图回落列表已满足；列表剩 5 首
    PumpFrames(app, t, 4);
    app.router().NavigateTo("menu");   // 重进触发 ListTracks 重扫（页面曲目缓存同步）
    PumpFrames(app, t, 3);
    app.router().NavigateTo("music");
    PumpFrames(app, t, 6);
    CHECK_EQ_int(music.track_count(), 5);
    // 待删取消路径：进待删 → BOOT 短按取消（条目不减）
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(music.delete_pending());
    ShortPress(app, t, rlcd_ui::Key::kBoot);
    CHECK(!music.delete_pending());
    CHECK_EQ_int(music.track_count(), 5);

    // 17.8 空态（无卡降级）：SetSdReady(false) 重进 → 引导文案渲染、不崩溃
    mus_src.SetSdReady(false);
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 3);
    app.router().NavigateTo("music");
    PumpFrames(app, t, 6);
    CHECK(music.view() == MusicView::kList);
    CHECK_EQ_int(music.track_count(), 0);
    // 空态引导三行（y=84..172 居中区域）有白字；列表行区无残留
    PixelStats empty_area = CountRegion(fb, 20, 80, 380, 176);
    CHECK(empty_area.white > 200);
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_music_empty_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("music 空态快照已写出：%s\n", png);
        }
    }
    // 空列表删除节奏闸门：KEY 长按被 can_enter 拒绝（不进待删）
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(!music.delete_pending());
    // 恢复 SD（对位设置页"SD 卡重挂载"成功后重进）
    mus_src.SetSdReady(true);
    app.router().NavigateTo("menu");
    PumpFrames(app, t, 3);
    app.router().NavigateTo("music");
    PumpFrames(app, t, 6);
    CHECK_EQ_int(music.track_count(), 6);  // Mock 恢复默认列表

    // 17.9 AI 推流（spec 用户故事 31）："放首歌" → 自动切歌词视图（边沿触发）
    CHECK_EQ_int(mus_feed.demo_start_count(), 0);
    mus_feed.StartStreamDemo();       // 对位 PlayMusicFromUrl（sim 面板同款入口）
    PumpFrames(app, t, 8);            // >250ms tick：边沿检测 → 自动切推流视图
    CHECK(mus_feed.GetStream().active);
    CHECK(music.view() == MusicView::kStream);
    // 歌词视图渲染：歌名/歌手行 + 当前句反白条（y=122..151 白底为主）
    PixelStats st_title = CountRegion(fb, 12, 36, 388, 58);
    CHECK(st_title.white > 50);
    PixelStats st_artist = CountRegion(fb, 12, 60, 388, 82);
    CHECK(st_artist.white > 50);
    PixelStats st_cur = CountRegion(fb, 0, 122, 399, 151);
    CHECK(st_cur.white > st_cur.black * 3);  // 反白条（白底黑字）
    CHECK(st_cur.black > 50);                // 当前句歌词墨迹
    {
        char png[512];
        std::snprintf(png, sizeof(png), "%s\\rlcd_sim_music_stream_snapshot.png",
                      tmp ? tmp : ".");
        if (rlcd_sim::WritePngFile(png, fb, SimApp::kWidth, SimApp::kHeight)) {
            std::printf("music 推流歌词快照已写出：%s\n", png);
        }
    }
    // 歌词滚动：拨钟 9s（跨过 8s 脚本段）→ 当前句反白条内容变化（渲染级证据）
    std::vector<uint8_t> frame_lyric(fb, fb + kPixels);
    t += 9000; app.Step(t);
    PumpFrames(app, t, 4);
    {
        bool changed = false;
        for (int y = 96; y <= 180 && !changed; ++y) {
            for (int x = 0; x <= 399; ++x) {
                if (frame_lyric[static_cast<size_t>(y) * SimApp::kWidth + x] !=
                    Px(fb, x, y)) {
                    changed = true;
                    break;
                }
            }
        }
        CHECK(changed);
    }
    CHECK(mus_feed.GetStream().position_ms >= 9000);  // 进度同步增长
    // KEY 长按 = 切本地列表（推流播放继续；边沿语义不被轮询拉回）
    LongPress(app, t, rlcd_ui::Key::kUser);
    CHECK(music.view() == MusicView::kList);
    CHECK(mus_feed.GetStream().active);
    PumpFrames(app, t, 8);  // 再轮询几轮：仍停留列表（无 active 边沿不回弹）
    CHECK(music.view() == MusicView::kList);

    // 17.10 推流自然结束（40s 脚本走完）：active=false + on_ended 接线 GoBack
    //      （对位真机 application.cc 播放完成 → SwitchToWeatherPage 离开音乐页）
    t += 32000; app.Step(t);   // 累计 ~41s > 40s 脚本时长
    PumpFrames(app, t, 6);
    CHECK(!mus_feed.GetStream().active);
    CHECK(!mus_feed.demo_running());
    CHECK(app.router().current_page() != &app.music());  // 已退页（回拉起前页面）

    // 17.11 手动注入错误文案（播放失败路径）：单行歌词只落当前句（SplitLyric 语义）
    app.router().NavigateTo("music");
    PumpFrames(app, t, 4);
    mus_feed.SetStream(true, "夜曲", "周杰伦");
    mus_feed.SetLyric("播放失败：链接无效或网络异常");
    mus_feed.SetProgress(0, 1);
    PumpFrames(app, t, 6);
    CHECK(music.view() == MusicView::kStream);  // inactive→active 边沿自动切入
    PixelStats err_band = CountRegion(fb, 0, 122, 399, 151);
    CHECK(err_band.white > err_band.black * 3);  // 反白条仍在（错误文案呈现面）
    CHECK(err_band.black > 50);                  // 错误文案墨迹
    mus_feed.Clear();
    PumpFrames(app, t, 6);
    CHECK(music.view() != MusicView::kStream);   // active→inactive 边沿回落本地视图

    // 17.12 工单 23 常驻预算：音乐页销毁/重建后状态机不丢（引擎在 source 侧）、
    //      对象树恒 1 棵；播放中重进 → 仲裁回播放视图
    mus_src.SetMode(rlcd_ui::MusicPlayMode::kLoop);
    mus_src.PlayAt(2);
    PumpFrames(app, t, 4);
    app.router().NavigateTo("menu");   // music 被驱逐销毁
    PumpFrames(app, t, 4);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    app.router().NavigateTo("music");  // 重建
    PumpFrames(app, t, 6);
    CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);
    CHECK(music.view() == MusicView::kLocal);  // 播放中 → 仲裁回播放视图
    CHECK_EQ_int(mus_src.GetSnapshot().track_index, 2);
    PixelStats rebuild_pos = CountRegion(fb, 56, 76, 240, 124);
    CHECK(rebuild_pos.white > 100);  // 重建后 48px 时长有墨迹（渲染缓存清空护栏）
    mus_src.Stop();

    // ========== 18. PageChrome 组件（工单 46）：反色状态栏三区 + 全态注入 + 提示行 ==========
    // 以天气页为载体验证反色栏渲染 + Mock 状态注入（无 WiFi / 弱信号 / 低电 /
    // 充电中）+ 整条隐藏（工单 43）+ 自定义中区（工单 41/44：月历月 / 天气城市）。
    // 默认中区 kEnv（温湿度）自工单 44 起在天气页不可达（中区=城市），改用
    // 独立 PageChrome 实例做组件级验证（18.4）。
    app.mocks().battery.Set(88, false);
    app.mocks().env.Set(24.5f, 60.0f);
    app.mocks().system.SetWifiLevel(rlcd_ui::WifiLevel::kGood);
    app.mocks().clock.SetUnixSeconds(1782907200);
    app.mocks().clock.SetTimeSynced(true);
    app.router().NavigateTo("weather");
    PumpFrames(app, t, 40);  // >1s：1Hz 刷新 + 电量 10s 缓存采样
    CHECK(app.router().current_page() == &app.weather());
    auto& wchrome = app.weather().chrome();

    // 18.1 反色栏：y0..23 白底为主（与主菜单黑底状态栏配色反转）+ 三区黑墨迹；
    //      工单 44：天气页中区=城市（kCustom；§13 注入后 now.city=苏州）
    PixelStats cbar = CountRegion(fb, 0, 0, 399, 23);
    CHECK(cbar.white > cbar.black * 5);   // 白底
    CHECK(cbar.black > 100);              // 三区文字/图标墨迹
    CHECK_EQ_int(static_cast<int>(wchrome.left_text().size()), 12);  // "HH:MM Wday DD"
    CHECK_EQ_str(wchrome.center_text().c_str(), "苏州");             // 中区=城市
    PixelStats c_wx_mid = CountRegion(fb, 125, 4, 275, 20);
    CHECK(c_wx_mid.black > 20);           // 城市黑字墨迹（白底中区）
    CHECK_EQ_int(wchrome.battery_percent(), 88);
    CHECK(!wchrome.charging());
    PixelStats chint = CountRegion(fb, 0, 289, 399, 299);
    CHECK(chint.white > 50);              // 5×7 提示行（白字黑底）

    // 18.2 WiFi 三态图标切换（off/low/good 墨迹互异；x298..322 图标区）
    const PixelStats c_wifi_good = CountRegion(fb, 298, 0, 321, 23);
    app.mocks().system.SetWifiLevel(rlcd_ui::WifiLevel::kOff);
    PumpFrames(app, t, 40);
    const PixelStats c_wifi_off = CountRegion(fb, 298, 0, 321, 23);
    CHECK(c_wifi_off.black != c_wifi_good.black);
    CHECK_EQ_int(wchrome.wifi_level(), 0);
    app.mocks().system.SetWifiLevel(rlcd_ui::WifiLevel::kLow);
    PumpFrames(app, t, 40);
    const PixelStats c_wifi_low = CountRegion(fb, 298, 0, 321, 23);
    CHECK(c_wifi_low.black != c_wifi_good.black);
    CHECK(c_wifi_low.black != c_wifi_off.black);
    CHECK_EQ_int(wchrome.wifi_level(), 1);
    app.mocks().system.SetWifiLevel(rlcd_ui::WifiLevel::kGood);
    PumpFrames(app, t, 40);
    CHECK_EQ_int(wchrome.wifi_level(), 2);

    // 18.3 充电态/低电：电池图标随档位/充电换图（x322..345 图标区）；电量 10s 缓存重采
    app.mocks().battery.Set(50, true);
    PumpFrames(app, t, 320);  // >10s：电量缓存重采样
    CHECK(wchrome.charging());
    CHECK_EQ_int(wchrome.battery_percent(), 50);
    const PixelStats c_batt_charge = CountRegion(fb, 322, 0, 345, 23);
    app.mocks().battery.Set(10, false);  // 低电
    PumpFrames(app, t, 320);
    CHECK(!wchrome.charging());
    CHECK_EQ_int(wchrome.battery_percent(), 10);
    const PixelStats c_batt_low = CountRegion(fb, 322, 0, 345, 23);
    CHECK(c_batt_low.black != c_batt_charge.black);  // 充电图标 ≠ 低电图标

    // 18.4 默认中区 kEnv（温湿度）组件级验证：独立 PageChrome 实例（挂 Mock 服务，
    //      屏幕活动层临时根，测完即删）。整数拼一位小数（负温/高湿极值跟随）。
    {
        rlcd_ui::AppContext cctx;
        cctx.clock = &app.mocks().clock;
        cctx.battery = &app.mocks().battery;
        cctx.env = &app.mocks().env;
        cctx.system = &app.mocks().system;
        lv_obj_t* scratch = lv_obj_create(lv_screen_active());
        lv_obj_set_size(scratch, 400, 24);
        lv_obj_set_pos(scratch, 0, 0);
        rlcd_ui::PageChrome env_chrome(cctx);
        env_chrome.Build(scratch, "env center probe");
        CHECK_EQ_str(env_chrome.center_text().c_str(), "24.5C 60%");
        app.mocks().env.Set(-20.0f, 5.0f);
        env_chrome.Refresh();
        CHECK_EQ_str(env_chrome.center_text().c_str(), "-20.0C 5%");
        app.mocks().env.Set(45.0f, 95.0f);
        env_chrome.Refresh();
        CHECK_EQ_str(env_chrome.center_text().c_str(), "45.0C 95%");
        app.mocks().env.Set(24.5f, 60.0f);
        env_chrome.Destroy();
        lv_obj_delete(scratch);
        PumpFrames(app, t, 4);
    }

    // 18.5 整条可隐藏（工单 43 主页自定义）：隐藏后栏区回归页面黑底
    //      （天气页载体：实况行白底自 y24 起，y0..23 无其他白底控件）
    wchrome.SetBarVisible(false);
    PumpFrames(app, t, 4);
    CHECK(!wchrome.bar_visible());
    PixelStats c_bar_hidden = CountRegion(fb, 0, 0, 399, 23);
    CHECK(c_bar_hidden.white < 50);
    wchrome.SetBarVisible(true);
    PumpFrames(app, t, 4);
    CHECK(wchrome.bar_visible());

    // 18.6 自定义中区（工单 41 月历视图月 / 工单 44 天气城市+实况）：calendar 中区=视图月
    app.router().NavigateTo("calendar");
    PumpFrames(app, t, 6);
    PixelStats c_cal_mid = CountRegion(fb, 125, 4, 275, 20);
    CHECK(c_cal_mid.white > c_cal_mid.black);  // 反色栏白底
    CHECK(c_cal_mid.black > 20);             // 中区月份文本（黑字）

    // 还原默认注入（后续人工走查从标准态起）
    app.mocks().battery.Set(88, false);
    app.mocks().env.Set(24.5f, 60.0f);
    app.mocks().system.SetWifiLevel(rlcd_ui::WifiLevel::kGood);
    app.mocks().clock.SetUnixSeconds(-1);
    app.router().GoHome();
    PumpFrames(app, t, 4);

    // ---------- 19. 主页仪表盘（工单 43）：两态过渡/表情/状态行/组合/驱逐重建 ----------
    {
        auto& home = app.home();
        auto& feed = app.mocks().chat;
        // 入口清理：前段可能遗留的运行态（b2 条件图标断言要求基线 = 仅常驻两图标）
        app.mocks().pomodoro.Stop();
        app.mocks().recorder.StopRecording();
        app.mocks().webcfg.Close();
        // 固定墙钟 2026-12-13 14:30 CST（周日）+ 日程/备忘注入
        app.mocks().clock.SetUnixSeconds(1797143400);
        app.mocks().clock.SetTimeSynced(true);
        auto mk = [](int y, int mo, int d, int h, int mi, const char* c) {
            rlcd_ui::CalendarEvent e;
            e.year = y; e.month = mo; e.day = d; e.hour = h; e.minute = mi; e.content = c;
            return e;
        };
        app.mocks().calendar.SetEvents({
            mk(2026, 12, 13, 15, 0, "开会"),     // 30 分钟后 → imminent 反白
            mk(2026, 12, 14, 9, 0, "牙医"),
            mk(2026, 12, 20, -1, -1, "年终评审"),
        });
        app.mocks().memo.SetItems({
            {"给妈打电话", false},
            {"买牛奶", false},
            {"取快递", false},
            {"缴费", false},
            {"交周报", true},   // 已完成 → 主页右列不显示
        });
        app.router().NavigateTo("home");
        PumpFrames(app, t, 8);
        CHECK(app.router().current_page() == &app.home());

        // 19.1 空闲大钟态：时钟带三区 + 分隔线 + 右列日程/备忘 + b2 常驻两图标
        CHECK(!home.chat_mode());
        CHECK(home.center_mode() == rlcd_ui::HomeCenterMode::kImminent);  // 30 分钟后日程
        CHECK_EQ_str(home.active_combination().c_str(), "dashboard");
        CHECK_EQ_str(home.clock_text().c_str(), "14:30");
        CHECK_EQ_str(home.date_text().c_str(), "Sun 2026-12-13");
        CHECK(!home.weather_chip().empty());
        PixelStats bigclock = CountRegion(fb, 100, 8, 300, 60);
        CHECK(bigclock.white > 500);                        // 64px 大字笔画
        // 47 R4：B5 回退（用户批注"保留原来的大字字体"）——4× 逐位断言随变体退役；
        // 52/53 终态几何零漂移基线由 bigclock/sep_idle/带高断言继续承载。
        PixelStats sep_idle = CountRegion(fb, 0, 137, 399, 137);
        CHECK(sep_idle.white > 300);                        // 大钟态分隔线 y137
        CHECK(home.schedule_line(0).find("开会") != std::string::npos);
        CHECK(home.schedule_row_inverted(0));               // imminent 反白
        CHECK(!home.schedule_row_inverted(1));
        CHECK_EQ_str(home.memo_line(0).c_str(), "· 给妈打电话");
        CHECK_EQ_str(home.memo_line(1).c_str(), "· 买牛奶");
        CHECK(home.memo_line(2).empty());                   // 空闲态 2 行 + 已完成过滤
        CHECK_EQ_int(home.memo_overflow(), 2);              // 4 未完成 - 2 行
        CHECK_EQ_int(home.status_row().size(), 2);          // 常驻 WiFi+电池
        CHECK(home.status_row()[0].icon == rlcd_ui::StatusIconId::kWifi);
        CHECK(!home.hint_is_chat());
        const std::vector<uint8_t> frame_idle(fb, fb + kPixels);

        // 19.2 对话进入 → 单行小态 + 左列头像放大/文字上屏 + 右列语义不变
        feed.SetState(rlcd_ui::ChatState::kListening);
        feed.SetEmotion("happy");
        feed.PushMessage("user", "今天有什么安排？");
        feed.PushMessage("assistant", "15:00 开会，一小时内开始。");
        PumpFrames(app, t, 12);
        CHECK(app.router().current_page() == &app.home());  // 原地进对话（不跳页）
        CHECK(home.chat_mode());
        CHECK(home.center_mode() == rlcd_ui::HomeCenterMode::kChat);
        CHECK(home.clock_text().find("14:30") == 0);        // 单行小态含时间
        PixelStats sep_chat = CountRegion(fb, 0, 137, 399, 137);
        // 工单 47 R2：分隔线=整行 ~400 白像素；Unifont 行距 16px 后对话文字带跨
        // y137（墨迹 ~50-100），阈值 50→300 仍严格捕获"分隔线未收起"回归。
        CHECK(sep_chat.white < 300);                        // 大钟态分隔线已收起
        PixelStats sep_chat2 = CountRegion(fb, 0, 21, 399, 21);
        CHECK(sep_chat2.white > 300);                       // 小态分隔线 y21
        CHECK(home.transcript().find("开会") != std::string::npos);
        CHECK_EQ_str(home.emotion().c_str(), "happy");
        CHECK(home.hint_is_chat());
        // 右列日程/备忘语义与顺序不动（Q6-A）
        CHECK(home.schedule_line(0).find("开会") != std::string::npos);
        CHECK_EQ_str(home.memo_line(0).c_str(), "· 给妈打电话");
        CHECK(!home.memo_line(2).empty());                  // 对话态 5 行窗口点亮

        // 19.3 表情画廊断言：24 情绪两尺寸脸部区域像素两两互异 + 同情绪确定
        // 二维区域采样（行主序 400 宽下脸部矩形非连续，逐行拷贝）
        auto RegionSnap = [&](int x, int y, int w, int h) {
            std::vector<uint8_t> out;
            out.reserve(static_cast<size_t>(w) * h);
            for (int row = y; row < y + h; ++row) {
                const uint8_t* p = fb + static_cast<size_t>(row) * SimApp::kWidth + x;
                out.insert(out.end(), p, p + w);
            }
            return out;
        };
        std::vector<std::vector<uint8_t>> gallery_big;
        for (size_t i = 0; i < rlcd_ui::kFaceEmotionCount; ++i) {
            feed.SetEmotion(rlcd_ui::kFaceEmotions[i]);
            PumpFrames(app, t, 10);
            std::vector<uint8_t> snap = RegionSnap(8, 26, 96, 96);   // 对话态 96px 脸
            // 同情绪再刷一帧：确定（无动画/无闪烁）
            PumpFrames(app, t, 4);
            CHECK(snap == RegionSnap(8, 26, 96, 96));
            gallery_big.push_back(std::move(snap));
        }
        for (size_t i = 0; i < gallery_big.size(); ++i) {
            for (size_t j = i + 1; j < gallery_big.size(); ++j) {
                CHECK(gallery_big[i] != gallery_big[j]);  // 全情绪两两可辨
            }
        }
        // 小尺寸（空闲态 64px 头像）同款两两互异
        feed.SetState(rlcd_ui::ChatState::kIdle);
        PumpFrames(app, t, 10);
        CHECK(!home.chat_mode());
        std::vector<std::vector<uint8_t>> gallery_small;
        for (size_t i = 0; i < rlcd_ui::kFaceEmotionCount; ++i) {
            feed.SetEmotion(rlcd_ui::kFaceEmotions[i]);
            PumpFrames(app, t, 10);
            gallery_small.push_back(RegionSnap(64, 170, 64, 64));   // 空闲态 64px 脸
        }
        for (size_t i = 0; i < gallery_small.size(); ++i) {
            for (size_t j = i + 1; j < gallery_small.size(); ++j) {
                CHECK(gallery_small[i] != gallery_small[j]);
            }
        }
        feed.SetEmotion("neutral");

        // 19.4 对话退出 → 清文字/头像缩回/时钟带展开（粘性留守，不跳页）
        feed.SetState(rlcd_ui::ChatState::kIdle);
        feed.Clear();
        PumpFrames(app, t, 40);  // 跨宽限 tick：sticky 不跳页
        CHECK(app.router().current_page() == &app.home());
        CHECK(!home.chat_mode());
        CHECK(home.transcript().empty());
        PixelStats sep_back = CountRegion(fb, 0, 137, 399, 137);
        CHECK(sep_back.white > 300);                        // 大钟态还原

        // 19.4b 工单 50/49 回归：原地进对话后首切不回弹 + 对话中重建主页后
        // 天气部件可见性恢复。旧版行为（真机日志 evidence/t50/repro1
        // 89610→90430）：① 主页双击原地进对话不置 auto_entered_，对话中第一次
        // 切页被 chat flow 自动进入顶回（回弹）；② 回弹触发的重建发生在对话中
        // （weather_icon_rendered_ 复位 -1），对话结束拍 ApplyBandMode(false)
        // 误判"无数据"隐藏 chip/日出落文本，数据分支只恢复图标 → 天气信息空白。
        const rlcd_ui::WeatherNow wx_before49 = app.mocks().weather.GetNow();
        rlcd_ui::WeatherNow wx49 = wx_before49;
        wx49.sunrise = "06:32";   // §13 边界注入后默认无日出落：本节自带完整快照
        wx49.sunset = "16:51";
        app.mocks().weather.SetNow(wx49);
        feed.SetState(rlcd_ui::ChatState::kListening);
        // ≥1000ms 保证跨一个 1Hz redraw tick（ChatFlowPolicy 的 was_chat_active_ 边沿
        // 置位不依赖仿真相位——工单 54 调优轮移相回归的根修：旧 10 帧=330ms 靠相位运气）
        PumpFrames(app, t, 32);
        CHECK(home.chat_mode());
        app.router().NavigateTo("menu");
        PumpFrames(app, t, 10);   // 跨多个 redraw tick：旧版此处已被顶回 home
        CHECK(app.router().current_page() == &app.menu());   // 50：首切稳定到达
        app.router().NavigateTo("home");
        PumpFrames(app, t, 10);   // 对话中重建主页（cap=1：旧树已销毁）
        CHECK(app.router().current_page() == &app.home());
        CHECK(home.chat_mode());
        CHECK(!home.weather_widgets_visible());  // 对话态天气部件隐藏（合法态）
        feed.SetState(rlcd_ui::ChatState::kIdle);
        feed.Clear();
        PumpFrames(app, t, 40);   // 跨宽限 tick：对话结束回大钟态
        CHECK(!home.chat_mode());
        CHECK(!home.weather_chip().empty());               // 文本缓存已写
        CHECK(home.weather_widgets_visible());             // 49：部件可见性恢复
        PixelStats chip_fix = CountRegion(fb, 184, 90, 300, 130);  // chip 文本区（避开图标）
        CHECK(chip_fix.black > 50);                        // 白底横幅黑字；旧版≈0
        PixelStats sun_fix = CountRegion(fb, 196, 66, 384, 86);    // 日出落文字行
        CHECK(sun_fix.black > 50);
        app.mocks().weather.SetNow(wx_before49);  // 还原注入（后续小节基线不动）
        PumpFrames(app, t, 4);

        // 19.5 b2 图标状态行：条件图标随启停出现/消失 + 充电闪电 + 无闪烁
        CHECK_EQ_int(home.status_row().size(), 2);
        std::string msg;
        app.mocks().recorder.StartRecording(&msg);
        PumpFrames(app, t, 10);
        CHECK_EQ_int(home.status_row().size(), 3);
        CHECK(home.status_row()[2].icon == rlcd_ui::StatusIconId::kRecorder);
        app.mocks().webcfg.Open(&msg);
        PumpFrames(app, t, 10);
        CHECK_EQ_int(home.status_row().size(), 4);
        app.mocks().pomodoro.Start(25, false);
        PumpFrames(app, t, 10);
        CHECK_EQ_int(home.status_row().size(), 5);
        CHECK(home.status_row()[4].icon == rlcd_ui::StatusIconId::kPomodoro);
        // 无闪烁：同态相邻两帧（250ms+）b2 行逐像素一致
        const std::vector<uint8_t> b2_a(fb + 265 * SimApp::kWidth,
                                        fb + 265 * SimApp::kWidth + 24 * SimApp::kWidth);
        PumpFrames(app, t, 10);
        const std::vector<uint8_t> b2_b(fb + 265 * SimApp::kWidth,
                                        fb + 265 * SimApp::kWidth + 24 * SimApp::kWidth);
        CHECK(b2_a == b2_b);
        // 停运行即消失
        app.mocks().recorder.StopRecording();
        app.mocks().webcfg.Close();
        app.mocks().pomodoro.Stop();
        PumpFrames(app, t, 10);
        CHECK_EQ_int(home.status_row().size(), 2);
        // 充电闪电（电池 10s 缓存重采）
        const std::vector<uint8_t> batt_before(fb + 265 * SimApp::kWidth,
                                               fb + 265 * SimApp::kWidth + 24 * SimApp::kWidth);
        app.mocks().battery.Set(50, true);
        PumpFrames(app, t, 330);  // >10s：电量缓存重采
        const std::vector<uint8_t> batt_after(fb + 265 * SimApp::kWidth,
                                              fb + 265 * SimApp::kWidth + 24 * SimApp::kWidth);
        CHECK(batt_before != batt_after);
        CHECK(home.status_row()[1].variant == 3);
        app.mocks().battery.Set(88, false);
        PumpFrames(app, t, 330);

        // 19.6 规则引擎优先级（渲染级）：对话中压过 imminent
        feed.SetState(rlcd_ui::ChatState::kThinking);
        PumpFrames(app, t, 10);
        CHECK(home.center_mode() == rlcd_ui::HomeCenterMode::kChat);
        feed.SetState(rlcd_ui::ChatState::kIdle);
        PumpFrames(app, t, 10);
        CHECK(home.center_mode() == rlcd_ui::HomeCenterMode::kImminent);
        // 日程移出 imminent 窗 → 默认层
        app.mocks().calendar.SetEvents({
            mk(2026, 12, 13, 16, 30, "晚会"),   // 2 小时后 → 不 imminent
            mk(2026, 12, 14, 9, 0, "牙医"),
        });
        home.InvalidateData();
        PumpFrames(app, t, 10);
        CHECK(home.center_mode() == rlcd_ui::HomeCenterMode::kDefault);
        CHECK(!home.schedule_row_inverted(0));

        // 19.7 备忘边界：满 8 条溢出汇总 + 第 9 条拒收
        app.mocks().memo.SetItems({
            {"一", false}, {"二", false}, {"三", false}, {"四", false},
            {"五", false}, {"六", false}, {"七", false}, {"八", false},
        });
        home.InvalidateData();
        PumpFrames(app, t, 10);
        CHECK(!home.memo_line(0).empty());
        CHECK(!home.memo_line(1).empty());
        CHECK(home.memo_line(2).empty());          // 空闲态仍 2 行
        CHECK_EQ_int(home.memo_overflow(), 6);     // 8 未完成 - 2 行
        CHECK(!app.mocks().memo.Add("九"));        // 满 8 拒收
        // 对话态 5 行窗口
        feed.SetState(rlcd_ui::ChatState::kListening);
        PumpFrames(app, t, 10);
        CHECK(!home.memo_line(4).empty());
        CHECK_EQ_int(home.memo_overflow(), 3);
        feed.SetState(rlcd_ui::ChatState::kIdle);
        PumpFrames(app, t, 10);

        // 19.8 BOOT 双击全局兜底在主页 = 原地进对话（不压栈不跳页）
        const int toggles19 = app.mocks().audio.toggle_count();
        const size_t depth19 = app.router().back_depth();
        DoublePress(t, rlcd_ui::Key::kBoot);
        CHECK_EQ_int(app.mocks().audio.toggle_count(), toggles19 + 1);
        PumpFrames(app, t, 10);
        CHECK(home.chat_mode());                   // 演示对话激活 → 对话态
        CHECK_EQ_int(app.router().back_depth(), depth19);  // 原地：返回栈不变
        DoublePress(t, rlcd_ui::Key::kBoot);       // 打断
        PumpFrames(app, t, 40);
        CHECK(!home.chat_mode());

        // 19.9 驱逐重建：离页销毁/重进重建后内容恢复（cap=1 红线，不豁免主页）
        app.router().NavigateTo("menu");
        PumpFrames(app, t, 4);
        CHECK_EQ_int(lv_obj_get_child_count(app.ui_root()), 1);  // 仅菜单一棵树
        app.router().NavigateTo("home");
        PumpFrames(app, t, 8);
        CHECK_EQ_str(home.clock_text().c_str(), "14:30");
        CHECK(home.schedule_line(0).find("晚会") != std::string::npos);
        CHECK(!home.memo_line(0).empty());

        // 19.10 R4 终选形态（C-round @12px 固化默认）：反色横幅 + 圆角列框像素特征
        PixelStats banner_fin = CountRegion(fb, 320, 4, 390, 16);   // 横幅白底（避开大字）
        CHECK(banner_fin.white > banner_fin.black * 4);
        PixelStats colcorner_fin = CountRegion(fb, 2, 140, 10, 148);  // 圆角列框左上角笔画
        CHECK(colcorner_fin.white > 4);
        CHECK_EQ_int(Px(fb, 193, 200), 0);   // 旧竖分隔线位置已让位圆角框（黑隙）
        CHECK_EQ_int(Px(fb, 200, 137), 255); // 横幅覆盖旧分隔线行（白）

        // 还原注入
        feed.Clear();
        app.mocks().memo.SetItems({});
        app.mocks().calendar.Clear();
    }

    // ---------- 20. 备忘 App（工单 43）：列表/勾选/删除节奏/空态/重建 ----------
    {
        auto& memo = app.memo();
        app.mocks().memo.SetItems({
            {"给妈打电话", false},
            {"买牛奶", false},
            {"交周报", true},
        });
        app.router().NavigateTo("memo");
        PumpFrames(app, t, 8);
        CHECK(app.router().current_page() == &app.memo());
        CHECK_EQ_int(memo.count(), 3);
        CHECK_EQ_int(memo.selected(), 0);
        CHECK_EQ_str(memo.row_text(0).c_str(), "[ ] 给妈打电话");
        CHECK_EQ_str(memo.row_text(2).c_str(), "[x] 交周报");
        CHECK(memo.row_inverted(0));               // 选中行反白
        CHECK(!memo.row_inverted(1));
        CHECK(memo.center_text().find("3 条") != std::string::npos);

        // 20.1 KEY 双击 = 完成勾选切换
        DoublePress(t, rlcd_ui::Key::kUser);
        PumpFrames(app, t, 6);
        CHECK_EQ_str(memo.row_text(0).c_str(), "[x] 给妈打电话");
        DoublePress(t, rlcd_ui::Key::kUser);  // 撤销
        PumpFrames(app, t, 6);
        CHECK_EQ_str(memo.row_text(0).c_str(), "[ ] 给妈打电话");

        // 20.2 删除节奏：KEY 长按进待删（闪烁）→ BOOT 短按取消
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 25);
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 3);
        CHECK(memo.pending_delete());
        // 工单 43 R2 批注 1：待删引导只由底部提示行承载，行内状态行无节奏文案
        CHECK(memo.hint_text().find("Hold K delete") != std::string::npos);
        CHECK(memo.status_text().find("删除") == std::string::npos);
        bool blink_inv = false, blink_norm = false;
        for (int i = 0; i < 20; ++i) {
            PumpFrames(app, t, 2);
            if (memo.row_inverted(0)) blink_inv = true;
            else blink_norm = true;
            if (blink_inv && blink_norm) break;
        }
        CHECK(blink_inv && blink_norm);            // 250ms 半周期闪烁
        ShortPress(app, t, rlcd_ui::Key::kBoot);   // 取消待删
        CHECK(!memo.pending_delete());
        CHECK(memo.hint_text().find("Hold K delete") == std::string::npos);  // 提示行回切
        CHECK_EQ_int(memo.count(), 3);

        // 20.3 再长按 = 真删
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 25);
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 3);
        CHECK(memo.pending_delete());
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 25);
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 6);
        CHECK(!memo.pending_delete());
        CHECK_EQ_int(memo.count(), 2);
        CHECK_EQ_str(memo.row_text(0).c_str(), "[ ] 买牛奶");

        // 20.4 短按环绕导航
        ShortPress(app, t, rlcd_ui::Key::kBoot);
        CHECK_EQ_int(memo.selected(), 1);
        ShortPress(app, t, rlcd_ui::Key::kBoot);   // 环绕回 0
        CHECK_EQ_int(memo.selected(), 0);

        // 20.5 空态引导
        app.mocks().memo.SetItems({});
        PumpFrames(app, t, 10);                   // 250ms 轮询签名比较自同步
        CHECK_EQ_int(memo.count(), 0);
        PixelStats empty_px = CountRegion(fb, 8, 90, 392, 154);
        CHECK(empty_px.white > 50);               // 空态引导文案

        // 20.6 驱逐重建后列表恢复
        app.mocks().memo.SetItems({{"重建后", false}});
        app.router().NavigateTo("hello");
        PumpFrames(app, t, 4);
        app.router().NavigateTo("memo");
        PumpFrames(app, t, 8);
        CHECK_EQ_int(memo.count(), 1);
        CHECK_EQ_str(memo.row_text(0).c_str(), "[ ] 重建后");

        app.mocks().memo.SetItems({});
    }

    // ---------- 21. 工单 48 终选形态：主页两行分置+Unifont 日出落文字行 / 天气页信息头部 ----------
    // R2 固化（用户批注选定）：探索开关已拆除（43 R4 纪律），形态断言走渲染快照
    // 像素特征。带内/头部像素坐标表见 home_page.cc / weather_page.cc 头注释；
    // 重叠缺陷区（旧 chip 尾 × 旧日出落文案 x210..228×y104..121）清零断言保留。
    {
        // ---- A. 主页 a 区终选（工单 52 R2 = 候选①时钟左置+右指标格阵） ----
        app.mocks().pomodoro.Stop();
        app.mocks().recorder.StopRecording();
        app.mocks().webcfg.Close();
        app.mocks().clock.SetUnixSeconds(1797143400);  // 2026-12-13 14:30 周日
        app.mocks().clock.SetTimeSynced(true);
        auto mk48 = [](int y, int mo, int d, int h, int mi, const char* c) {
            rlcd_ui::CalendarEvent e;
            e.year = y; e.month = mo; e.day = d; e.hour = h; e.minute = mi; e.content = c;
            return e;
        };
        app.mocks().calendar.SetEvents({mk48(2026, 12, 13, 16, 30, "晚会")});
        app.mocks().memo.SetItems({{"给妈打电话", false}});
        rlcd_ui::WeatherNow w48;
        w48.city = "苏州"; w48.text = "晴"; w48.temp_c = 25.0f; w48.feels_like_c = 24.4f;
        w48.humidity_percent = 55; w48.uv_index = 3; w48.wind_dir = "东南风";
        w48.wind_speed_kmh = 12.6f; w48.sunrise = "06:32"; w48.sunset = "17:45";
        w48.valid = true;
        app.mocks().weather.SetNow(w48);
        rlcd_ui::WeatherForecastDay d48;
        d48.year = 2026; d48.month = 12; d48.day = 13;
        d48.temp_min_c = 8.0f; d48.temp_max_c = 15.0f; d48.icon_code = 100;
        d48.text_day = "晴";
        app.mocks().weather.SetForecast({d48});
        std::vector<rlcd_ui::WeatherHour> h48(24);
        for (int i = 0; i < 24; ++i) {
            h48[static_cast<size_t>(i)].hour = i;
            h48[static_cast<size_t>(i)].temp_c = 10.0f;
        }
        h48[12].pop = 40;
        app.mocks().weather.SetHourly(h48);
        app.router().NavigateTo("home");
        PumpFrames(app, t, 12);
        auto& home48 = app.home();
        CHECK_EQ_str(home48.sun_text().c_str(), "↑06:32 ↓17:45");
        CHECK_EQ_str(home48.metric_text(0).c_str(), "24°");
        CHECK_EQ_str(home48.metric_text(3).c_str(), "SE13");
        CHECK_EQ_str(home48.metric_text(5).c_str(), "8°/15°");

        // 21.1 终排像素特征：顶部呼吸 padding + 左列三行 + 右区三行 + x 带互斥
        PixelStats pad = CountRegion(fb, 20, 0, 380, 13);
        CHECK_EQ_int(pad.black, 0);                   // 时间 y14 起（不贴顶，52 批注 1）
        PixelStats time1 = CountRegion(fb, 12, 14, 190, 77);
        CHECK(time1.black > 300);                     // 时钟左置
        PixelStats date1 = CountRegion(fb, 12, 83, 124, 98);
        CHECK(date1.black > 20);                      // 日期 Unifont 左列
        PixelStats sun1 = CountRegion(fb, 12, 104, 116, 119);
        CHECK(sun1.black > 20);                       // 日出落 Unifont 左列底行
        PixelStats icon1 = CountRegion(fb, 200, 14, 247, 61);
        CHECK(icon1.black > 100);                     // 右区行1 图标
        PixelStats chip1 = CountRegion(fb, 255, 20, 303, 52);
        CHECK(chip1.black > 20);                      // 温度 chip（只含温度）
        PixelStats mr1 = CountRegion(fb, 200, 66, 390, 82);
        CHECK(mr1.black > 40);                        // 指标行2 四格（体感/湿度/UV/风）
        PixelStats mr2 = CountRegion(fb, 200, 90, 302, 106);
        CHECK(mr2.black > 20);                        // 指标行3 两格（降水/范围）
        PixelStats phen1 = CountRegion(fb, 322, 28, 392, 44);
        CHECK(phen1.black > 10);                      // 现象中文 label（53 R2 固化：行1 chip 右）
        PixelStats gap1 = CountRegion(fb, 192, 14, 198, 120);
        CHECK_EQ_int(gap1.black, 0);                  // 左列/右区 x 带互斥（包围盒不相交）
        PixelStats bottom1 = CountRegion(fb, 200, 131, 392, 136);
        CHECK_EQ_int(bottom1.black, 0);               // 行4 底 y130 以下留白（带高 137 不变）
        // 48 重叠缺陷类回归：日出落文字 confined 左列底行；行3/行4 间隙带零墨迹
        PixelStats sunrow_confined = CountRegion(fb, 120, 107, 392, 113);
        CHECK_EQ_int(sunrow_confined.black, 0);
        // ↑/↓ 字形逐位（48 R3 回归；label 左对齐 x12 → ↑ x12..19 / ↓ x68..75）
        {
            const uint8_t kUpBits[16] = {0x18, 0x3C, 0x7E, 0x5A, 0x18, 0x18, 0x18, 0x18,
                                         0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00};
            const uint8_t kDownBits[16] = {0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18,
                                           0x18, 0x18, 0x18, 0x5A, 0x7E, 0x3C, 0x18, 0x00};
            const uint8_t kDegBits[16] = {0x00, 0x00, 0x3C, 0x66, 0x66, 0x3C, 0x00, 0x00,
                                          0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
            auto GlyphBitsOk = [&](int gx, int gy, const uint8_t* bits) {
                for (int y = 0; y < 16; ++y) {
                    for (int x = 0; x < 8; ++x) {
                        const bool on = (bits[y] >> (7 - x)) & 1;
                        if ((Px(fb, gx + x, gy + y) == 0) != on) {
                            return false;
                        }
                    }
                }
                return true;
            };
            CHECK(GlyphBitsOk(12, 104, kUpBits));     // ↑ 逐位 = 源位图
            CHECK(GlyphBitsOk(68, 104, kDownBits));   // ↓ 逐位 = 源位图（48 R3 tofu 回归）
            CHECK(GlyphBitsOk(230, 66, kDegBits));    // ° 逐位（体感格，52 R1 增补字形）
        }
        const std::vector<uint8_t> home_base(fb, fb + kPixels);

        // 21.2 长现象文案边界（雷阵雨）：现象 label CLIP w70（行1）；chip 只含温度零位移
        rlcd_ui::WeatherNow wlong = w48;
        wlong.text = "雷阵雨"; wlong.temp_c = -9.0f;
        app.mocks().weather.SetNow(wlong);
        PumpFrames(app, t, 12);
        PixelStats long_phen = CountRegion(fb, 322, 28, 392, 44);
        CHECK(long_phen.black > 20);                  // 长现象 CLIP 内有墨迹（行1）
        PixelStats long_chip = CountRegion(fb, 255, 20, 303, 52);
        CHECK(long_chip.black > 10);                  // 温度 chip 槽位不变（宽恒定）
        PixelStats long_mr1 = CountRegion(fb, 200, 66, 390, 82);
        CHECK(long_mr1.black > 40);                   // 指标行不受现象宽度影响
        app.mocks().weather.SetNow(w48);
        PumpFrames(app, t, 12);

        // 21.3 对话小态：单行小钟态（指标/现象/日出落全让位）
        app.mocks().chat.SetState(rlcd_ui::ChatState::kListening);
        PumpFrames(app, t, 12);
        CHECK(home48.chat_mode());
        PixelStats chat_band = CountRegion(fb, 240, 4, 396, 18);
        CHECK(chat_band.white > 300);                 // 小态白底横幅（右段无字区）
        PixelStats chat_gap = CountRegion(fb, 191, 30, 193, 136);
        CHECK_EQ_int(chat_gap.white, 0);              // 大钟态横幅已收起（列间黑隙）
        PixelStats chat_face = CountRegion(fb, 20, 40, 90, 110);
        CHECK(chat_face.white > 1000);                // 对话态 96px 脸板
        app.mocks().chat.SetState(rlcd_ui::ChatState::kIdle);
        app.mocks().chat.Clear();
        PumpFrames(app, t, 12);

        // 21.4 无天气降级：图标/chip/现象/指标/日出落全隐（日期随钟照显）
        rlcd_ui::WeatherNow none48;
        app.mocks().weather.SetNow(none48);
        PumpFrames(app, t, 12);
        PixelStats nowx = CountRegion(fb, 130, 83, 392, 136);
        CHECK_EQ_int(nowx.black, 0);                  // 日期行以右全白（天气部件全隐）
        app.mocks().weather.SetNow(w48);
        PumpFrames(app, t, 12);

        // 21.5 驱逐重建逐像素一致（终选 = 启动即终选，重建无分支）
        app.router().NavigateTo("menu");
        PumpFrames(app, t, 4);
        app.router().NavigateTo("home");
        PumpFrames(app, t, 12);
        CHECK(std::vector<uint8_t>(fb, fb + kPixels) == home_base);

        // 21.5b 主页归属行（工单 59 R4 范围裁决：仅渲染 QWeather 数据的页面
        // 显示——home 数据态 && 归因非空 → hint 带右端 "By QWeather"；home hint
        // 22 字符居中右端 x266，隔离带 ≥61px 零重叠。21.5 逐字节基线比对已过后
        // 注入，还原 w48 归位，不影响下游）
        {
            rlcd_ui::WeatherNow wattr = w48;
            wattr.attribution = "QWeather";
            app.mocks().weather.SetNow(wattr);
            PumpFrames(app, t, 12);
            CHECK(home48.chrome().attribution_visible());
            PixelStats home_attr = CountRegion(fb, 328, 289, 394, 299);
            CHECK(home_attr.white > 80);                // 右端归属墨迹（黑底白字）
            PixelStats home_gap = CountRegion(fb, 270, 289, 327, 299);
            CHECK_EQ_int(home_gap.white, 0);            // hint 与归属隔离带零墨迹
            app.mocks().weather.SetNow(w48);            // 还原（w48 归因空 → 隐藏）
            PumpFrames(app, t, 12);
            CHECK(!home48.chrome().attribution_visible());
        }

        // 还原 24h 默认曲线（本段恒温 hourly 仅为 pop 峰值指标；21.B 折线图
        // 断言期望默认 Mock 曲线 2..15）
        {
            const float t24[24] = {4,3,3,2,2,3,5,8,10,12,13,14,15,15,14,12,11,10,9,8,7,6,5,5};
            const int pops[24] = {0,0,0,0,0,0,0,10,20,30,50,70,90,80,60,40,20,10,0,0,0,0,0,0};
            std::vector<rlcd_ui::WeatherHour> def(24);
            for (int i = 0; i < 24; ++i) {
                def[static_cast<size_t>(i)].hour = i;
                def[static_cast<size_t>(i)].temp_c = t24[i];
                def[static_cast<size_t>(i)].pop = pops[i];
                def[static_cast<size_t>(i)].icon_code = 101;
                def[static_cast<size_t>(i)].text = "多云";
            }
            app.mocks().weather.SetHourly(def);
        }

        // ---- B. 天气页终选（候选①信息头部）----
        app.mocks().clock.SetUnixSeconds(1796428800);  // 2026-12-05 北京 08:00
        rlcd_ui::WeatherNow sh;
        sh.city = "上海市"; sh.text = "多云"; sh.temp_c = 12.0f; sh.feels_like_c = 4.0f;
        sh.humidity_percent = 100; sh.uv_index = -1; sh.wind_dir = "东北风";
        sh.wind_speed_kmh = 33.0f; sh.sunrise = "06:32"; sh.sunset = "16:51";
        sh.valid = true; sh.icon_code = 101;
        sh.fetched_unix = 1796427000; sh.update_time = "07:30";
        app.mocks().weather.SetNow(sh);
        app.router().NavigateTo("weather");
        PumpFrames(app, t, 45);
        auto& wx48 = app.weather();

        // 21.6 信息头部像素特征：白底加高至 y95；旧增强行区并入白底；指标格墨迹
        PixelStats head_ext = CountRegion(fb, 0, 88, 399, 95);
        CHECK(head_ext.white > 2000);                   // 头部白底延伸（旧增强行区并入）
        PixelStats old_info = CountRegion(fb, 8, 87, 392, 95);
        CHECK(old_info.white > old_info.black * 3);     // 旧黑底白字增强行已撤（白底接管；
                                                        // R4 起恒空白——归属行迁 ④ 提示带，21.9）
        PixelStats grid48 = CountRegion(fb, 232, 46, 394, 86);
        CHECK(grid48.black > 40);                       // 指标格两行墨迹（含新日出落图标）
        PixelStats sunpair = CountRegion(fb, 344, 46, 398, 86);
        CHECK(sunpair.black > 20);                      // 日出日落竖对（重设计图标+时刻）
        CHECK_EQ_int(wx48.chart().point_y(12), 204);    // 折线图加高（绘图区 52px）

        // 21.7 最长更新戳（缓存+跨日）与指标格行零重叠
        rlcd_ui::WeatherNow stale48 = sh;
        stale48.fetched_unix = 1796428800 - 10 * 3600;  // 北京 12-04 22:00 → 缓存跨日
        app.mocks().weather.SetNow(stale48);
        PumpFrames(app, t, 45);
        CHECK_EQ_str(wx48.status_text().c_str(), "缓存 · 12-04 22:00 更新");
        PixelStats stamp48 = CountRegion(fb, 240, 26, 394, 42);
        CHECK(stamp48.black > 30);                      // 六态最长戳墨迹（顶行）
        PixelStats grid_row1 = CountRegion(fb, 232, 46, 394, 62);
        CHECK(grid_row1.black > 20);                    // 指标格行1 不受戳长影响
        app.mocks().weather.SetNow(sh);
        PumpFrames(app, t, 45);

        // 21.8 引导态：头部（含指标格）全隐藏不白屏
        rlcd_ui::WeatherNow none48b;
        app.mocks().weather.SetNow(none48b);
        app.mocks().weather.SetConfigured(false);
        PumpFrames(app, t, 45);
        CHECK(wx48.guide_visible());
        PixelStats head_guide = CountRegion(fb, 0, 24, 399, 95);
        CHECK_EQ_int(head_guide.white, 0);              // 白底头部行隐藏（chrome 栏除外区）
        app.mocks().weather.SetConfigured(true);
        app.mocks().weather.SetNow(sh);
        PumpFrames(app, t, 45);

        // 21.9 归属行（工单 59 R4，用户二次批注裁决："By QWeather 放屏幕右下角
        // 跟快捷键提示放一行贴下边缘"）：chrome 提示带右端右对齐静态文案
        //（y289..299，与 hint 同几何基线对齐；ink x328..393）。门控 = 数据态 &&
        // attributions 非空；与 hint 居中文案零重叠（weather hint 27 字符居中
        // 右端 x281，隔离带 ≥46px；全页 hint 盘点见票 59 Comments）。R2 的 B 位
        // 头部底边带已撤 → y87..95 恢复恒空白（21.6 old_info 语义复原）。
        rlcd_ui::WeatherNow attr59 = sh;
        attr59.attribution = "https://developer.qweather.com/attribution.html";
        app.mocks().weather.SetNow(attr59);
        PumpFrames(app, t, 45);
        CHECK(wx48.chrome().attribution_visible());     // 数据态+归因非空 → 显示
        PixelStats attr_ink = CountRegion(fb, 328, 289, 394, 299);
        CHECK(attr_ink.white > 80);                     // "By QWeather" 白字墨迹（黑底）
        PixelStats hint_ink = CountRegion(fb, 100, 289, 300, 299);
        CHECK(hint_ink.white > 80);                     // hint 居中文案完好共存
        PixelStats sep_gap = CountRegion(fb, 284, 289, 327, 299);
        CHECK_EQ_int(sep_gap.white, 0);                 // hint 右端与归属间隔离带零墨迹
        PixelStats strip59 = CountRegion(fb, 8, 87, 392, 95);
        CHECK(strip59.white > strip59.black * 3);       // B 位已撤：头部底边带恒空白
        PixelStats grid59 = CountRegion(fb, 232, 46, 394, 86);
        CHECK_EQ_int(grid59.black, grid48.black);       // 指标格墨迹与基线等量（无 B 位残留）
        // 引导态转换：数据态（归属显示中）→ 引导 → 门控隐藏
        app.mocks().weather.SetNow(none48b);
        app.mocks().weather.SetConfigured(false);
        PumpFrames(app, t, 45);
        CHECK(!wx48.chrome().attribution_visible());
        // 无归因数据态（AI 覆盖写入形态）→ 隐藏（不 false attribution）
        app.mocks().weather.SetConfigured(true);
        app.mocks().weather.SetNow(sh);                 // sh.attribution 为空
        PumpFrames(app, t, 45);
        CHECK(!wx48.chrome().attribution_visible());
        PixelStats attr_off = CountRegion(fb, 328, 289, 394, 299);
        CHECK_EQ_int(attr_off.white, 0);

        // 还原注入
        app.mocks().calendar.Clear();
        app.mocks().memo.SetItems({});
    }

    // ========== 22. 按键视觉反馈（工单 54，R2 固化终态）：凸起+文字牌+双击 ==========
    // 覆盖层专段：§1-21 既有逐字节基线在静息态跑（main 开头 SetEnabled(false)），
    // 本段开启后验证——静息像素中性 / 按下即现（终态凸位 K 凸左 B 凸右，用户
    // 2026-12-19 模拟器实测裁决对调）/ 阈值瞬间牌与动作同瞬 / 牌 0.5s 自动消失 /
    // 长按后短按抑制 / 双击语义词牌与第二击抑制 / 局部小脏区（带外零变化）/
    // 固化形态像素特征（白底栏黑凸体增益 + 黑底栏白描边增益）/
    // 语义标签单一事实源全页审计（提示行 == ComposeHintLine(board)）。
    {
        auto& kfb = app.keyfb();
        kfb.SetEnabled(true);
        CHECK(kfb.enabled());
        // 几何边界（调优六轮终值 K165/B255）：两凸不重叠（间距 90 ≥ 底宽 60）、
        // 凸体/文字牌夹取后不越画布（B 右缘 255+30=285 ≤398；牌最大词宽 ~96px
        // 居中悬挂 255±48 → [207,303] 在夹取域 [2,398] 内）
        CHECK(rlcd_ui::KeyFeedbackOverlay::kCenterBoot -
                  rlcd_ui::KeyFeedbackOverlay::kCenterUser >=
              rlcd_ui::KeyFeedbackOverlay::kBumpW);
        CHECK(rlcd_ui::KeyFeedbackOverlay::kCenterBoot +
                  rlcd_ui::KeyFeedbackOverlay::kBumpW / 2 <=
              SimApp::kWidth - 2);
        CHECK(rlcd_ui::KeyFeedbackOverlay::kCenterUser -
                  rlcd_ui::KeyFeedbackOverlay::kBumpW / 2 >= 2);
        CHECK(rlcd_ui::KeyFeedbackOverlay::kCenterBoot + 48 < SimApp::kWidth - 2);

        // 区域 diff 工具：a=基线快照 vs 当前 fb
        auto DiffIn = [&](const std::vector<uint8_t>& a, int x1, int y1, int x2, int y2) {
            size_t n = 0;
            for (int y = y1; y <= y2; ++y) {
                for (int x = x1; x <= x2; ++x) {
                    if (a[static_cast<size_t>(y) * SimApp::kWidth + x] !=
                        fb[static_cast<size_t>(y) * SimApp::kWidth + x]) {
                        ++n;
                    }
                }
            }
            return n;
        };
        auto DiffBelow = [&](const std::vector<uint8_t>& a, int y_from) {
            size_t n = 0;
            for (int y = y_from; y < SimApp::kHeight; ++y) {
                for (int x = 0; x < SimApp::kWidth; ++x) {
                    if (a[static_cast<size_t>(y) * SimApp::kWidth + x] !=
                        fb[static_cast<size_t>(y) * SimApp::kWidth + x]) {
                        ++n;
                    }
                }
            }
            return n;
        };

        // ---- 22.1 静息像素中性（3 代表页：白底反色栏 / 黑底状态栏 / 主页横幅）----
        std::vector<uint8_t> neutral_off, neutral_on;
        for (const char* pid : {"settings", "menu", "home"}) {
            app.router().NavigateTo(pid);
            PumpFrames(app, t, 8);
            kfb.SetEnabled(false);
            PumpFrames(app, t, 3);
            neutral_off.assign(fb, fb + kPixels);
            kfb.SetEnabled(true);
            PumpFrames(app, t, 3);
            neutral_on.assign(fb, fb + kPixels);
            CHECK(neutral_off == neutral_on);  // 覆盖层空闲零像素（全页无回归前提）
        }

        // ---- 22.2 按下即现（settings 白底栏页）：终态凸位 K 左 B 右 + 局部小脏区 ----
        app.router().NavigateTo("settings");
        PumpFrames(app, t, 8);
        const std::vector<uint8_t> s_idle(fb, fb + kPixels);
        app.PressDown(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 2);
        CHECK(kfb.last_depth(rlcd_ui::Key::kBoot) >= 2);        // 按下瞬间已冒头
        CHECK(DiffIn(s_idle, 225, 0, 285, 13) > 10);            // B 凸右（x255 中心带，调优六轮终值）
        CHECK_EQ_int(DiffIn(s_idle, 135, 0, 195, 13), 0);       // K 侧无事件零变化
        CHECK_EQ_int(DiffBelow(s_idle, 41), 0);                 // 反馈带（y0..40）外零变化
        // 按住渐进：深度单调爬升（easeOutCubic，阈值 550ms 到顶）
        const int d_early = kfb.last_depth(rlcd_ui::Key::kBoot);
        PumpFrames(app, t, 10);                                  // +330ms
        CHECK(kfb.last_depth(rlcd_ui::Key::kBoot) > d_early);
        app.PressUp(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 8);                                   // 回弹 150ms 走完（~264ms）
        CHECK_EQ_int(kfb.last_depth(rlcd_ui::Key::kBoot), 0);
        // 短按语义（松手 + 双击窗口 400ms 期满才发）：BOOT 短按 = 下一项
        const int sel_before = app.settings().model().selected();
        PumpFrames(app, t, 3);                                   // ~363ms：窗口未满
        CHECK_EQ_int(app.settings().model().selected(), sel_before);
        PumpFrames(app, t, 5);                                   // ~528ms：越过窗口
        CHECK(app.settings().model().selected() != sel_before);
        // K 凸左位：KEY 按下 → 左带变化、右带零变化（对调落实的像素级断言）
        PumpFrames(app, t, 14);                                  // 短按落定后静息
        const std::vector<uint8_t> s_idle2(fb, fb + kPixels);
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 2);
        CHECK(DiffIn(s_idle2, 135, 0, 195, 13) > 10);            // K 凸左（x165 中心带，调优六轮终值）
        CHECK_EQ_int(DiffIn(s_idle2, 225, 0, 285, 13), 0);
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 20);

        // ---- 22.3 长按阈值瞬间：文字牌与动作同瞬 + 0.5s 自动消失 + 松手留恋 ----
        // settings 列表态 KEY 长按 = 进入条目（编辑态）；牌词 = "ENTER"（同源大写）
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 22);                                  // ~726ms：跨过 550ms 阈值
        CHECK(kfb.plate_visible(rlcd_ui::Key::kUser));           // 牌已浮出
        CHECK_EQ_str(kfb.plate_text(rlcd_ui::Key::kUser).c_str(), "ENTER");
        CHECK(app.settings().model().state() ==
              rlcd_ui::SettingsModel::State::kEdit);             // 动作同瞬已执行（阈值执行）
        // 提示行已切编辑态语义（单一事实源：composed == chrome 渲染文本）
        {
            rlcd_ui::KeySemantics sem;
            CHECK(rlcd_ui::KeySemanticsBoard::Instance().Get("settings", &sem));
            CHECK_EQ_str(sem.user_long, "ok");                   // 编辑态 KEY 长按=确认
            CHECK_EQ_str(app.settings().chrome().hint_text().c_str(),
                         rlcd_ui::ComposeHintLine(sem).c_str());
        }
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 3);                                   // 松手 ~100ms：留恋期内
        CHECK(kfb.plate_visible(rlcd_ui::Key::kUser));           // 松手不立即撤牌
        PumpFrames(app, t, 14);                                  // 越过阈值后 ~560ms
        CHECK(!kfb.plate_visible(rlcd_ui::Key::kUser));          // 0.5s 自动消失
        // 长按后短按抑制：阈值长按已执行（进编辑态），松手后不得再补发短按——
        // 编辑态 KEY 短按=加值：等待远超双击窗口，编辑态与选中值签名均不动
        {
            const int sel_hold = app.settings().model().selected();
            const std::string val_before = app.settings().model().EditValueText();
            PumpFrames(app, t, 12);
            CHECK(app.settings().model().state() ==
                  rlcd_ui::SettingsModel::State::kEdit);         // 未退出
            CHECK_EQ_int(app.settings().model().selected(), sel_hold);
            CHECK_EQ_str(app.settings().model().EditValueText().c_str(), val_before.c_str());
        }
        // BOOT 长按 = 取消回列表：牌词 "CANCEL"（编辑态语义，同瞬执行）
        app.PressDown(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 25);                                  // ~825ms 跨 550ms 阈值
        CHECK(kfb.plate_visible(rlcd_ui::Key::kBoot));
        CHECK_EQ_str(kfb.plate_text(rlcd_ui::Key::kBoot).c_str(), "CANCEL");
        CHECK(app.settings().model().state() ==
              rlcd_ui::SettingsModel::State::kList);             // 取消已执行
        app.PressUp(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 18);                                  // 牌过期 + 回弹走完

        // ---- 22.4 黑底状态栏对比度（menu 页）：固化形态白描边在黑栏上可辨 ----
        app.router().NavigateTo("menu");
        PumpFrames(app, t, 8);
        const std::vector<uint8_t> m_idle(fb, fb + kPixels);
        app.PressDown(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 12);                                  // 深度爬升（未到阈值）
        size_t white_gain = 0;                                   // 黑底上出现的白描边像素
        for (int y = 0; y <= 13; ++y) {
            for (int x = 223; x <= 287; ++x) {                   // B 凸右带（终态凸位）
                const size_t i = static_cast<size_t>(y) * SimApp::kWidth + x;
                if (m_idle[i] == 0 && fb[i] == 255) ++white_gain;
            }
        }
        CHECK(white_gain > 5);                                   // 白描边勾出拱形（黑栏可辨）
        CHECK_EQ_int(DiffBelow(m_idle, 41), 0);
        app.PressUp(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 20);

        // ---- 22.5 固化形态像素特征（43 R4 纪律：形态断言走渲染快照特征）----
        // 白底栏（settings）：黑凸体在带上产生黑像素增益；黑底栏（menu）：白描边增益
        //（22.4 已断言白增益；此处补白底栏黑增益 = 实心黑凸特征）
        app.router().NavigateTo("settings");
        PumpFrames(app, t, 8);
        const std::vector<uint8_t> w_idle(fb, fb + kPixels);
        app.PressDown(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 12);
        size_t black_gain = 0;
        for (int y = 0; y <= 13; ++y) {
            for (int x = 223; x <= 287; ++x) {
                const size_t i = static_cast<size_t>(y) * SimApp::kWidth + x;
                if (w_idle[i] == 255 && fb[i] == 0) ++black_gain;
            }
        }
        CHECK(black_gain > 30);                                  // 实心黑凸体（白底栏自辨）
        app.PressUp(rlcd_ui::Key::kBoot, t);
        PumpFrames(app, t, 20);

        // ---- 22.6 双击反馈（home 页 BOOT 双击 = 全局兜底对话）----
        app.router().NavigateTo("home");
        PumpFrames(app, t, 8);
        const int toggles_before = app.mocks().audio.toggle_count();
        t += 10; app.PressDown(rlcd_ui::Key::kBoot, t);
        t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);
        t += 50; app.PressDown(rlcd_ui::Key::kBoot, t);          // 第二击按下=双击成立
        PumpFrames(app, t, 3);
        CHECK(kfb.plate_visible(rlcd_ui::Key::kBoot));
        CHECK_EQ_str(kfb.plate_text(rlcd_ui::Key::kBoot).c_str(), "CHAT");  // 语义词牌
        CHECK_EQ_int(app.mocks().audio.toggle_count(), toggles_before + 1); // 兜底同瞬执行
        t += 60; app.PressUp(rlcd_ui::Key::kBoot, t);            // 第二击松手
        PumpFrames(app, t, 6);
        // 双击第二击长按抑制：第二击按住远超阈值也不出长按牌（状态机已抑制）——
        // 上一步双击后牌源保持 kDouble 直至过期（宿主 §27 模型级已断言，此处页面级）
        PumpFrames(app, t, 12);
        CHECK(!kfb.plate_visible(rlcd_ui::Key::kBoot));          // 0.5s 过期
        // home 无 KEY 双击声明 → 语义模式下不出牌（凸起脉冲照常）
        t += 10; app.PressDown(rlcd_ui::Key::kUser, t);
        t += 60; app.PressUp(rlcd_ui::Key::kUser, t);
        t += 50; app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 3);
        CHECK(!kfb.plate_visible(rlcd_ui::Key::kUser));          // 未声明 → 无牌
        t += 60; app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 16);
        // 对话演示态收尾（双击 ToggleChat 拉起的脚本对话退回空闲）
        app.mocks().chat.SetState(rlcd_ui::ChatState::kIdle);
        app.mocks().chat.Clear();
        PumpFrames(app, t, 40);

        // ---- 22.7 单一事实源全页审计：提示行 == ComposeHintLine(board 声明) ----
        auto AuditPage = [&](const char* pid, const std::string& hint) {
            rlcd_ui::KeySemantics sem;
            CHECK(rlcd_ui::KeySemanticsBoard::Instance().Get(pid, &sem));
            CHECK_EQ_str(hint.c_str(), rlcd_ui::ComposeHintLine(sem).c_str());
            CHECK(hint.size() <= 66);                            // 5×7 行宽预算
        };
        // 逐页取 chrome 提示行对比（页面类型各异，逐页显式导航 + 读取）
        app.router().NavigateTo("settings"); PumpFrames(app, t, 6);
        AuditPage("settings", app.settings().chrome().hint_text());
        app.router().NavigateTo("worldclock"); PumpFrames(app, t, 6);
        AuditPage("worldclock", app.worldclock().chrome().hint_text());
        app.router().NavigateTo("weather"); PumpFrames(app, t, 6);
        AuditPage("weather", app.weather().chrome().hint_text());
        app.router().NavigateTo("webcfg"); PumpFrames(app, t, 6);
        AuditPage("webcfg", app.webcfg().chrome().hint_text());
        app.router().NavigateTo("calendar"); PumpFrames(app, t, 6);
        AuditPage("calendar", app.calendar().chrome().hint_text());
        app.router().NavigateTo("dayview"); PumpFrames(app, t, 6);
        AuditPage("dayview", app.dayview().chrome().hint_text());
        app.router().NavigateTo("music"); PumpFrames(app, t, 6);
        AuditPage("music", app.music().chrome().hint_text());
        app.router().NavigateTo("recorder"); PumpFrames(app, t, 6);
        AuditPage("recorder", app.recorder().chrome().hint_text());
        app.router().NavigateTo("pomodoro"); PumpFrames(app, t, 6);
        AuditPage("pomodoro", app.pomodoro().chrome().hint_text());
        app.router().NavigateTo("pics"); PumpFrames(app, t, 6);
        AuditPage("pics", app.pics().chrome().hint_text());
        app.router().NavigateTo("home"); PumpFrames(app, t, 6);
        AuditPage("home", app.home().chrome().hint_text());
        app.router().NavigateTo("memo"); PumpFrames(app, t, 6);
        AuditPage("memo", app.memo().chrome().hint_text());
        // menu（自带提示行，非 PageChrome）：board 声明存在且拼装非空
        {
            rlcd_ui::KeySemantics sem;
            CHECK(rlcd_ui::KeySemanticsBoard::Instance().Get("menu", &sem));
            CHECK(!rlcd_ui::ComposeHintLine(sem).empty());
        }

        // ---- 22.8 待删态同源（memo）：牌词 DEL → DELETE + 提示行 == kPendingHint ----
        app.mocks().memo.SetItems({{"甲", false}, {"乙", false}});
        PumpFrames(app, t, 6);
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 22);                                  // KEY 长按 → 进待删
        CHECK_EQ_str(kfb.plate_text(rlcd_ui::Key::kUser).c_str(), "DEL");  // 阈值瞬间=list 语义
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 6);
        CHECK_EQ_str(app.memo().chrome().hint_text().c_str(),
                     rlcd_ui::DeleteRhythm::kPendingHint);       // 待删提示（拼装恒等）
        app.PressDown(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 22);                                  // 再长按 → 确认真删
        CHECK_EQ_str(kfb.plate_text(rlcd_ui::Key::kUser).c_str(), "DELETE");  // 待删态语义
        app.PressUp(rlcd_ui::Key::kUser, t);
        PumpFrames(app, t, 8);
        CHECK_EQ_int(app.mocks().memo.List().size(), 1);         // 真删执行
        CHECK_EQ_str(app.memo().chrome().hint_text().c_str(),
                     rlcd_ui::ComposeHintLine(rlcd_ui::MemoPage::kSem).c_str());  // 回切
        app.mocks().memo.SetItems({});
        PumpFrames(app, t, 20);
        kfb.SetEnabled(false);                                   // 段末回静息（后续段落基线）
    }

    // ========== 23. 工单 53 R2 固化：3×3 九格阵（候选 A 唯一形态）像素特征 ==========
    // 用户 2026-12-19 验收选定候选 A；R1 探索开关（ExtraMetricsStyle 四档/sim 导出/
    // 面板按钮）已按 43 R4 纪律拆除——断言基于终态（启动即终选，无档位分支）。
    {
        // 23.0 注入全数据（含三字段；量级 sane：1013hPa/16km/40%）+ 零新请求基线
        rlcd_ui::WeatherNow w53;
        w53.city = "苏州"; w53.text = "晴"; w53.temp_c = 25.0f; w53.feels_like_c = 24.0f;
        w53.humidity_percent = 55; w53.uv_index = 3; w53.wind_dir = "东南风";
        w53.wind_speed_kmh = 12.0f; w53.sunrise = "06:32"; w53.sunset = "17:45";
        w53.pressure_hpa = 1013; w53.visibility_km = 16; w53.cloud_percent = 40;
        w53.valid = true; w53.icon_code = 100;
        app.mocks().weather.SetNow(w53);
        rlcd_ui::WeatherForecastDay d53;
        d53.year = 2026; d53.month = 12; d53.day = 13;
        d53.temp_min_c = 8.0f; d53.temp_max_c = 15.0f; d53.icon_code = 100;
        d53.text_day = "晴";
        app.mocks().weather.SetForecast({d53});
        std::vector<rlcd_ui::WeatherHour> h53(24);
        for (int i = 0; i < 24; ++i) {
            h53[static_cast<size_t>(i)].hour = i;
            h53[static_cast<size_t>(i)].temp_c = 10.0f;
        }
        h53[12].pop = 40;
        app.mocks().weather.SetHourly(h53);
        const int rc0 = app.mocks().weather.refresh_count();
        app.router().NavigateTo("home");
        PumpFrames(app, t, 12);

        // 23.1 九格终排：观测面三字段短值 + 行4/列3/现象行1 墨迹 + 包围盒互斥
        CHECK_EQ_str(app.home().metric_text(6).c_str(), "1013hPa");
        CHECK_EQ_str(app.home().metric_text(7).c_str(), "16km");
        CHECK_EQ_str(app.home().metric_text(8).c_str(), "40%");
        PixelStats row4 = CountRegion(fb, 200, 114, 302, 130);
        CHECK(row4.black > 20);               // 行4 能见度/云量两格墨迹
        PixelStats pres = CountRegion(fb, 328, 90, 398, 106);
        CHECK(pres.black > 20);               // 行3 列3 气压格（"1013hPa"）
        PixelStats phen9 = CountRegion(fb, 322, 28, 392, 44);
        CHECK(phen9.black > 10);              // 现象让位行1 chip 右侧
        PixelStats gapx = CountRegion(fb, 192, 14, 198, 136);
        CHECK_EQ_int(gapx.black, 0);          // 左列/右区 x 带互斥（包围盒不相交）
        PixelStats gapy = CountRegion(fb, 200, 107, 392, 113);
        CHECK_EQ_int(gapy.black, 0);          // 行3/行4 y 带互斥
        PixelStats bandb = CountRegion(fb, 200, 131, 392, 136);
        CHECK_EQ_int(bandb.black, 0);         // 带高 137 不变（行4 底 y130 + margin 7）

        // 23.2 天气页 = 48 R2 终排零波及（候选 B 未入选）：头部无加行延伸、
        // 折线图 h86 终排（列间隙窄条白底判定 + §21.6 顶点断言同源）
        app.router().NavigateTo("weather");
        PumpFrames(app, t, 45);
        PixelStats headx = CountRegion(fb, 76, 96, 84, 119);
        CHECK_EQ_int(headx.white, 0);         // 头部白底止于 y95（h72 终排）
        // 恒温 hourly（10° 平线）刻度退化居中：h86 几何 = y202 + (2 + 52/2) = 230
        // （加行让位态 h62 会同数据落 242——区分两几何的像素级断言）
        CHECK_EQ_int(app.weather().chart().point_y(12), 230);

        // 23.3 逐项降级：三字段缺 → 行4 左两格隐、范围格列3 不跳（布局不跳动）
        rlcd_ui::WeatherNow w53b = w53;
        w53b.pressure_hpa = -1; w53b.visibility_km = -1; w53b.cloud_percent = -1;
        app.mocks().weather.SetNow(w53b);
        app.router().NavigateTo("home");
        PumpFrames(app, t, 12);
        CHECK(app.home().metric_text(6).empty());
        CHECK(app.home().metric_text(7).empty());
        CHECK(app.home().metric_text(8).empty());
        PixelStats row4_d = CountRegion(fb, 200, 114, 302, 130);
        CHECK_EQ_int(row4_d.black, 0);        // 能见度/云量逐格隐（空串即隐）
        PixelStats range_d = CountRegion(fb, 328, 114, 398, 130);
        CHECK(range_d.black > 20);            // 范围格列3 行4 不跳位
        app.mocks().weather.SetNow(w53);
        PumpFrames(app, t, 12);

        // 23.4 零新增 API 请求：三字段纯只读缓存消费（仍 now/7d/24h 三条周期）
        CHECK_EQ_int(app.mocks().weather.refresh_count(), rc0);
    }

    // ========== 24. 工单 57：数据到达活刷新 + 单端点失败回填（两场景回归） ==========
    // 契约固化（票 57 缺口②）：页面构建早于数据到达时，provider 缓存更新经
    // 页内轮询（home 250ms / weather 1Hz OnRedraw）+ 内容 diff 自动补画上屏，
    // **无需切页重建**；增量重绘与驱逐重建像素级一致（无残影/漏画）；单端点
    // 缺失仅对应区隐藏，回填时成功区像素级零扰动（"成功才覆盖"的渲染侧镜像）。
    // 时钟冻结（1796434800 = 2026-12-05 09:40 CST）：分钟 tick 门控路径不可能
    // 触发——本段任何上屏都只能来自活刷新路径（隔离证明）。
    {
        app.mocks().clock.SetUnixSeconds(1796434800);
        app.mocks().clock.SetTimeSynced(true);
        app.mocks().weather.SetConfigured(true);

        // 数据组（v1 fixture 同场景语义：苏州 2026-12-05 09:30 多云 12°）
        rlcd_ui::WeatherNow n57;
        n57.city = "苏州"; n57.text = "多云"; n57.temp_c = 12.34f; n57.feels_like_c = 4.21f;
        n57.humidity_percent = 100; n57.uv_index = 5; n57.wind_dir = "东北风";
        n57.wind_speed_kmh = 33.012f; n57.sunrise = "06:32"; n57.sunset = "16:51";
        n57.update_time = "09:30"; n57.valid = true; n57.icon_code = 101;
        n57.fetched_unix = 1796434200;  // 09:30 → 冻结钟下恒新鲜
        n57.pressure_hpa = 1018; n57.visibility_km = 25; n57.cloud_percent = 40;
        n57.attribution = "https://developer.qweather.com/attribution.html";
        std::vector<rlcd_ui::WeatherForecastDay> f57(2);
        f57[0].year = 2026; f57[0].month = 12; f57[0].day = 5;
        f57[0].text_day = "多云"; f57[0].temp_max_c = 14.18f; f57[0].temp_min_c = 8.02f;
        f57[0].icon_code = 101;
        f57[1].year = 2026; f57[1].month = 12; f57[1].day = 6;
        f57[1].text_day = "雷阵雨"; f57[1].temp_max_c = 13.4f; f57[1].temp_min_c = -9.44f;
        f57[1].icon_code = 302;
        std::vector<rlcd_ui::WeatherHour> h57(6);
        const float ht[6] = {12.16f, 13.0f, 14.4f, -9.31f, 40.0f, 15.2f};
        const int hp[6] = {0, 10, 20, 80, 0, 100};
        const int hi[6] = {101, 101, 100, 402, -1, -1};
        for (int i = 0; i < 6; ++i) {
            h57[static_cast<size_t>(i)].hour = 10 + i;
            h57[static_cast<size_t>(i)].temp_c = ht[i];
            h57[static_cast<size_t>(i)].pop = hp[i];
            h57[static_cast<size_t>(i)].icon_code = hi[i];
        }

        // ---- 24.1 场景①天气页：构建后数据晚到 → ≤1 tick 活刷新上屏 ----
        rlcd_ui::WeatherNow empty57;  // valid=false（boot 首拉未完成形态）
        app.mocks().weather.SetNow(empty57);
        app.mocks().weather.SetForecast({});
        app.mocks().weather.SetHourly({});
        app.router().NavigateTo("weather");
        PumpFrames(app, t, 45);
        auto& wx57 = app.weather();
        CHECK(wx57.status() == rlcd_ui::WeatherStatus::kNoData);  // 降级空态不白屏
        CHECK(!wx57.chart().visible());                           // 折线图区隐藏
        CHECK(wx57.day_text(0).empty());                          // 预报带文本空
        CHECK(wx57.temps_text(0).empty());
        // 注：fresh-build 引导态存在幽灵数据件（guide_visible_ 默认 true →
        // SetMode(true) 短路，now_block_/列图标以构建默认可见——06 基线即此
        // 外观，t44 起遗留；转换态 guide 才是全隐藏，21.8 断言）。空态像素
        // 断言避开幽灵区，取折线图干净子区 y230..287（引导文案止 y218）。
        const PixelStats chart_empty = CountRegion(fb, 4, 230, 396, 287);
        CHECK_EQ_int(chart_empty.white, 0);
        // 数据到达（fetch 完成注入；冻结钟 → 只能靠活刷新路径上屏）
        app.mocks().weather.SetNow(n57);
        app.mocks().weather.SetForecast(f57);
        app.mocks().weather.SetHourly(h57);
        PumpFrames(app, t, 45);                     // ≈1.5s，无切页无重建
        CHECK(wx57.status() == rlcd_ui::WeatherStatus::kLive);
        CHECK_EQ_str(wx57.temp_text().c_str(), "12°");
        CHECK_EQ_str(wx57.day_text(0).c_str(), "今天");
        CHECK_EQ_str(wx57.day_text(1).c_str(), "明天");
        CHECK_EQ_str(wx57.temps_text(0).c_str(), "14°/8°");
        CHECK(wx57.chart().visible());
        CHECK_EQ_str(wx57.ftext(1).c_str(), "雷阵雨");
        const PixelStats chart_full = CountRegion(fb, 4, 230, 396, 287);
        CHECK(chart_full.white > 200);              // 折线图区回填（线+标签+柱墨迹）
        // 增量重绘 == 驱逐重建：像素级一致（活刷新无残影/漏画）
        const std::vector<uint8_t> live57(fb, fb + kPixels);
        app.router().NavigateTo("menu");
        PumpFrames(app, t, 4);
        app.router().NavigateTo("weather");
        PumpFrames(app, t, 45);
        CHECK(live57 == std::vector<uint8_t>(fb, fb + kPixels));

        // ---- 24.2 场景②：单端点缺失→该区隐藏；回填→成功区像素级零扰动 ----
        // hourly 缺失（= hourly 端点失败退避窗形态；current/daily 成功区在显）
        app.mocks().weather.SetHourly({});
        PumpFrames(app, t, 45);
        CHECK(!wx57.chart().visible());
        const PixelStats head_b = CountRegion(fb, 0, 24, 399, 95);
        const PixelStats band_b = CountRegion(fb, 0, 98, 399, 199);
        // 重试轮回填：hourly 到达 → 折线图区亮起，头部/预报带逐像素不变
        app.mocks().weather.SetHourly(h57);
        PumpFrames(app, t, 45);
        CHECK(wx57.chart().visible());
        const PixelStats head_a = CountRegion(fb, 0, 24, 399, 95);
        const PixelStats band_a = CountRegion(fb, 0, 98, 399, 199);
        CHECK_EQ_int(head_a.black, head_b.black);   // 成功区零扰动（头部）
        CHECK_EQ_int(band_a.black, band_b.black);   // 成功区零扰动（预报带）
        // daily 缺失→回填 同款（预报带区隔离；hourly 缓存在 → 折线图独立于 daily）
        app.mocks().weather.SetForecast({});
        PumpFrames(app, t, 45);
        CHECK(wx57.chart().visible());              // 折线图不受 daily 缺失扰动
        const PixelStats head_b2 = CountRegion(fb, 0, 24, 399, 95);
        app.mocks().weather.SetForecast(f57);
        PumpFrames(app, t, 45);
        CHECK_EQ_str(wx57.day_text(0).c_str(), "今天");
        const PixelStats head_a2 = CountRegion(fb, 0, 24, 399, 95);
        CHECK_EQ_int(head_a2.black, head_b2.black);
        // 等值数据重复注入：内容 diff → 全帧字节级零变化（"文本不变不写"的
        // sim 等价面 = 活刷新不制造无谓脏区/整屏推送）
        const std::vector<uint8_t> steady57(fb, fb + kPixels);
        app.mocks().weather.SetNow(n57);
        app.mocks().weather.SetForecast(f57);
        app.mocks().weather.SetHourly(h57);
        PumpFrames(app, t, 45);
        CHECK(steady57 == std::vector<uint8_t>(fb, fb + kPixels));

        // ---- 24.3 场景①主页侧：空缓存构建 → 数据到达 ≤250ms 轮询回填九格阵 ----
        app.mocks().weather.SetNow(empty57);
        app.mocks().weather.SetForecast({});
        app.mocks().weather.SetHourly({});
        app.router().NavigateTo("home");
        PumpFrames(app, t, 12);
        auto& home57 = app.home();
        CHECK(home57.metric_text(0).empty());       // 体感格空（无数据态）
        CHECK(home57.metric_text(1).empty());
        CHECK(home57.sun_text().empty());           // 日出落行隐藏
        app.mocks().weather.SetNow(n57);
        app.mocks().weather.SetForecast(f57);
        app.mocks().weather.SetHourly(h57);
        PumpFrames(app, t, 12);                     // ≈400ms：跨一个 250ms 轮询拍
        CHECK_EQ_str(home57.metric_text(0).c_str(), "4°");      // 体感
        CHECK_EQ_str(home57.metric_text(1).c_str(), "100%");    // 湿度
        CHECK_EQ_str(home57.metric_text(2).c_str(), "UV5");     // UV（v1 current 直填）
        CHECK_EQ_str(home57.metric_text(3).c_str(), "NE33");    // 风（罗盘缩写+取整）
        CHECK_EQ_str(home57.metric_text(4).c_str(), "100%");    // pop 当日峰值
        CHECK_EQ_str(home57.metric_text(5).c_str(), "8°/14°");  // 今日温度范围
        CHECK_EQ_str(home57.metric_text(6).c_str(), "1018hPa"); // 工单 53 三字段
        CHECK_EQ_str(home57.metric_text(7).c_str(), "25km");
        CHECK_EQ_str(home57.metric_text(8).c_str(), "40%");
        CHECK_EQ_str(home57.sun_text().c_str(), "↑06:32 ↓16:51");
        // 归属行门控联动（票 59 R4 契约在活刷新路径同样成立）
        CHECK(home57.chrome().attribution_visible());
    }

    // ---------- 25. 英语打卡（M1）：打开即学 / 选答反馈 / 完成打卡 / 跨日 / 时间未同步 ----------
    {
        constexpr int64_t kDec28 = 1798430400;  // 2026-12-28 04:00 UTC = 12:00 CST-8
        constexpr int64_t kDec29 = 1798516800;  // 2026-12-29 12:00 CST-8
        const int day1 = rlcd_ui::EnglishLearningEngine::DayNumber(2026, 12, 28);
        app.mocks().clock.SetUnixSeconds(kDec28);
        app.mocks().clock.SetTimeSynced(true);
        app.mocks().english.ResetAll();
        app.router().NavigateTo("english");
        PumpFrames(app, t, 12);
        auto& ep = app.english();
        CHECK(app.router().current_page() == &ep);
        CHECK(ep.available());
        CHECK(ep.phase() == rlcd_ui::EnglishPhase::kStudy);
        CHECK_EQ_str(ep.meta_text().c_str(), "新词学习 · 3年级 · 1/5");
        CHECK_EQ_str(ep.word_text().c_str(), "apple");
        CHECK(ep.detail_text().find("苹果") != std::string::npos);
        CHECK(ep.detail_text().find("I eat an apple every day.") != std::string::npos);
        CHECK(ep.prompt_text().empty());
        CHECK(ep.status_text().empty());
        for (int i = 0; i < 3; ++i) CHECK(!ep.option_visible(i));
        CHECK_EQ_str(ep.hint_text().c_str(),
                     rlcd_ui::ComposeHintLine(rlcd_ui::EnglishPage::kSemStudy).c_str());
        PixelStats e_all = Count(fb, kPixels);
        CHECK_EQ_int(e_all.other, 0);
        CHECK(e_all.white > 1000);
        CHECK_EQ_int(app.menu().model().count(), 13);
        CHECK_EQ_str(app.menu().model().At(12).page_id.c_str(), "english");
        CHECK(app.menu().model().At(12).enabled);
        SaveEnglishShot("english_study.png", fb);

        // 学习卡 -> 小测（打开即学后唯一一次长按 K）
        LongPress(app, t, rlcd_ui::Key::kUser);
        CHECK(ep.phase() == rlcd_ui::EnglishPhase::kQuiz);
        CHECK(ep.meta_text().find("词义选择") != std::string::npos);
        CHECK(ep.meta_text().find("3年级") != std::string::npos);
        CHECK(ep.meta_text().find("1/5") != std::string::npos);
        CHECK_EQ_str(ep.word_text().c_str(), "apple");
        CHECK(ep.prompt_text().empty());
        CHECK(ep.option_visible(0) && ep.option_visible(1) && ep.option_visible(2));
        CHECK(ep.option_text(0).rfind("1. ", 0) == 0);
        CHECK(ep.option_text(1).rfind("2. ", 0) == 0);
        CHECK(ep.option_text(2).rfind("3. ", 0) == 0);
        CHECK_EQ_int(ep.selected(), 0);
        CHECK(ep.option_inverted(0));
        CHECK(!ep.option_inverted(1));
        CHECK(!ep.option_inverted(2));
        CHECK_EQ_str(ep.hint_text().c_str(),
                     rlcd_ui::ComposeHintLine(rlcd_ui::EnglishPage::kSemQuiz).c_str());
        PixelStats row0 = CountRegion(fb, 24, 156, 376, 178);
        PixelStats row1 = CountRegion(fb, 24, 190, 376, 212);
        CHECK(row0.white > row0.black * 2);  // 选中行：白底黑字
        CHECK(row1.black > row1.white * 2);  // 未选中行：黑底白字

        // 短按 B/K 选项环绕与选中反白跟随
        ShortPress(app, t, rlcd_ui::Key::kBoot);
        CHECK_EQ_int(ep.selected(), 1);
        CHECK(ep.option_inverted(1) && !ep.option_inverted(0));
        ShortPress(app, t, rlcd_ui::Key::kUser);
        CHECK_EQ_int(ep.selected(), 0);
        ShortPress(app, t, rlcd_ui::Key::kUser);
        CHECK_EQ_int(ep.selected(), 2);
        ShortPress(app, t, rlcd_ui::Key::kBoot);
        CHECK_EQ_int(ep.selected(), 0);
        SaveEnglishShot("english_quiz.png", fb);

        // 答错 -> 反馈（不显示选项；提示当天再练；不打卡）
        const int ci = app.mocks().english.View(day1).task.correct_index;
        CHECK(ci >= 0 && ci < 3);
        const int wrong = (ci + 1) % 3;
        for (int guard = 0; ep.selected() != wrong && guard < 4; ++guard) {
            ShortPress(app, t, rlcd_ui::Key::kBoot);
        }
        CHECK_EQ_int(ep.selected(), wrong);
        LongPress(app, t, rlcd_ui::Key::kUser);
        CHECK(ep.phase() == rlcd_ui::EnglishPhase::kFeedback);
        CHECK(ep.meta_text().find("再想一想") != std::string::npos);
        CHECK(ep.detail_text().find("正确答案：") != std::string::npos);
        CHECK(ep.detail_text().find("已加入今天稍后再练") != std::string::npos);
        for (int i = 0; i < 3; ++i) CHECK(!ep.option_visible(i));
        CHECK(ep.prompt_text().empty());
        CHECK_EQ_str(ep.hint_text().c_str(),
                     rlcd_ui::ComposeHintLine(rlcd_ui::EnglishPage::kSemFeedback).c_str());
        CHECK(!app.mocks().english.Progress(day1).today_checked);
        SaveEnglishShot("english_feedback.png", fb);

        // 继续 -> 第 2 题学习卡（仍是新词；total 因 retry 变 6）
        LongPress(app, t, rlcd_ui::Key::kUser);
        CHECK(ep.phase() == rlcd_ui::EnglishPhase::kStudy);
        CHECK_EQ_str(ep.word_text().c_str(), "banana");
        CHECK(ep.meta_text().find("2/6") != std::string::npos);

        // 用页面按键走完剩余任务（全部选对；末尾 cloze retry 也选对）
        int guard = 0;
        while (ep.phase() != rlcd_ui::EnglishPhase::kDone && guard++ < 80) {
            if (ep.phase() == rlcd_ui::EnglishPhase::kStudy) {
                LongPress(app, t, rlcd_ui::Key::kUser);
            } else if (ep.phase() == rlcd_ui::EnglishPhase::kQuiz) {
                const rlcd_ui::EnglishSnapshot v = app.mocks().english.View(day1);
                CHECK_EQ_int(ep.selected(), 0);
                const int target = v.task.correct_index;
                CHECK(target >= 0 && target < 3);
                for (int g2 = 0; ep.selected() != target && g2 < 4; ++g2) {
                    ShortPress(app, t, rlcd_ui::Key::kBoot);
                }
                LongPress(app, t, rlcd_ui::Key::kUser);
                CHECK(ep.phase() == rlcd_ui::EnglishPhase::kFeedback);
            } else if (ep.phase() == rlcd_ui::EnglishPhase::kFeedback) {
                LongPress(app, t, rlcd_ui::Key::kUser);
            }
        }
        CHECK(guard < 80);
        CHECK(ep.phase() == rlcd_ui::EnglishPhase::kDone);
        CHECK_EQ_str(ep.meta_text().c_str(), "今日完成 · 3年级");
        CHECK_EQ_str(ep.word_text().c_str(), "DONE");
        CHECK(ep.detail_text().find("连续 1 天") != std::string::npos);
        CHECK(ep.detail_text().find("累计 1 天") != std::string::npos);
        CHECK(ep.detail_text().find("今日完成 6/6 题") != std::string::npos);
        CHECK_EQ_str(ep.hint_text().c_str(),
                     rlcd_ui::ComposeHintLine(rlcd_ui::EnglishPage::kSemDone).c_str());
        CHECK_EQ_int(app.mocks().english.Progress(day1).total_days, 1);
        CHECK_EQ_int(app.mocks().english.Progress(day1).streak, 1);
        CHECK(app.mocks().english.Progress(day1).today_checked);
        PixelStats d_all = Count(fb, kPixels);
        CHECK_EQ_int(d_all.other, 0);
        SaveEnglishShot("english_done.png", fb);

        // 同日重新进入：保持完成态、不重复打卡
        app.router().NavigateTo("menu");
        PumpFrames(app, t, 6);
        app.router().NavigateTo("english");
        PumpFrames(app, t, 12);
        CHECK(ep.phase() == rlcd_ui::EnglishPhase::kDone);
        CHECK_EQ_int(app.mocks().english.Progress(day1).total_days, 1);
        CHECK_EQ_int(app.mocks().english.Progress(day1).streak, 1);

        // 时间未同步：只显示提示；不崩溃、不调用 store、不改变打卡
        app.mocks().clock.SetTimeSynced(false);
        PumpFrames(app, t, 15);
        CHECK(!ep.available());
        CHECK_EQ_str(ep.meta_text().c_str(), "英语打卡");
        CHECK(ep.prompt_text().find("时间未同步") != std::string::npos);
        CHECK_EQ_str(ep.hint_text().c_str(),
                     rlcd_ui::ComposeHintLine(rlcd_ui::EnglishPage::kSemUnavailable).c_str());
        for (int i = 0; i < 3; ++i) CHECK(!ep.option_visible(i));
        CHECK_EQ_int(app.mocks().english.Progress(day1).total_days, 1);
        SaveEnglishShot("english_time_unsynced.png", fb);

        // 时间恢复 -> 回到完成态
        app.mocks().clock.SetTimeSynced(true);
        PumpFrames(app, t, 15);
        CHECK(ep.available());
        CHECK(ep.phase() == rlcd_ui::EnglishPhase::kDone);

        // 跨日：新一天 5 新词 + 3 到期复习 = 8；打开即显示第一张新词卡 egg
        app.mocks().clock.SetUnixSeconds(kDec29);
        PumpFrames(app, t, 15);
        const int day2 = rlcd_ui::EnglishLearningEngine::DayNumber(2026, 12, 29);
        CHECK(ep.available());
        CHECK(ep.phase() == rlcd_ui::EnglishPhase::kStudy);
        CHECK_EQ_int(app.mocks().english.Progress(day2).today_total, 8);
        CHECK_EQ_str(ep.meta_text().c_str(), "新词学习 · 3年级 · 1/8");
        CHECK_EQ_str(ep.word_text().c_str(), "egg");
        CHECK(!app.mocks().english.Progress(day2).today_checked);
        SaveEnglishShot("english_next_day.png", fb);

        // BOOT 长按（全局兜底）回主菜单
        LongPress(app, t, rlcd_ui::Key::kBoot);
        CHECK(app.router().current_page() == &app.menu());
    }

    std::printf("sim render tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
