# Define source files
set(SOURCES "audio/audio_codec.cc"
            "audio/audio_service.cc"
            "audio/codecs/no_audio_codec.cc"
            "audio/codecs/box_audio_codec.cc"
            "audio/codecs/es8311_audio_codec.cc"
            "audio/codecs/es8374_audio_codec.cc"
            "audio/codecs/es8388_audio_codec.cc"
            "audio/codecs/es8389_audio_codec.cc"
            "audio/codecs/dummy_audio_codec.cc"
            "audio/processors/audio_debugger.cc"
            "led/single_led.cc"
            "led/circular_strip.cc"
            "led/gpio_led.cc"
            "display/display.cc"
            "display/lcd_display.cc"
            "display/oled_display.cc"
            "display/lvgl_display/lvgl_display.cc"
            "display/emote_display.cc"
            "display/lvgl_display/emoji_collection.cc"
            "display/lvgl_display/lvgl_theme.cc"
            "display/lvgl_display/lvgl_font.cc"
            "display/lvgl_display/lvgl_image.cc"
            "display/lvgl_display/gif/lvgl_gif.cc"
            "display/lvgl_display/gif/gifdec.c"
            "display/lvgl_display/jpg/image_to_jpeg.cpp"
            "display/lvgl_display/jpg/jpeg_to_image.c"
            "protocols/protocol.cc"
            "protocols/mqtt_protocol.cc"
            "protocols/websocket_protocol.cc"
            "mcp_server.cc"
            "system_info.cc"
            "application.cc"
            "ota.cc"
            "settings.cc"
            "device_state_machine.cc"
            "assets.cc"
            "main.cc"
            )

set(INCLUDE_DIRS "." "display" "display/lvgl_display" "display/lvgl_display/jpg" "audio" "protocols")

# Add board common files
list(APPEND SOURCES
    "boards/common/board.cc"
    "boards/common/wifi_board.cc"
    "boards/common/ml307_board.cc"
    "boards/common/nt26_board.cc"
    "boards/common/dual_network_board.cc"
    "boards/common/adc_battery_monitor.cc"
    "boards/common/afsk_demod.cc"
    "boards/common/axp2101.cc"
    "boards/common/backlight.cc"
    "boards/common/button.cc"
    "boards/common/i2c_device.cc"
    "boards/common/knob.cc"
    "boards/common/power_save_timer.cc"
    "boards/common/press_to_talk_mcp_tool.cc"
    "boards/common/sleep_timer.cc"
    "boards/common/sy6970.cc"
    "boards/common/system_reset.cc"
)
list(APPEND INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/boards/common)
# 添加板子特定目录到 include 路径（支持 managers/ 等子目录头文件）
if(BOARD_TYPE)
    list(APPEND INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/boards/${BOARD_TYPE})
endif()


idf_build_get_property(build_components BUILD_COMPONENTS)
# Function to find component dynamically by pattern
function(find_component_by_pattern PATTERN COMPONENT_VAR PATH_VAR)
    foreach(COMPONENT ${build_components})
        if(COMPONENT MATCHES "${PATTERN}")
            set(${COMPONENT_VAR} ${COMPONENT} PARENT_SCOPE)
            idf_component_get_property(COMPONENT_PATH ${COMPONENT} COMPONENT_DIR)
            set(${PATH_VAR} "${COMPONENT_PATH}" PARENT_SCOPE)
            break()
        endif()
    endforeach()
endfunction()

# Set default BUILTIN_TEXT_FONT and BUILTIN_ICON_FONT
set(BUILTIN_TEXT_FONT font_puhui_14_1)
set(BUILTIN_ICON_FONT font_awesome_14_1)

# Add board files according to BOARD_TYPE
# Set default assets if the board uses partition table V2
if(CONFIG_BOARD_TYPE_WAVESHARE_S3_RLCD_4_2)
    set(BOARD_TYPE "waveshare-s3-rlcd-4.2")
    set(BUILTIN_TEXT_FONT font_puhui_basic_30_4)
    set(BUILTIN_ICON_FONT font_awesome_30_4)
    set(DEFAULT_EMOJI_COLLECTION twemoji_32)
