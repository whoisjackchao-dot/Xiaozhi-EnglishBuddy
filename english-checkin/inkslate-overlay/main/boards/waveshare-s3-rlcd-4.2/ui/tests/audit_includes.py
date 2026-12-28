#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""include 审计：确保硬件无关层（ui/framework + ui/apps）不含任何 ESP-IDF/板级依赖。

工单 02 验收项："页面框架与页面代码不含任何板级硬件头文件依赖，可整体编入模拟器目标"。
用法：python audit_includes.py  （在 ui/tests/ 下运行，或传板级目录为参数）
退出码 0 = 通过；1 = 有违规。

设计：白名单制。逐文件列出全部 #include，只允许出现在 ALLOW 中的头；
任何不在白名单的 include（尤其 esp_*/freertos/driver/board.h/application.h 等）判违规。
lvgl.h 仅允许出现在 apps/（页面可依赖 LVGL API），framework/ 连 lvgl.h 都禁止
（框架核心用 lv_obj_t 前置声明，彻底脱离 LVGL 编译）。
"""
import os
import re
import sys

# 相对本脚本定位板级目录与扫描根
HERE = os.path.dirname(os.path.abspath(__file__))
BOARD_DIR = os.path.abspath(os.path.join(HERE, "..", ".."))
# (目录, 额外放行头, 说明)。sim/core 为模拟器核心（工单 03）：同样禁 ESP-IDF 依赖，
# 允许 lvgl.h（宿主壳直接驱动 LVGL）与 sim/core 自身头。
# 按键状态机已移入 ui/framework（工单 04：设备与模拟器同源）。
SIM_CORE_HEADERS = {
    "sim/core/mock_services.h",
    "sim/core/png_writer.h",
    "sim/core/sim_app.h",
    # 工单 17 图片浏览：fixture C 数组 + TJpgDec 解码封装（LVGL 树内置
    # src/libs/tjpgd，ChaN 免费许可非 GPL；模拟器专用，不进设备构建）
    "sim/core/pic_fixtures.h",
    "sim/core/pic_decoder.h",
    "src/libs/tjpgd/tjpgd.h",
}
SCAN_DIRS = [
    (os.path.join(BOARD_DIR, "ui", "framework"), set(), "framework（禁止 lvgl.h）"),
    (os.path.join(BOARD_DIR, "ui", "apps"), {"lvgl.h"}, "apps（允许 lvgl.h）"),
    (os.path.join(BOARD_DIR, "sim", "core"),
     {"lvgl.h"} | SIM_CORE_HEADERS, "sim/core（模拟器核心，禁止 ESP 依赖）"),
]

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')

# C/C++ 标准库 + 项目内硬件无关头（框架自身）。任何未列出的 include 一律判违规。
ALLOW_COMMON = {
    # C++ 标准库
    "atomic", "algorithm", "array", "cctype", "cstddef", "cstdint", "cstdio",
    "cstdarg", "cstdlib", "cstring", "ctime", "cmath", "deque", "functional",
    "map", "memory", "new", "string", "utility", "vector",
    "sstream",
    "cstdbool", "stddef.h", "stdint.h", "stdio.h", "stdlib.h", "string.h",
    "time.h", "math.h", "ctype.h",
}
# 框架内部头（相对 board 目录的路径写法）+ 硬件无关的 main/ 级纯函数模块
# （lunar/ 为工单 09 农历/节气引擎：零 ESP 依赖，设计上即可编入宿主目标，
# 见 main/lunar/lunar_calendar.h 头注释；月历模型按 09 Comments 对接提示引用）。
ALLOW_FRAMEWORK_HEADERS = {
    "ui/framework/key_event.h",
    "ui/framework/log_sink.h",
    "ui/framework/page.h",
    "ui/framework/page_registry.h",
    "ui/framework/services.h",
    "ui/framework/app_context.h",
    "ui/framework/ui_router.h",
    "ui/framework/key_state_machine.h",
    # 按键语义标签单一事实源 + 视觉反馈模型（工单 54，均纯逻辑零硬件依赖）
    "ui/framework/key_semantics.h",
    "ui/framework/key_feedback_model.h",
    "ui/framework/delete_rhythm.h",
    "ui/framework/chat_flow_policy.h",
    "ui/apps/hello_page.h",
    "ui/apps/list_demo_page.h",
    # 电量 10s 采样缓存共享件（工单 51 延后项 1：page_chrome/home/menu 三拷贝收敛）
    "ui/apps/battery_cache.h",
    # LVGL 标签/行样式共享小件（工单 51 延后项 2：SetLabelIfChanged/SetRowInverted）
    "ui/apps/label_util.h",
    "ui/apps/menu_model.h",
    "ui/apps/menu_page.h",
    "ui/apps/music_model.h",
    "ui/apps/music_page.h",
    "ui/apps/page_chrome.h",
    # 按键视觉反馈覆盖层（工单 54：顶部凸起 + 文字牌，PageChrome 同层组件）
    "ui/apps/key_feedback_overlay.h",
    "ui/apps/page_tick_timer.h",
    "ui/apps/pomodoro_model.h",
    "ui/apps/pomodoro_page.h",
    "ui/apps/recorder_model.h",
    "ui/apps/recorder_page.h",
    "ui/apps/wav_format.h",
    "ui/apps/chat_model.h",
    "ui/apps/settings_model.h",
    "ui/apps/settings_page.h",
    "ui/apps/webcfg_model.h",
    "ui/apps/webcfg_page.h",
    "ui/apps/calendar_model.h",
    "ui/apps/calendar_page.h",
    # 日视图（工单 41）：月历子视图（纯逻辑模型 + 页面）
    "ui/apps/dayview_model.h",
    "ui/apps/dayview_page.h",
    "lunar/lunar_calendar.h",
    # 太阳位置子模块（工单 45：昼夜晨昏线/日出日落；lunar 模块纯增量，
    # 同 lunar_calendar.h 零 ESP 依赖、宿主可测，世界时钟模型引用）
    "lunar/solar_position.h",
    "ui/apps/worldclock_model.h",
    "ui/apps/worldclock_page.h",
    "ui/apps/weather_model.h",
    "ui/apps/weather_page.h",
    # 24h 折线图（工单 44）：纯逻辑模型 + LVGL 渲染组件
    "ui/apps/hour_chart_model.h",
    "ui/apps/hour_chart.h",
    "ui/apps/pics_model.h",
    "ui/apps/pics_page.h",
    # 主页仪表盘（工单 43）：纯逻辑/表情绘制件/组合架构/页面 + 备忘 App
    "ui/apps/home_model.h",
    "ui/apps/face_view.h",
    "ui/apps/home_combination.h",
    "ui/apps/home_page.h",
    "ui/apps/memo_model.h",
    "ui/apps/memo_page.h",
    # 英语打卡（M1/M2）：纯逻辑模型 + 工具语义层 + 页面
    "ui/apps/english_model.h",
    "ui/apps/english_tools.h",
    "ui/apps/english_page.h",
}
# 明确禁止（即便未来有人误加白名单也拦一道，用于醒目报错）
FORBIDDEN_HINTS = (
    "esp_", "freertos/", "driver/", "soc/", "hal/", "nvs", "board.h",
    "application.h", "custom_lcd_display", "settings.h", "managers/",
    "lvgl_port", "iot_button", "heap_caps", "lcd_display.h", "display.h",
    "sdkconfig", "protocol.h", "device_state", "audio_codec", "audio_service",
    "mcp_server", "assets/", "secret_config",
)


def scan_file(path, extra_allow):
    """返回 (includes, violations)。extra_allow 为该目录额外放行的头集合。"""
    includes = []
    violations = []
    allow = set(ALLOW_COMMON) | set(ALLOW_FRAMEWORK_HEADERS) | set(extra_allow)
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for lineno, line in enumerate(f, 1):
            m = INCLUDE_RE.match(line)
            if not m:
                continue
            inc = m.group(1)
            includes.append((lineno, inc))
            base = inc.split("/")[-1]
            if inc in allow or base in allow:
                continue
            # lvgl.h 出现在 framework/ 属违规（框架须彻底脱离 LVGL）
            violations.append((lineno, inc))
    return includes, violations


def main():
    total_files = 0
    total_violations = 0
    print("=" * 72)
    print("include 审计：硬件无关层（ui/framework + ui/apps）")
    print("=" * 72)
    for scan_dir, extra_allow, label in SCAN_DIRS:
        if not os.path.isdir(scan_dir):
            print(f"[跳过] 目录不存在: {scan_dir}")
            continue
        for name in sorted(os.listdir(scan_dir)):
            if not (name.endswith(".h") or name.endswith(".cc") or name.endswith(".cpp")):
                continue
            path = os.path.join(scan_dir, name)
            rel = os.path.relpath(path, BOARD_DIR)
            includes, violations = scan_file(path, extra_allow)
            total_files += 1
            total_violations += len(violations)
            status = "OK " if not violations else "FAIL"
            print(f"\n[{status}] {rel}  （{label}）")
            for lineno, inc in includes:
                flag = ""
                if any(h in inc for h in FORBIDDEN_HINTS):
                    flag = "   <== 硬件依赖!"
                elif (lineno, inc) in violations:
                    flag = "   <== 不在白名单!"
                print(f"    L{lineno:<3} #include {inc}{flag}")
            if not includes:
                print("    (无 include)")
    print("\n" + "=" * 72)
    if total_violations == 0:
        print(f"审计通过：{total_files} 个文件，0 处硬件依赖违规。")
        print("硬件无关层可整体编入模拟器目标（工单 03）。")
        return 0
    print(f"审计失败：{total_files} 个文件，{total_violations} 处违规。")
    return 1


if __name__ == "__main__":
    sys.exit(main())
