# RLCD 模拟器构建（工单 03）——WASM(Emscripten) / 原生窗口(MinGW) / 宿主测试三目标。
#
# 不进 idf.py 构建（main/CMakeLists.txt 的 GLOB 不感知本目录）。
#
# 用法（推荐经 build_wasm.ps1 / run_sim_tests.ps1 包装）：
#   WASM：emcmake cmake -B build/wasm -G Ninja && cmake --build build/wasm
#   测试：cmake -B build/native -G "MinGW Makefiles" && cmake --build build/native --target rlcd_sim_tests
#
# 参数（外部 LVGL/字体源，worktree 无 managed_components 时指向主检出）：
#   -DRLCD_LVGL_SRC=<path to lvgl__lvgl>    默认：本仓库 managed_components，回退主检出
#   -DRLCD_FONTS_SRC=<path to 78__xiaozhi-fonts>  同上
cmake_minimum_required(VERSION 3.16)
project(rlcd_sim C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

get_filename_component(RLCD_BOARD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(RLCD_REPO_DIR "${RLCD_BOARD_DIR}/../../.." ABSOLUTE)

# ---- 外部源：LVGL（gitignored managed_components，参数化 + 仓库相对路径）----
# 47 R3 B6：xiaozhi-fonts 的 PuHui 家族 sim 依赖解除（全 UI 零 PuHui）；
# emoji_*_32 编译期数组仍编（mock_services 情绪→表情表契约，真机走 theme 集合）。
if(NOT RLCD_LVGL_SRC)
    set(RLCD_LVGL_SRC "${RLCD_REPO_DIR}/managed_components/lvgl__lvgl")
endif()
if(NOT RLCD_FONTS_SRC)
    set(RLCD_FONTS_SRC "${RLCD_REPO_DIR}/managed_components/78__xiaozhi-fonts")
endif()
if(NOT EXISTS "${RLCD_LVGL_SRC}/lvgl.h")
    message(FATAL_ERROR "LVGL 源未找到：${RLCD_LVGL_SRC}（-DRLCD_LVGL_SRC=... 指定）")
endif()
if(NOT EXISTS "${RLCD_FONTS_SRC}/src/emoji")
    message(FATAL_ERROR "xiaozhi-fonts 未找到：${RLCD_FONTS_SRC}（-DRLCD_FONTS_SRC=... 指定）")
endif()
message(STATUS "LVGL_SRC  = ${RLCD_LVGL_SRC}")
message(STATUS "FONTS_SRC = ${RLCD_FONTS_SRC}")

# ---- LVGL 9.4（与设备同一份源码；配置走 sim/lv_conf.h，对齐清单见该文件）----
file(GLOB_RECURSE RLCD_LVGL_SOURCES "${RLCD_LVGL_SRC}/src/*.c")
add_library(lvgl_sim STATIC ${RLCD_LVGL_SOURCES})
target_include_directories(lvgl_sim PUBLIC
    "${RLCD_LVGL_SRC}"
    "${RLCD_LVGL_SRC}/.."
    "${CMAKE_CURRENT_SOURCE_DIR}")   # lv_conf.h（LV_CONF_INCLUDE_SIMPLE 经 include 路径查找）
target_compile_definitions(lvgl_sim PUBLIC LV_CONF_INCLUDE_SIMPLE)
if(MSVC)
    target_compile_options(lvgl_sim PRIVATE /W3)
else()
    target_compile_options(lvgl_sim PRIVATE -Wno-unused-function -Wno-unused-variable)
endif()

# ---- 模拟器核心：ui/framework + ui/apps + sim/core + 板级字体（全部与真机同源）----
file(GLOB RLCD_EMOJI_32_SOURCES "${RLCD_FONTS_SRC}/src/emoji/emoji_*_32.c")
add_library(sim_core STATIC
    "${RLCD_BOARD_DIR}/ui/framework/page_registry.cc"
    "${RLCD_BOARD_DIR}/ui/framework/ui_router.cc"
    "${RLCD_BOARD_DIR}/ui/framework/key_state_machine.cc"
    "${RLCD_BOARD_DIR}/ui/framework/key_semantics.cc"
    "${RLCD_BOARD_DIR}/ui/framework/key_feedback_model.cc"
    "${RLCD_BOARD_DIR}/ui/framework/delete_rhythm.cc"
    "${RLCD_BOARD_DIR}/ui/framework/chat_flow_policy.cc"
    "${RLCD_BOARD_DIR}/ui/apps/hello_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/list_demo_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/page_chrome.cc"
    # 按键视觉反馈覆盖层（工单 54）：顶部凸起 + 长按/双击文字牌（与真机同源）
    "${RLCD_BOARD_DIR}/ui/apps/key_feedback_overlay.cc"
    "${RLCD_BOARD_DIR}/ui/apps/menu_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/menu_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/music_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/music_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/pomodoro_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/pomodoro_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/recorder_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/wav_format.cc"
    "${RLCD_BOARD_DIR}/ui/apps/recorder_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/chat_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/settings_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/settings_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/webcfg_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/webcfg_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/calendar_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/calendar_page.cc"
    # 日视图（工单 41）：Outlook 风格单日时间线（与真机同一份源码）
    "${RLCD_BOARD_DIR}/ui/apps/dayview_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/dayview_page.cc"
    # 农历/节气引擎（工单 09，main/lunar）：硬件无关纯函数，宿主/设备同源
    "${RLCD_BOARD_DIR}/../../lunar/lunar_calendar.cc"
    # 太阳位置子模块（工单 45：昼夜晨昏线/日出日落，lunar 纯增量）
    "${RLCD_BOARD_DIR}/../../lunar/solar_position.cc"
    "${RLCD_BOARD_DIR}/ui/apps/worldclock_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/worldclock_page.cc"
    "${RLCD_BOARD_DIR}/ui/apps/weather_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/weather_page.cc"
    # 24h 温度/降水折线图（工单 44）：纯逻辑模型 + LVGL 渲染组件（与真机同一份源码）
    "${RLCD_BOARD_DIR}/ui/apps/hour_chart_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/hour_chart.cc"
    # 图片浏览（工单 17）：纯逻辑模型 + 页面（与真机同一份源码）
    "${RLCD_BOARD_DIR}/ui/apps/pics_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/pics_page.cc"
    # 主页仪表盘（工单 43）：纯逻辑 + Grok 风表情绘制件 + 组合架构 + 页面
    "${RLCD_BOARD_DIR}/ui/apps/home_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/face_view.cc"
    "${RLCD_BOARD_DIR}/ui/apps/home_combination.cc"
    "${RLCD_BOARD_DIR}/ui/apps/home_page.cc"
    # 备忘 App（工单 43）：纯逻辑 + 列表页
    "${RLCD_BOARD_DIR}/ui/apps/memo_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/memo_page.cc"
    # 英语打卡（M1/M2）：纯逻辑 + 工具语义 + 页面（与真机同源）
    "${RLCD_BOARD_DIR}/ui/apps/english_model.cc"
    "${RLCD_BOARD_DIR}/ui/apps/english_tools.cc"
    "${RLCD_BOARD_DIR}/ui/apps/english_page.cc"
    "${RLCD_BOARD_DIR}/assets/map/ui_img_world_map.c"
    # 天气 App 点阵图标（工单 12，生成脚本 scripts/generate_weather_icons.py；
    # *_inv = 反色变体，工单 44 天气页反色状态栏区白底用）
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_clear.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_partly.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_overcast.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_rain.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_snow.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_fog.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_clear_inv.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_partly_inv.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_overcast_inv.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_rain_inv.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_snow_inv.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_fog_inv.c"
    # 主页反色时钟带（工单 43 R2 方案 B/C）：黑形白底天气图标变体
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_weather_inv.c"
    # 主菜单图标（工单 35：12 App + 通用兜底，各双尺寸 A8；生成脚本
    # scripts/generate_menu_icons.py）+ 状态栏 WiFi 图标 + 滑动进度点行
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_chat.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_weather.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_worldclock.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_calendar.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_music.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_pomodoro.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_recorder.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_pics.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_settings.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_hello.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_listdemo.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_webcfg.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_app.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_wifi.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_menu_dots.c"
    # PageChrome 反色状态栏图标（工单 46）：24×24 RGB565 黑-on-白，天然适配白底反色栏。
    # WiFi 三态（off/low/good）+ 电池四态（low/medium/full/charging，充电内嵌闪电）。
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_wifi.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_wifi_low.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_wifi_off.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_battery_full.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_battery_medium.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_battery_low.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_battery_charging.c"
    # 世界时钟出/落/昼长小图标（工单 45 R2：12×10 白-on-黑；生成脚本
    # scripts/generate_wc_sun_icons.py）
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_wc_sunrise.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_wc_sunset.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_wc_daylen.c"
    # 天气信息头部指标小图标（工单 48 R2：12×10 黑-on-白；日出/日落按指标图标
    # 风格重设计 + 湿度/UV/风；生成脚本 scripts/generate_metric_icons.py，
    # 经 generate_weather_icons.py emit_c(inverted=True) 管线）
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_sunrise_inv.c"
    "${RLCD_BOARD_DIR}/assets/weather/ui_img_sunset_inv.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_met_humidity_inv.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_met_uv_inv.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_met_wind_inv.c"
    # 主页 b2 图标状态行（工单 43）：20×20 A8 ×10 符号（WiFi 三态/电池四态/
    # 录音/Web 服务/番茄钟；生成脚本 scripts/generate_menu_icons.py）
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_status_icons.c"
    # 主页横幅指标格 12×10 黑-on-白（工单 52：体感温度计/降水伞新增 + 昼长跨度
    # 反色变体；湿度/UV/风 = 48 先例；生成脚本 scripts/generate_metric_icons.py）
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_met_feels_inv.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_met_pop_inv.c"
    "${RLCD_BOARD_DIR}/assets/icons/ui_img_wc_daylen_inv.c"
# 工单 53：气压/能见度/云量三新图标（generate_metric_icons.py 黑-on-白管线）
"${RLCD_BOARD_DIR}/assets/icons/ui_img_met_pressure_inv.c"
"${RLCD_BOARD_DIR}/assets/icons/ui_img_met_vis_inv.c"
"${RLCD_BOARD_DIR}/assets/icons/ui_img_met_cloud_inv.c"
    # 底部提示行 5×7 单像素笔画 ASCII 字体（工单 35，scripts/generate_hint_font.py）
    "${RLCD_BOARD_DIR}/assets/fonts/font_hint_5x7.c"
    # GNU Unifont 16 全局子集 1bpp 字体（工单 47 R1：ASCII+增补+GB2312 一级∪UI
    # 补字 3763 全角；scripts/generate_unifont_glyphs.py；来源/许可 assets/unifont/）。
    # 45 font_wc_uni16 / 47R0 font_uni16_set 闭集资产已退役合并入本资产。
    # 47 R4（用户批注回退 B5）：大字号恢复板级 alibaba 资产（小字域仍全 Unifont）
    "${RLCD_BOARD_DIR}/assets/fonts/alibaba_puhui_48.c"
    "${RLCD_BOARD_DIR}/assets/fonts/alibaba_black_64.c"
    "${RLCD_BOARD_DIR}/assets/fonts/font_uni16_global.c"
    "${RLCD_BOARD_DIR}/assets/fonts/font_uni_d32_temp.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/core/mock_services.cc"
    "${CMAKE_CURRENT_SOURCE_DIR}/core/sim_app.cc"
    "${CMAKE_CURRENT_SOURCE_DIR}/core/png_writer.cc"
    # 图片浏览 Mock 数据源 + TJpgDec 解码（工单 17；fixture 为生成脚本产物，
    # TJpgDec = LVGL 树内 src/libs/tjpgd，需 lv_conf.h LV_USE_TJPGD=1）
    "${CMAKE_CURRENT_SOURCE_DIR}/core/pic_fixtures.cc"
    "${CMAKE_CURRENT_SOURCE_DIR}/core/pic_decoder.cc"
    ${RLCD_EMOJI_32_SOURCES})
    # 47 R3 B6：PuHui 家族（font_puhui_16_4/alibaba_puhui_48/alibaba_black_64/
    # alibaba_puhui_16/24）sim 与真机同源清零；缺字回退链收尾 fallback=NULL（决策 c）。
target_include_directories(sim_core PUBLIC
    "${RLCD_BOARD_DIR}"              # "ui/framework/..." / "sim/core/..." 的根
    "${RLCD_BOARD_DIR}/../.."        # main/："lunar/lunar_calendar.h" 的根
    "${CMAKE_CURRENT_SOURCE_DIR}"    # "lv_conf.h"
    "${RLCD_LVGL_SRC}")
target_link_libraries(sim_core PUBLIC lvgl_sim)
target_compile_definitions(sim_core PUBLIC LV_CONF_INCLUDE_SIMPLE LV_LVGL_H_INCLUDE_SIMPLE)
# LV_LVGL_H_INCLUDE_SIMPLE（工单 06）：xiaozhi-fonts 的 emoji_*_32.c 在该宏下
# 以 #include "lvgl.h" 引头（与真机组件同款定义，见 78__xiaozhi-fonts/CMakeLists.txt）

if(EMSCRIPTEN)
    # ---- WASM 浏览器模拟器（主交付物）：产出 rlcd_sim.js + rlcd_sim.wasm ----
    add_executable(rlcd_sim_wasm "${CMAKE_CURRENT_SOURCE_DIR}/wasm/main_wasm.cc")
    target_link_libraries(rlcd_sim_wasm PRIVATE sim_core)
    set_target_properties(rlcd_sim_wasm PROPERTIES OUTPUT_NAME "rlcd_sim" SUFFIX ".js")
    target_link_options(rlcd_sim_wasm PRIVATE
        -O2
        -sALLOW_MEMORY_GROWTH=1
        -sINITIAL_MEMORY=64MB
        -sSTACK_SIZE=1MB
        -sENVIRONMENT=web
        -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,HEAPU8,HEAPU16
        -sEXPORTED_FUNCTIONS=[_main,_sim_frame,_sim_get_fb_ptr,_sim_key_down,_sim_key_up,_sim_set_battery,_sim_set_env,_sim_set_wifi,_sim_set_wifi_level,_sim_set_weather_now,_sim_add_forecast_day,_sim_clear_forecast,_sim_clear_weather_now,_sim_set_weather_configured,_sim_set_weather_refreshing,_sim_add_weather_hour,_sim_clear_weather_hours,_sim_set_unix_time,_sim_set_time_synced,_sim_add_event,_sim_clear_events,_sim_navigate,_sim_go_back,_sim_go_home,_sim_menu_layout,_sim_pomodoro_start,_sim_pomodoro_stop,_sim_pomodoro_pause,_sim_pomodoro_sd,_sim_time_scale,_sim_chat_set_state,_sim_chat_set_emotion,_sim_chat_push_message,_sim_chat_clear,_sim_chat_demo,_sim_chat_abort,_sim_clock_cities,_sim_music_stream_demo,_sim_music_stream_stop,_sim_music_sd,_sim_music_play,_sim_music_pause,_sim_music_next,_sim_music_stop,_sim_music_yield,_sim_debug_audio_toggles,_sim_pics_sd,_sim_pics_reset,_sim_memo_add,_sim_memo_done,_sim_memo_clear,_sim_rec_start,_sim_rec_stop,_sim_webcfg_open,_sim_webcfg_close])
    # -DRLCD_SIM_SINGLE_FILE=ON：wasm base64 内嵌进 js（file:// 双击即开；体积 ~1.4x）
    if(RLCD_SIM_SINGLE_FILE)
        target_link_options(rlcd_sim_wasm PRIVATE -sSINGLE_FILE=1)
    endif()
else()
    # ---- 宿主渲染快照测试（LVGL 依赖，MinGW）----
    enable_testing()
    add_executable(rlcd_sim_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sim_render.cc")
    target_link_libraries(rlcd_sim_tests PRIVATE sim_core)
    add_test(NAME sim_render COMMAND rlcd_sim_tests)

    # ---- 截图集导出工具（工单 18）：15 页 + 关键状态 → docs/screenshots/ ----
    add_executable(rlcd_sim_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/screenshot_dump.cc")
    target_link_libraries(rlcd_sim_shots PRIVATE sim_core)

    # ---- 工单 46 PageChrome 验收截图工具：10 接入页全图 + 反色状态栏全态矩阵 ----
    add_executable(rlcd_t46_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t46_chrome_shots.cc")
    target_link_libraries(rlcd_t46_shots PRIVATE sim_core)

    # ---- 工单 44 天气页 v2 验收截图工具：五段全景 + 折线图六态 + 标记移动 ----
    add_executable(rlcd_t44_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t44_weather_shots.cc")
    target_link_libraries(rlcd_t44_shots PRIVATE sim_core)

    # ---- 工单 59 R2 归属行位置定案评估工具：候选 B 实装双形态 + 候选 A mockup 碰撞态 ----
    add_executable(rlcd_t59_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t59_attr_shots.cc")
    target_link_libraries(rlcd_t59_shots PRIVATE sim_core)

    # ---- 工单 57 天气韧性验收截图工具：数据晚到活刷新 + 单端点失败回填前后帧 ----
    add_executable(rlcd_t57_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t57_resilience_shots.cc")
    target_link_libraries(rlcd_t57_shots PRIVATE sim_core)

    # ---- 工单 43 主页仪表盘验收截图工具：全情绪画廊 + 两态全景 + 状态行全态 ----
    add_executable(rlcd_t43_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t43_home_shots.cc")
    target_link_libraries(rlcd_t43_shots PRIVATE sim_core)

    # ---- 工单 45 世界时钟 v2 验收截图工具：昼夜地图全景 + 标点/高纬/跨日/降级 ----
    add_executable(rlcd_t45_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t45_worldclock_shots.cc")
    target_link_libraries(rlcd_t45_shots PRIVATE sim_core)

    # ---- 工单 48 布局打磨验收截图工具：主页 a 区四档 + 天气页头部三档 ----
    add_executable(rlcd_t48_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t48_layout_shots.cc")
    target_link_libraries(rlcd_t48_shots PRIVATE sim_core)

    # ---- 工单 52 主页横幅 v2 验收截图工具：带内排布四档 × 两态/边界/降级 ----
    add_executable(rlcd_t52_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t52_band_shots.cc")
    target_link_libraries(rlcd_t52_shots PRIVATE sim_core)
    add_executable(rlcd_t53_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t53_extra_shots.cc")
    target_link_libraries(rlcd_t53_shots PRIVATE sim_core)

    # ---- 工单 54 按键视觉反馈验收截图工具：凸起三形态×两底色页 + 文字牌/双击/呼吸 ----
    add_executable(rlcd_t54_shots "${CMAKE_CURRENT_SOURCE_DIR}/tools/t54_keyfb_shots.cc")
    target_link_libraries(rlcd_t54_shots PRIVATE sim_core)

    # ---- 原生窗口版（开发迭代副产物）：SDL2（third_party 存在时）或 Win32 GDI 兜底 ----
    if(WIN32)
        # SDL2 探测：官方 mingw zip（third_party/SDL2-*/x86_64-w64-mingw32）
        # 或 MSYS2 清华镜像包（third_party/sdl2-msys2/mingw64，解压自 mingw-w64-x86_64-SDL2-*.pkg.tar.zst）
        file(GLOB SDL2_MINGW_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2-*/x86_64-w64-mingw32"
                                  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sdl2-msys2/mingw64")
        if(SDL2_MINGW_DIRS)
            list(GET SDL2_MINGW_DIRS 0 SDL2_ROOT)
            message(STATUS "SDL2 后端：${SDL2_ROOT}")
            add_executable(rlcd_sim_native "${CMAKE_CURRENT_SOURCE_DIR}/native/main_sdl.cc")
            target_link_libraries(rlcd_sim_native PRIVATE sim_core)
            target_include_directories(rlcd_sim_native PRIVATE "${SDL2_ROOT}/include/SDL2")
            target_link_directories(rlcd_sim_native PRIVATE "${SDL2_ROOT}/lib")
            target_link_libraries(rlcd_sim_native PRIVATE mingw32 SDL2main SDL2)
            target_compile_definitions(rlcd_sim_native PRIVATE main=SDL_main)
            # 运行需要 SDL2.dll：构建后拷到输出目录
            add_custom_command(TARGET rlcd_sim_native POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${SDL2_ROOT}/bin/SDL2.dll" "$<TARGET_FILE_DIR:rlcd_sim_native>")
        else()
            message(STATUS "SDL2 未找到（third_party/SDL2-*），回退 Win32 GDI 原生窗口")
            add_executable(rlcd_sim_native WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/native/main_win32.cc")
            target_link_libraries(rlcd_sim_native PRIVATE sim_core gdi32 user32)
        endif()
    endif()
endif()