endif()

file(GLOB BOARD_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/boards/${BOARD_TYPE}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/boards/${BOARD_TYPE}/*.c
)
# 递归搜索板子子目录（managers/、assets/ 等）
file(GLOB_RECURSE BOARD_SUB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/boards/${BOARD_TYPE}/managers/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/boards/${BOARD_TYPE}/managers/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/boards/${BOARD_TYPE}/assets/*.c
)
list(APPEND SOURCES ${BOARD_SOURCES} ${BOARD_SUB_SOURCES})

# ===== RLCD App 化 UI 框架（工单 02 起）=====
# 注意：file(GLOB) 不感知子目录新文件，这里显式列出（新增 .cc 必须手动加进来）。
# - ui/framework + ui/apps：硬件无关层（只依赖 LVGL API + C++ 标准库），
#   模拟器目标（工单 03）复用同一份源码，宿主断言测试见 ui/tests/README.md；
# - ui/host：真机绑定层（依赖 ESP-IDF/xiaozhi 核心），模拟器不编译；
# - ui/tests：宿主端测试，任何固件目标都不编译。
if(CONFIG_BOARD_TYPE_WAVESHARE_S3_RLCD_4_2)
    # ui/ 跨子目录 include 写成 "ui/framework/xxx.h"（相对板级根目录），需板级根在包含路径。
    # 注：main/CMakeLists.txt:65 的 if(BOARD_TYPE) 在 BOARD_TYPE 赋值前执行，是哑弹；此处补上。
    list(APPEND INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/boards/waveshare-s3-rlcd-4.2)
    list(APPEND SOURCES
        # 农历/节气引擎（工单 09 交付，工单 10 接线进设备构建）：硬件无关纯函数，
        # 与宿主测试/模拟器同一份源码（main/ 根已在 INCLUDE_DIRS "."，头文件
        # 写法 "lunar/lunar_calendar.h"）
        "lunar/lunar_calendar.cc"
        # 太阳位置子模块（工单 45：昼夜晨昏线/日出日落；lunar 纯增量，同源宿主/sim）
        "lunar/solar_position.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/framework/page_registry.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/framework/ui_router.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/framework/key_state_machine.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/framework/key_semantics.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/framework/key_feedback_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/framework/delete_rhythm.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/framework/chat_flow_policy.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/hello_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/list_demo_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/page_chrome.cc"
        # 按键视觉反馈覆盖层（工单 54）：顶部凸起 + 长按/双击文字牌（框架级组件）
        "boards/waveshare-s3-rlcd-4.2/ui/apps/key_feedback_overlay.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/menu_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/menu_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/music_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/music_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/pomodoro_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/pomodoro_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/recorder_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/wav_format.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/recorder_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/chat_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/settings_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/settings_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/webcfg_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/webcfg_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/calendar_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/calendar_page.cc"
        # 日视图（工单 41）：Outlook 风格单日时间线（月历子视图，纯逻辑+页面）
        "boards/waveshare-s3-rlcd-4.2/ui/apps/dayview_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/dayview_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/worldclock_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/worldclock_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/weather_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/weather_page.cc"
        # 24h 温度/降水折线图（工单 44）：纯逻辑模型 + LVGL 渲染组件
        "boards/waveshare-s3-rlcd-4.2/ui/apps/hour_chart_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/hour_chart.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/pics_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/pics_page.cc"
        # 主页仪表盘（工单 43）：纯逻辑模型 + Grok 风表情绘制件 + 组合架构 + 页面
        "boards/waveshare-s3-rlcd-4.2/ui/apps/home_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/face_view.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/home_combination.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/home_page.cc"
        # 备忘 App（工单 43）：纯逻辑模型 + 列表页（顶替 listdemo 菜单位置）
        "boards/waveshare-s3-rlcd-4.2/ui/apps/memo_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/memo_page.cc"
        # 英语打卡（M1/M2）：纯逻辑模型 + 工具语义层 + 页面
        "boards/waveshare-s3-rlcd-4.2/ui/apps/english_model.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/english_tools.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/apps/english_page.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/qweather_client.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/pic_store.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/device_services.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control_plane.cc"
        # 控制面域拆分（工单 34）：命令注册表 + 各域命令模块（合并冲突热点消除，
        # 后续工单只碰自己域文件；对外行为与拆分前逐字节一致）
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/control_context.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/command_registry.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/nav_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/settings_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/webcfg_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/clock_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/weather_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/calendar_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/memo_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/pomodoro_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/music_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/recorder_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/diag_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/control/english_commands.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/web_config_server.cc"
        "boards/waveshare-s3-rlcd-4.2/ui/host/ui_host.cc"
    )
    # 串口命令监听（工单 04 控制面）用 USB-Serial-JTAG 驱动 RX；
    # 该组件在不支持的 target 上自动编译为空，安全常挂。
    list(APPEND PRIV_REQUIRES_EXTRA esp_driver_usb_serial_jtag)
    # Web 配置页（工单 08）：按需 HTTP 服务 + 单文件 HTML 内嵌固件（EMBED_FILES，
    # 符号 _binary_webcfg_index_html_start/_end 按文件基名生成，零外部 CDN）。
    list(APPEND PRIV_REQUIRES_EXTRA esp_http_server)
    set(RLCD_EMBED_FILES "boards/waveshare-s3-rlcd-4.2/ui/host/webcfg_index.html")
endif()

# Select audio processor according to Kconfig
if(CONFIG_USE_AUDIO_PROCESSOR)
    list(APPEND SOURCES "audio/processors/afe_audio_processor.cc")
else()
    list(APPEND SOURCES "audio/processors/no_audio_processor.cc")
endif()
if(CONFIG_IDF_TARGET_ESP32S3 OR CONFIG_IDF_TARGET_ESP32P4)
    list(APPEND SOURCES "audio/wake_words/afe_wake_word.cc")
    list(APPEND SOURCES "audio/wake_words/custom_wake_word.cc")
else()
    list(APPEND SOURCES "audio/wake_words/esp_wake_word.cc")
endif()

# Auto Select Additional Sources
if (CONFIG_USE_ESP_BLUFI_WIFI_PROVISIONING)
    list(APPEND SOURCES "boards/common/blufi.cpp")
endif ()
# Select language directory according to Kconfig
if(CONFIG_LANGUAGE_ZH_CN)
    set(LANG_DIR "zh-CN")
elseif(CONFIG_LANGUAGE_ZH_TW)
    set(LANG_DIR "zh-TW")
elseif(CONFIG_LANGUAGE_EN_US)
    set(LANG_DIR "en-US")
elseif(CONFIG_LANGUAGE_JA_JP)
    set(LANG_DIR "ja-JP")
elseif(CONFIG_LANGUAGE_KO_KR)
    set(LANG_DIR "ko-KR")
elseif(CONFIG_LANGUAGE_VI_VN)
    set(LANG_DIR "vi-VN")
elseif(CONFIG_LANGUAGE_TH_TH)
    set(LANG_DIR "th-TH")
elseif(CONFIG_LANGUAGE_DE_DE)
    set(LANG_DIR "de-DE")
elseif(CONFIG_LANGUAGE_FR_FR)
    set(LANG_DIR "fr-FR")
elseif(CONFIG_LANGUAGE_ES_ES)
    set(LANG_DIR "es-ES")
elseif(CONFIG_LANGUAGE_IT_IT)
    set(LANG_DIR "it-IT")
elseif(CONFIG_LANGUAGE_RU_RU)
    set(LANG_DIR "ru-RU")
elseif(CONFIG_LANGUAGE_AR_SA)
    set(LANG_DIR "ar-SA")
elseif(CONFIG_LANGUAGE_HI_IN)
    set(LANG_DIR "hi-IN")
elseif(CONFIG_LANGUAGE_PT_PT)
    set(LANG_DIR "pt-PT")
elseif(CONFIG_LANGUAGE_PL_PL)
    set(LANG_DIR "pl-PL")
elseif(CONFIG_LANGUAGE_CS_CZ)
    set(LANG_DIR "cs-CZ")
elseif(CONFIG_LANGUAGE_FI_FI)
    set(LANG_DIR "fi-FI")
elseif(CONFIG_LANGUAGE_TR_TR)
    set(LANG_DIR "tr-TR")
elseif(CONFIG_LANGUAGE_ID_ID)
    set(LANG_DIR "id-ID")
elseif(CONFIG_LANGUAGE_UK_UA)
    set(LANG_DIR "uk-UA")
elseif(CONFIG_LANGUAGE_RO_RO)
    set(LANG_DIR "ro-RO")
elseif(CONFIG_LANGUAGE_BG_BG)
    set(LANG_DIR "bg-BG")
elseif(CONFIG_LANGUAGE_CA_ES)
    set(LANG_DIR "ca-ES")
elseif(CONFIG_LANGUAGE_DA_DK)
    set(LANG_DIR "da-DK")
elseif(CONFIG_LANGUAGE_EL_GR)
    set(LANG_DIR "el-GR")
elseif(CONFIG_LANGUAGE_FA_IR)
    set(LANG_DIR "fa-IR")
elseif(CONFIG_LANGUAGE_FIL_PH)
    set(LANG_DIR "fil-PH")
elseif(CONFIG_LANGUAGE_HE_IL)
    set(LANG_DIR "he-IL")
elseif(CONFIG_LANGUAGE_HR_HR)
    set(LANG_DIR "hr-HR")
elseif(CONFIG_LANGUAGE_HU_HU)
    set(LANG_DIR "hu-HU")
elseif(CONFIG_LANGUAGE_MS_MY)
    set(LANG_DIR "ms-MY")
elseif(CONFIG_LANGUAGE_NB_NO)
    set(LANG_DIR "nb-NO")
elseif(CONFIG_LANGUAGE_NL_NL)
    set(LANG_DIR "nl-NL")
elseif(CONFIG_LANGUAGE_SK_SK)
    set(LANG_DIR "sk-SK")
elseif(CONFIG_LANGUAGE_SL_SI)
    set(LANG_DIR "sl-SI")
elseif(CONFIG_LANGUAGE_SV_SE)
    set(LANG_DIR "sv-SE")
elseif(CONFIG_LANGUAGE_SR_RS)
    set(LANG_DIR "sr-RS")
endif()

# Define generation path
set(LANG_JSON "${CMAKE_CURRENT_SOURCE_DIR}/assets/locales/${LANG_DIR}/language.json")
set(LANG_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/assets/lang_config.h")

# Collect current language audio files
file(GLOB LANG_SOUNDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/locales/${LANG_DIR}/*.ogg)

# If not en-US, collect en-US audio files as fallback for missing files
if(NOT LANG_DIR STREQUAL "en-US")
    file(GLOB EN_US_SOUNDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/locales/en-US/*.ogg)
    
    # Extract filenames (without path) from current language
    set(EXISTING_NAMES "")
    foreach(SOUND_FILE ${LANG_SOUNDS})
        get_filename_component(FILENAME ${SOUND_FILE} NAME)
        list(APPEND EXISTING_NAMES ${FILENAME})
    endforeach()
    
    # Only add en-US audio files that are missing in current language
    foreach(EN_SOUND ${EN_US_SOUNDS})
        get_filename_component(FILENAME ${EN_SOUND} NAME)
        if(NOT ${FILENAME} IN_LIST EXISTING_NAMES)
            list(APPEND LANG_SOUNDS ${EN_SOUND})
            message(STATUS "Using en-US fallback for missing audio: ${FILENAME}")
        endif()
    endforeach()
endif()

file(GLOB COMMON_SOUNDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/common/*.ogg)

# If target chip is ESP32, exclude specific files to avoid build errors
if(CONFIG_IDF_TARGET_ESP32)
    list(REMOVE_ITEM SOURCES "audio/codecs/box_audio_codec.cc"
                             "audio/codecs/es8388_audio_codec.cc"
                             "audio/codecs/es8389_audio_codec.cc"
                             "led/gpio_led.cc"
                             "display/lvgl_display/jpg/image_to_jpeg.cpp"
                             "display/lvgl_display/jpg/jpeg_to_image.c"
                             "boards/common/nt26_board.cc"
                             "boards/common/ml307_board.cc"
                             "boards/common/dual_network_board.cc"
                             )
endif()

# Include EspVideo if target is ESP32S3 or ESP32P4
if(CONFIG_IDF_TARGET_ESP32S3 OR CONFIG_IDF_TARGET_ESP32P4)
    list(APPEND SOURCES "boards/common/esp_video.cc"
                        "boards/common/rndis_board.cc"
                        )
endif()

# Include Esp32Camera if target is ESP32S3
if(CONFIG_IDF_TARGET_ESP32S3)
    list(APPEND SOURCES "boards/common/esp32_camera.cc")
endif()

idf_component_register(SRCS ${SOURCES}
                    EMBED_FILES ${LANG_SOUNDS} ${COMMON_SOUNDS} ${RLCD_EMBED_FILES}
                    INCLUDE_DIRS ${INCLUDE_DIRS}
                    WHOLE_ARCHIVE
                    PRIV_REQUIRES
                        esp_pm
                        esp_psram
                        esp_netif
                        esp_driver_gpio
                        esp_driver_uart
                        esp_driver_spi
                        esp_driver_i2c
                        esp_driver_i2s
                        esp_driver_jpeg
                        esp_driver_ppa
                        esp_app_format
                        app_update
                        spi_flash
                        console
                        efuse
                        bt
                        esp_http_client
                        esp_lcd
                        json
                        esp_adc
                        fatfs
                        sdmmc
                        ${PRIV_REQUIRES_EXTRA}
                    )

# Use target_compile_definitions to define BOARD_TYPE, BOARD_NAME
# If BOARD_NAME is empty, use BOARD_TYPE
if(NOT BOARD_NAME)
    set(BOARD_NAME ${BOARD_TYPE})
endif()
target_compile_definitions(${COMPONENT_LIB}
                    PRIVATE BOARD_TYPE=\"${BOARD_TYPE}\" BOARD_NAME=\"${BOARD_NAME}\"
                    PRIVATE BUILTIN_TEXT_FONT=${BUILTIN_TEXT_FONT} BUILTIN_ICON_FONT=${BUILTIN_ICON_FONT}
                    )

# 工单 08：CONFIG_LV_USE_QRCODE=y 时，lvgl 内嵌的 Nayuki qrcodegen 全局符号与
# espressif2022__esp_emote_gfx 内嵌的同源副本重名（链接期 multiple definition）。
# emote 副本经 emote_display.cc（全板型编译）→ esp_emote_expression 被拉入链接，
# 且该组件无 Kconfig 开关可裁剪；故对 lvgl 组件统一 -D 重命名 qrcodegen 函数符号
# （qrcodegen.c 定义与 lv_qrcode.c 引用做同一宏替换，行为不变，emote 副本不受影响）。
if(CONFIG_BOARD_TYPE_WAVESHARE_S3_RLCD_4_2 AND CONFIG_LV_USE_QRCODE)
    idf_component_get_property(RLCD_LVGL_LIB lvgl__lvgl COMPONENT_LIB)
    if(RLCD_LVGL_LIB)
        foreach(qr_sym IN ITEMS
                qrcodegen_encodeText qrcodegen_encodeBinary qrcodegen_encodeSegments
                qrcodegen_encodeSegmentsAdvanced qrcodegen_isAlphanumeric qrcodegen_isNumeric
                qrcodegen_makeBytes qrcodegen_makeNumeric qrcodegen_makeAlphanumeric
                qrcodegen_makeEci qrcodegen_getSize qrcodegen_getModule
                qrcodegen_version2size qrcodegen_getMinFitVersion qrcodegen_calcSegmentBufferSize)
            target_compile_definitions(${RLCD_LVGL_LIB} PRIVATE "${qr_sym}=rlcd_${qr_sym}")
        endforeach()
        message(STATUS "RLCD: lvgl qrcodegen 符号已重命名为 rlcd_*（避让 esp_emote_gfx 内嵌副本）")
    endif()
endif()

# 工单 05 性能优化：RLCD 全刷按 LVGL 帧批处理（每帧末 flush 推一次整屏）。
# 默认 ON；OFF 回退"每次 flush 都整屏推送"基线，用于 A/B 实测对比（串口 status 读数）。
option(RLCD_FLUSH_BATCH "RLCD: batch full-panel refresh to the last flush of each LVGL frame" ON)
if(NOT RLCD_FLUSH_BATCH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE RLCD_FLUSH_NO_BATCH=1)
    message(STATUS "RLCD_FLUSH_BATCH=OFF: 每次 flush 触发整屏推送（A/B 基线）")
endif()

# Add generation rules
add_custom_command(
    OUTPUT ${LANG_HEADER}
    COMMAND python ${PROJECT_DIR}/scripts/gen_lang.py
            --language "${LANG_DIR}"
            --output "${LANG_HEADER}"
    DEPENDS
        ${LANG_JSON}
        ${PROJECT_DIR}/scripts/gen_lang.py
    COMMENT "Generating ${LANG_DIR} language config"
)

# Force build generation dependencies
add_custom_target(lang_header ALL
    DEPENDS ${LANG_HEADER}
)

# Find ESP-SR component dynamically
find_component_by_pattern("espressif__esp-sr" ESP_SR_COMPONENT ESP_SR_COMPONENT_PATH)
if(ESP_SR_COMPONENT_PATH)
    set(ESP_SR_MODEL_PATH "${ESP_SR_COMPONENT_PATH}/model")
endif()

# Find xiaozhi-fonts component dynamically
find_component_by_pattern("xiaozhi-fonts" XIAOZHI_FONTS_COMPONENT XIAOZHI_FONTS_COMPONENT_PATH)
if(XIAOZHI_FONTS_COMPONENT_PATH)
    set(XIAOZHI_FONTS_PATH "${XIAOZHI_FONTS_COMPONENT_PATH}")
endif()

# Function to build default assets based on configuration
function(build_default_assets_bin)
    # Set output path for generated assets.bin
    set(GENERATED_ASSETS_BIN "${CMAKE_BINARY_DIR}/generated_assets.bin")
    
    # Prepare arguments for build script
    set(BUILD_ARGS
        "--sdkconfig" "${SDKCONFIG}"
        "--output" "${GENERATED_ASSETS_BIN}"
    )
    
    # Add builtin text font if defined
    if(BUILTIN_TEXT_FONT)
        list(APPEND BUILD_ARGS "--builtin_text_font" "${BUILTIN_TEXT_FONT}")
    endif()
    
    # Add default emoji collection if defined
    if(DEFAULT_EMOJI_COLLECTION)
        list(APPEND BUILD_ARGS "--emoji_collection" "${DEFAULT_EMOJI_COLLECTION}")
    endif()
    
    # Add default assets extra files if defined
    if(DEFAULT_ASSETS_EXTRA_FILES)
        list(APPEND BUILD_ARGS "--extra_files" "${DEFAULT_ASSETS_EXTRA_FILES}")
    endif()
    
    list(APPEND BUILD_ARGS "--esp_sr_model_path" "${ESP_SR_MODEL_PATH}")
    list(APPEND BUILD_ARGS "--xiaozhi_fonts_path" "${XIAOZHI_FONTS_PATH}")
    
    # Create custom command to build assets
    add_custom_command(
        OUTPUT ${GENERATED_ASSETS_BIN}
        COMMAND python ${PROJECT_DIR}/scripts/build_default_assets.py ${BUILD_ARGS}
        DEPENDS
            ${SDKCONFIG}
            ${PROJECT_DIR}/scripts/build_default_assets.py
        COMMENT "Building default assets.bin based on configuration"
        VERBATIM
    )
    
    # Create target for generated assets
    add_custom_target(generated_default_assets ALL
        DEPENDS ${GENERATED_ASSETS_BIN}
    )
    
    # Set the generated file path in parent scope
    set(GENERATED_ASSETS_LOCAL_FILE ${GENERATED_ASSETS_BIN} PARENT_SCOPE)
    
    message(STATUS "Default assets build configured: ${GENERATED_ASSETS_BIN}")
endfunction()


# Function to get local assets file path (handles both URL and local file)
function(get_assets_local_file assets_source assets_local_file_var)
    # Check if it's a URL (starts with http:// or https://)
    if(assets_source MATCHES "^https?://")
        # It's a URL, download it
        get_filename_component(ASSETS_FILENAME "${assets_source}" NAME)
        set(ASSETS_LOCAL_FILE "${CMAKE_BINARY_DIR}/${ASSETS_FILENAME}")
        set(ASSETS_TEMP_FILE "${CMAKE_BINARY_DIR}/${ASSETS_FILENAME}.tmp")
        
        # Check if local file exists
        if(EXISTS ${ASSETS_LOCAL_FILE})
            message(STATUS "Assets file ${ASSETS_FILENAME} already exists, skipping download")
        else()
            message(STATUS "Downloading ${ASSETS_FILENAME}")
            
            # Clean up any existing temp file
            if(EXISTS ${ASSETS_TEMP_FILE})
                file(REMOVE ${ASSETS_TEMP_FILE})
            endif()
            
            # Download to temporary file first
            file(DOWNLOAD ${assets_source} ${ASSETS_TEMP_FILE}
                 STATUS DOWNLOAD_STATUS)
            list(GET DOWNLOAD_STATUS 0 STATUS_CODE)
            if(NOT STATUS_CODE EQUAL 0)
                # Clean up temp file on failure
                if(EXISTS ${ASSETS_TEMP_FILE})
                    file(REMOVE ${ASSETS_TEMP_FILE})
                endif()
                message(FATAL_ERROR "Failed to download ${ASSETS_FILENAME} from ${assets_source}")
            endif()
            
            # Move temp file to final location (atomic operation)
            file(RENAME ${ASSETS_TEMP_FILE} ${ASSETS_LOCAL_FILE})
            message(STATUS "Successfully downloaded ${ASSETS_FILENAME}")
        endif()
    else()
        # It's a local file path
        if(IS_ABSOLUTE "${assets_source}")
            set(ASSETS_LOCAL_FILE "${assets_source}")
        else()
            set(ASSETS_LOCAL_FILE "${CMAKE_CURRENT_SOURCE_DIR}/${assets_source}")
        endif()
        
        # Check if local file exists
        if(NOT EXISTS ${ASSETS_LOCAL_FILE})
            message(FATAL_ERROR "Assets file not found: ${ASSETS_LOCAL_FILE}")
        endif()
        
        message(STATUS "Using assets file: ${ASSETS_LOCAL_FILE}")
    endif()
    
    set(${assets_local_file_var} ${ASSETS_LOCAL_FILE} PARENT_SCOPE)
endfunction()


partition_table_get_partition_info(size "--partition-name assets" "size")
partition_table_get_partition_info(offset "--partition-name assets" "offset")
if ("${size}" AND "${offset}")
    # Flash assets based on configuration
    if(CONFIG_FLASH_DEFAULT_ASSETS)
        # Build default assets based on configuration
        build_default_assets_bin()
        esptool_py_flash_to_partition(flash "assets" "${GENERATED_ASSETS_LOCAL_FILE}")
        message(STATUS "Generated default assets flash configured: ${GENERATED_ASSETS_LOCAL_FILE} -> assets partition")
    elseif(CONFIG_FLASH_CUSTOM_ASSETS)
        # Flash custom assets
        get_assets_local_file("${CONFIG_CUSTOM_ASSETS_FILE}" ASSETS_LOCAL_FILE)
        esptool_py_flash_to_partition(flash "assets" "${ASSETS_LOCAL_FILE}")
        message(STATUS "Custom assets flash configured: ${ASSETS_LOCAL_FILE} -> assets partition")
    elseif(CONFIG_FLASH_NONE_ASSETS)
        message(STATUS "Assets flashing disabled (FLASH_NONE_ASSETS)")
    endif()
else()
    message(STATUS "Assets partition not found, using v1 partition table")
endif()
