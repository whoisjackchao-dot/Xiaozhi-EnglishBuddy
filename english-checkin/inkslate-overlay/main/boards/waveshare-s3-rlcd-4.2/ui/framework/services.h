#ifndef RLCD_UI_FRAMEWORK_SERVICES_H
#define RLCD_UI_FRAMEWORK_SERVICES_H

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace rlcd_ui {

// 英语打卡服务接口定义在 ui/apps/english_model.h（apps 层）；framework 只前向声明指针。
class EnglishStore;

// ==================== Page ↔ Services：唯一新接缝 ====================
// 页面只依赖以下抽象接口 + LVGL API（spec"架构与接缝"）。
// - 真机绑定：ui/host/device_services.cc（NVS / Board / Application / QWeatherClient）
// - 模拟器绑定：Mock 实现（假数据注入 + PNG 截图，工单 03）
// 线程约定：getter 返回缓存快照，永不阻塞网络/IO；页面在 UI 线程调用。
// 工单 02 允许个别实现为桩（标注"桩"处），但注入点必须真实存在。

// ---------- 导航路由（页面用它跳页/返回） ----------
// 所有方法均为"投递"语义：任意线程可调，实现保证实际页面切换发生在
// UI 线程且持显示锁（真机经 Application::Schedule 回主循环）。
class NavRouter {
public:
    virtual ~NavRouter() = default;
    // 跳转到指定页面（压入返回栈）。未知 id 被忽略并记日志。
    virtual void NavigateTo(const char* page_id) = 0;
    // 返回上一页；无历史时退出框架页面（回到宿主默认 UI）。
    virtual void GoBack() = 0;
    // 当前页面 id；无活动页面返回 ""。任意线程可调（原子读）。
    virtual const char* GetCurrentPageId() = 0;
};

// ---------- 持久化设置（真机=NVS，模拟器=内存/JSON 文件） ----------
// ns 为命名空间（NVS 限制 <= 15 字符）。页面用自己的 ns（如 "weather"）。
class SettingsStore {
public:
    virtual ~SettingsStore() = default;
    virtual std::string GetString(const char* ns, const char* key,
                                  const std::string& default_value) = 0;
    virtual void SetString(const char* ns, const char* key, const std::string& value) = 0;
    virtual int32_t GetInt(const char* ns, const char* key, int32_t default_value) = 0;
    virtual void SetInt(const char* ns, const char* key, int32_t value) = 0;
    virtual bool GetBool(const char* ns, const char* key, bool default_value) = 0;
    virtual void SetBool(const char* ns, const char* key, bool value) = 0;
};

// ---------- 天气（真机=和风天气直连，工单 12 补全字段；模拟器=假数据注入） ----------
struct WeatherNow {
    std::string city;
    std::string text;           // 天气现象文案（"晴"/"多云"…）
    float temp_c = 0.0f;        // 实况温度
    float feels_like_c = 0.0f;  // 体感温度
    int humidity_percent = -1;  // 相对湿度 %（负值 = 无数据）
    int uv_index = -1;          // 紫外线指数
    std::string wind_dir;       // 风向（"东北"）
    float wind_speed_kmh = -1.0f;
    std::string sunrise;        // "HH:MM"（空 = 无数据）
    std::string sunset;
    std::string update_time;    // 数据生成时间 "HH:MM"（上游提供，展示用）
    bool valid = false;         // false = 尚无成功获取的数据
    // ---- 工单 12 增量字段（带默认值，既有 Mock/实现零改动编译） ----
    int icon_code = -1;         // QWeather 天气现象代码（100..999）；-1 = 无（页面按 text 兜底映射）
    int64_t fetched_unix = 0;   // 本机成功获取/写入时刻（epoch 秒）；<=0 = 未知（墙钟未同步）
    // ---- 工单 53 增量字段（同款只扩不破模式；实况三字段，官方文档双确认；
    // 工单 58 起取自 v1 current：pressure.value = 海平面气压 hPa（v7 为站点气压，
    // v1 无站点字段）/ visibility 米→km / cloudCover [0,1]→%；单位换算在解析层，
    // 负值 = 无数据/缺字段） ----
    int pressure_hpa = -1;      // 气压 hPa（v1 "1018.2" → 1018）
    int visibility_km = -1;     // 能见度 km（v1 "25160 m" → 25）
    int cloud_percent = -1;     // 云量 %（v1 "0.4" → 40；API 可缺 → -1）
    // ---- 工单 59 增量字段（同款只扩不破模式）：v1 响应 metadata.attributions
    // 归因透传（字符串数组按 ", " 拼接全量不删减）。R4 消费口径（用户二次批注
    // 裁决）：屏上文案 = PageChrome 静态 "By QWeather"，本字段仅作显示门控
    // （非空 && 页面数据态 → 显示；空 = 响应无归因/AI 覆盖写入 → 隐藏，不
    // false attribution）；字段内容全量入 "天气归因" 日志留证（现网 URL 形态，
    // 59 Phase D 实证）。条款偏差（屏上品牌名≠数组内容）用户裁决接受，落档
    // 票 59 Comments ----
    std::string attribution;
};

struct WeatherForecastDay {
    int year = 0, month = 0, day = 0;
    std::string text_day;   // 白天天气现象文案
    float temp_min_c = 0.0f;
    float temp_max_c = 0.0f;
    int icon_code = -1;     // QWeather 图标码（点阵图标映射见工单 12）
};

// 逐小时预报条目（工单 44：天气页 24h 温度/降水折线图数据源）。
// 对应 QWeather GET /weather/v1/hourly 的 hours[] 数组元素（工单 58 自 v7 24h
// 迁移：forecastTime/temperature.value/precipitation.probability/condition.*，
// 单位换算在解析层，本结构契约不变）。
struct WeatherHour {
    int hour = -1;          // 本地小时 0..23（fxTime 的 HH；-1 = 无效）
    float temp_c = 0.0f;    // 该小时温度
    int pop = 0;            // 降水概率 %（0..100；QWeather pop 字段，缺失按 0）
    int icon_code = -1;     // 天气现象代码（可选，-1 = 无）
    std::string text;       // 天气现象文案（可选）
};

// 值相等比较（工单 44：HourChart "数据不变不重摆" 的 vector 比较用）
inline bool operator==(const WeatherHour& a, const WeatherHour& b) {
    return a.hour == b.hour && a.temp_c == b.temp_c && a.pop == b.pop &&
           a.icon_code == b.icon_code && a.text == b.text;
}

class WeatherProvider {
public:
    virtual ~WeatherProvider() = default;
    // 缓存快照（UI 线程读取，永不阻塞）。
    virtual WeatherNow GetNow() = 0;
    // 今天 + 未来 4 天；数据不足时返回少于 5 项或空 vector。
    virtual std::vector<WeatherForecastDay> GetForecast() = 0;
    // 异步触发一次刷新；结果经 GetNow()/GetForecast() 缓存返回。
    virtual void RequestRefresh() = 0;
    // 逐小时预报（工单 44：24h 折线图；与 now/7d 同批拉取，30 分钟周期不变）。
    // 默认空实现：既有 Mock/实现零改动编译（工单 12 增量字段同款模式）。
    // 空 vector = 无数据/接口不可用（免费订阅档不含时须优雅降级）→ 页面隐藏折线图区。
    virtual std::vector<WeatherHour> GetHourly() { return {}; }
    // 设置天气城市并持久化（工单 12 接通 GeoAPI 定位）。
    virtual void SetCity(const std::string& city) = 0;

    // ---- 工单 12 降级/状态查询（带默认实现，既有 Mock 零改动编译） ----
    // 是否已配置直连凭据（Key+Host）。false = 页面显示"未配置"引导，
    // 但 AI 覆盖入口（self.weather.update）写入的缓存仍可展示。
    virtual bool IsConfigured() { return true; }
    // 后台是否正在拉取（页面显示"更新中…"标记，避免误判卡死）。
    virtual bool IsRefreshing() { return false; }
};

// ---------- 日程（真机=NVS JSON，工单 09 正式化；模拟器=内存） ----------
struct CalendarEvent {
    int year = 0, month = 0, day = 0;  // 公历完整日期
    int hour = -1, minute = -1;        // -1 = 未指定时间（全天条目）
    std::string content;
};

class CalendarStore {
public:
    virtual ~CalendarStore() = default;
    // 设备实现是否就绪（工单 10 接入 NVS JSON 日程前的桩返回 false；
    // Web 配置页日程区块据此优雅降级为"未就绪"提示）。
    virtual bool Ready() const { return true; }
    virtual std::vector<CalendarEvent> List() = 0;   // 按日期+时间升序
    virtual bool Add(const CalendarEvent& event) = 0;
    virtual bool RemoveAt(size_t index) = 0;         // 按 List() 的顺序下标删除
    virtual void Clear() = 0;
};

// ---------- 备忘（工单 43：轻量待办清单；与日程职责分离——无日期、无提醒） ----------
// 真机 = ui/host/device_services.cc 的 NvsMemoStore（NVS ns="memo" key="items" JSON）；
// 模拟器 = sim/core MockMemo（内存注入）。语义契约（工单 43 Q7 定稿）：
// - 条目 = 内容 + 顺序（插入序）+ 完成标记；上限 MemoModel::kMaxItems（8 条）；
// - done(index) = 勾选完成（不删除条目；备忘 App 内可取消勾选）；
// - RemoveAt = 物理删除（备忘 App 删除节奏 / Web 配置页）；
// - Clear = 清空全部（含已完成）。
// 线程约定同其它服务：实现内部互斥，getter 返回快照，任意线程可调、永不阻塞。
struct MemoItem {
    std::string content;
    bool done = false;
};

class MemoStore {
public:
    virtual ~MemoStore() = default;
    // 设备实现是否就绪（CalendarStore::Ready 同款探测；Web 区块优雅降级用）
    virtual bool Ready() const { return true; }
    virtual std::vector<MemoItem> List() = 0;  // 插入序（备忘无时间字段，不排序）
    // 追加一条；内容非法（空/超长）或已满（kMaxItems）返回 false。
    virtual bool Add(const std::string& content) = 0;
    // 勾选/取消勾选（按 List() 顺序下标）；越界返回 false。
    virtual bool SetDone(size_t index, bool done) = 0;
    // 物理删除（按 List() 顺序下标）；越界返回 false。
    virtual bool RemoveAt(size_t index) = 0;
    virtual void Clear() = 0;
};

// ---------- 音频 / AI 对话 ----------
class AudioControl {
public:
    virtual ~AudioControl() = default;
    virtual int GetVolume() = 0;              // 0-100
    virtual void SetVolume(int volume) = 0;   // 超范围自动截断
    virtual void ToggleChat() = 0;            // 开始/停止 AI 对话（投递语义，任意线程可调）
    virtual void AbortSpeaking() = 0;         // 打断当前播报
    virtual bool IsChatActive() = 0;          // Connecting / Listening / Speaking
};

// ---------- AI 对话数据流（工单 06：对话页的唯一数据源） ----------
// 真机绑定 = ui/host/device_services.cc 的 ChatFeedBridge（DeviceChatFeed() 返回）：
// 消息/情绪由板级 Display 子类收到的 SetChatMessage/SetEmotion 桥接推入
//（legacy AI 卡片照旧更新，零回归）；状态从 Application 状态机读取。
// 模拟器绑定 = sim/core/mock_services 的 MockChatFeed（脚本化演示对话）。
// 线程约定同其它服务：getter 返回缓存快照（内部互斥），任意线程可调、永不阻塞。
enum class ChatState {
    kIdle,        // 待机（无对话会话）
    kConnecting,  // 连接服务器
    kListening,   // 聆听用户语音
    kThinking,    // 等待 AI 回复（聆听态 + thinking 情绪的派生态）
    kSpeaking,    // TTS 播报中
};

struct ChatMessage {
    std::string role;  // "user"=我说的 / "assistant"=AI 回复 / "system"=系统提示
    std::string text;
};

class ChatFeed {
public:
    virtual ~ChatFeed() = default;
    virtual ChatState GetState() = 0;
    // 当前情绪名（xiaozhi 21 种情绪，如 "neutral"/"happy"/"thinking"）
    virtual std::string GetEmotion() = 0;
    // 转录快照，旧→新排列；实现方负责容量截断（对话页只关心尾部窗口）
    virtual std::vector<ChatMessage> GetMessages() = 0;
    // 情绪名 → 表情图（不透明 lv_image_dsc_t 指针；nullptr = 无图，页面退化为
    // 纯文字呈现）。沿用现有 SetEmotion 资产管线：真机 = assets 分区 twemoji
    //（theme emoji_collection，零固件体积增量）；模拟器 = xiaozhi-fonts 编译期
    // C 数组。带默认实现：新实现方不提供图也编译得过（接口只扩展不破坏）。
    virtual const void* GetEmotionImage(const char* emotion) {
        (void)emotion;
        return nullptr;
    }
};

// ---------- 时钟 ----------
class ClockProvider {
public:
    virtual ~ClockProvider() = default;
    virtual uint32_t Millis() = 0;                  // 单调毫秒（计时/双击窗口用，可回绕）
    virtual int64_t UnixSeconds() = 0;              // 墙钟 epoch 秒（可能未同步）
    virtual bool GetLocalTime(struct tm* out) = 0;  // 时区换算后的本地时间
    virtual bool IsTimeSynced() = 0;                // NTP/RTC 已同步
};

// ---------- 电池 ----------
class BatteryProvider {
public:
    virtual ~BatteryProvider() = default;
    virtual int GetLevelPercent() = 0;  // 0-100；负值 = 未知。含采样开销，低频调用（>=10s）
    virtual bool IsCharging() = 0;
};

// ---------- 环境温湿度（工单 35：主菜单状态栏；SHTC3 既有采样路径） ----------
// 真机 = managers/sensor_manager（SensorManager::getTempHumidity，I2C 每次调用
// 发起通信，实现侧自行限频缓存）；模拟器 = 可注入 Mock。页面 1Hz OnRedraw 调用安全。
class EnvSensorProvider {
public:
    virtual ~EnvSensorProvider() = default;
    // 缓存快照。返回 false = 无有效数据（页面显示 "--" 占位）。
    // temp_c 单位 ℃，humidity_percent 单位 %RH。
    virtual bool GetTempHumidity(float* temp_c, float* humidity_percent) = 0;
};

// ---------- 系统控制（工单 07 新增：设置页/控制面的硬件动作面） ----------
// WiFi 信号档位（工单 46：PageChrome 反色状态栏 WiFi 三态图标）。
// kOff=未连接 / kLow=弱信号 / kGood=已连接信号良好。
enum class WifiLevel {
    kOff,
    kLow,
    kGood,
};

// 系统信息快照：与 MCP self.system.info 同数据源（CPU/内存/电池/WiFi/运行时长）。
struct SystemInfoSnapshot {
    uint32_t cpu_freq_mhz = 0;
    uint64_t uptime_seconds = 0;
    int32_t heap_used_kb = 0;
    int32_t heap_total_kb = 0;
    int32_t psram_used_kb = 0;
    int32_t psram_total_kb = 0;
    int battery_percent = -1;  // 负值 = 未知
    bool battery_charging = false;
    std::string wifi_status;      // 已可显示的文案（"已连接"/"未连接"）
    std::string firmware_version; // esp_app_desc version（PROJECT_VER）
};

class SystemControl {
public:
    virtual ~SystemControl() = default;
    // 设置值确认（已持久化）后的即时生效入口：对比度（VCOM）/菜单排布重载/
    // 时区 setenv+tzset 等，由实现按 key 分发；需要 UI 线程的动作由实现自行
    // 投递（真机经 UiRouter::PostTask）。任意线程可调。
    virtual void ApplySetting(const char* key) = 0;
    // SD 卡重挂载（可阻塞数百 ms）；result_message 收屏显文案（成功/失败原因）。
    virtual bool RemountSdcard(std::string* result_message) = 0;
    // WiFi 连接状态（工单 35：主菜单状态栏 WiFi 图标）。默认实现乐观返回 true
    //（未绑定的桩实现视为已连接）；真机直读 Application 状态（与 GetSystemInfo
    // 的 wifi_status 同一判据，避免 1Hz 重快照开销），模拟器可注入。
    virtual bool IsWifiConnected() { return true; }
    // WiFi 信号档位（工单 46：PageChrome 反色状态栏三态图标 off/low/good）。
    // 默认实现从 IsWifiConnected 派生（连接=good、断开=off，弱信号档留给实现方
    // 按 RSSI 细化）；带默认实现保证既有实现（真机 DeviceSystemControl / 桩）零改动
    // 编译。真机 Phase D 可接后台缓存的 RSSI 判据（UI 侧只读缓存，遵守 §2.2）。
    virtual WifiLevel GetWifiLevel() {
        return IsWifiConnected() ? WifiLevel::kGood : WifiLevel::kOff;
    }
    // WiFi 重新配网：沿用现有热点配网机制（线程安全，任意任务可调）。
    virtual void WifiReconfigure() = 0;
    // WiFi 断开：停当前连接，不删除已保存凭据。
    virtual void WifiDisconnect() = 0;
    // 系统信息快照（低频调用：进入信息视图 / 控制面查询时）。
    virtual SystemInfoSnapshot GetSystemInfo() = 0;
};

// ---------- Web 配置服务（工单 08：按需开启的设备端 HTTP 配置入口） ----------
// 真机 = esp_http_server 单文件内嵌页（host/web_config_server.cc，仅局域网、
// **扫码持会话 token**〔工单 60 S-07，取代 08 的"无鉴权"〕、10 分钟无请求自动
// 关闭）；模拟器 = Mock 占位（HTTP 本体不进模拟器，页面以占位 URL + 确定性
// mock token 渲染 QR）。设置页 textcfg 动作与 webcfg 页键位经本接口开关，
// 与 MCP self.webconfig.open / 串口 webcfg 命令收敛到同一宿主实现。
class WebConfigControl {
public:
    virtual ~WebConfigControl() = default;
    // 开启服务（幂等：已运行仅刷新空闲计时）；message 收屏显结果文案
    // （失败原因如"未连接 WiFi"）。UI 线程调用。
    virtual bool Open(std::string* message) = 0;
    // 关闭服务（幂等安全；webcfg 页退出/超时/手动 off 共用）。
    virtual void Close() = 0;
    virtual bool IsRunning() = 0;
    // 访问 URL（"http://<ip>/"，**不含** token）；空串 = 当前不可用（未连 WiFi）。
    // 屏显文本用（token 不上屏显文本，只在 QR 里）。
    virtual std::string GetUrl() = 0;
    // 扫码 URL（工单 60）= GetUrl() + "?t=<本窗口会话 token>"，QR 编码本串——
    // 手机扫码即自动持证。默认实现返回裸地址（无 token 语义 = 降级/占位）。
    virtual std::string GetScanUrl() { return GetUrl(); }
    // 距空闲自动关闭的剩余秒数（未运行返回 0）。
    virtual uint32_t IdleRemainingSeconds() = 0;
    // 页面脚注（真机 = 安全提示；模拟器 = "仅真机"说明）。
    virtual std::string GetNote() = 0;
};

// ---------- 图片浏览（工单 17：SD 卡 JPEG 列表 + 查看页解码数据源） ----------
// 真机 = host/pic_store.cc（FATFS 目录扫描 + esp_new_jpeg 解码，大图按预算
// 降采样防 PSRAM OOM）；模拟器 = sim/core MockPics（内置 fixture JPEG +
// LVGL 同源 TJpgDec 解码）。JPEG 解码是唯一平台相关环节；缩放/分类/抖动
// 纯逻辑在 apps/pics_model.*（两端同一份源码）。
struct PicFileInfo {
    std::string name;         // 文件名（不含目录；FAT LFN 可能含中文/空格）
    uint32_t size_bytes = 0;  // 0 = 未知
};

// 解码产物：RGB888 行主序。storage 可能含对齐前导（esp_new_jpeg 要求输出
// 16 字节对齐）：像素起点 = Rgb888()（= storage.data() + offset）。
// width/height = 解码降采样后的实际尺寸（可能小于原图）；orig_* = JPEG 头
// 原始尺寸（信息展示/日志用）。
struct PicDecoded {
    std::vector<uint8_t> storage;
    size_t offset = 0;
    int width = 0;
    int height = 0;
    int orig_width = 0;
    int orig_height = 0;

    const uint8_t* Rgb888() const { return storage.data() + offset; }
    size_t RgbSize() const { return static_cast<size_t>(width) * height * 3; }
    // 释放解码缓冲（页面 Destroy/切换图片时调用；渲染缓存归页面生命周期管）
    void Clear() {
        std::vector<uint8_t>().swap(storage);
        offset = 0;
        width = height = orig_width = orig_height = 0;
    }
};

// 解码提示：目标显示框尺寸。设备实现据此规划解码期降采样（中间缓冲 ≤
// 预算且尽量 ≥ 2× 框，见 PicPlanDecodeScale8）；Mock 可忽略（宿主内存充裕）。
struct PicDecodeHint {
    int box_w = 0;
    int box_h = 0;
};

class PicsProvider {
public:
    virtual ~PicsProvider() = default;
    // 存储是否就绪（真机 = SD 卡已挂载）。false → 页面显示 StatusMessage()。
    virtual bool Ready() = 0;
    // 降级/状态文案（空串 = 正常）：无卡 / 目录不存在 / 目录无图 各有文案。
    virtual std::string StatusMessage() = 0;
    // 当前生效的图片目录（绝对路径；空串 = 无）。带默认实现：接口只扩展。
    virtual std::string Directory() { return std::string(); }
    // JPEG 列表（文件名升序）。每次调用重新扫描（FAT 目录读，毫秒级；
    // 页面缓存于自身成员，仅在进入/删除后刷新，保证索引稳定）。
    virtual std::vector<PicFileInfo> List() = 0;
    // 按文件名删除（DeleteRhythm 真删动作）。name 含路径分隔符等非法字符 → false。
    virtual bool Remove(const std::string& name) = 0;
    // 解码为 RGB888（实现按 hint/预算可降采样输出）。失败返回 false，
    // err 收用户可见文案（损坏/非 JPEG/超大/内存不足）。同步阻塞调用，
    // 页面在 UI 线程调用前应先呈现"载入中"（反射屏全刷慢，需视觉反馈）。
    virtual bool Decode(const std::string& name, const PicDecodeHint& hint,
                        PicDecoded* out, std::string* err) = 0;
};

}  // namespace rlcd_ui

#endif  // RLCD_UI_FRAMEWORK_SERVICES_H
