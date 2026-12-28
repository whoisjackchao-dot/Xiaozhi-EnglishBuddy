# InkSlate · 墨石板

**微雪 ESP32-S3-RLCD-4.2（4.2" 400×300 1-bit 反射屏）的 AI 桌面终端固件**——App 化仪表盘 UI + 完整小智 AI 语音能力。

*An app-style 1-bit dashboard firmware with a full AI voice assistant for the Waveshare ESP32-S3-RLCD-4.2 reflective LCD, built on [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) (MIT).*

<p align="center">
  <img src="docs/screenshots/29_home_idle.png" alt="主页仪表盘" width="48%">
  <img src="docs/screenshots/30_home_chat.png" alt="对话态" width="48%">
  <img src="docs/screenshots/04_weather.png" alt="天气 v2" width="48%">
  <img src="docs/screenshots/07_worldclock.png" alt="世界时钟昼夜地图" width="48%">
</p>

## ✨ 特性

- **主页仪表盘**：反色圆角横幅时钟（时间/日期/日出日落）+ 九宫格天气指标（温度/体感/湿度/UV/风/降水概率/气压/能见度/云量/温度范围）+ 日程与备忘栏 + 24 种胶囊眼表情；对话时原地切换为头像+文字小态
- **AI 语音（xiaozhi）**：唤醒词"你好小智"，约 25 个 MCP 语音工具——导航/备忘/日程/天气/番茄钟/音乐/录音/亮度音量等全部可语音控制
- **天气 App**：QWeather now/7d/24h，五段紧凑布局 + 24 小时温度折线/降水柱状图（当前时刻标记）
- **世界时钟**：昼夜晨昏线世界地图（太阳位置实时计算）+ 三城市时间/日出日落/昼长/DST
- **农历月历 + 日视图**：完整农历/节气，Outlook 风格单日时间轴，日程 imminent 反白提醒
- **备忘 App**：NVS 持久化，语音（"记一下…"/"第一条完成了"）、Web 配置页、按键三通道管理
- **按键视觉反馈**：按下时屏幕顶部压出凸起（跟手动画），长按阈值（550ms）瞬间浮出语义词牌并**立即执行**，双击语义词牌+双脉冲——减少误操作
- **音乐/录音机/图片浏览/番茄钟/设置**：SD 卡本地播放（mp3/wav）+ AI 推流歌词页；统一删除节奏（待删闪烁→确认/取消/4s 超时）
- **Web 配置页**：配网 QR 码、天气 API、备忘管理，手机浏览器全搞定
- **1-bit 渲染纪律**：全部页面局部刷新（分钟跳字不整屏闪）、反射屏抖动算法（照片 Floyd-Steinberg/图形 Bayer 自动判别）
- **Unifont 全局字体体系**：小字域（状态栏/提示行/内容/词牌）统一 GNU Unifont 16 1bpp 点阵（3500 常用中文 + GB2312 全角标点），大字号保留原厂字体；固件较 v1.2 反瘦 855KB
- **QWeather 归属展示**：数据页（主页两态/天气数据态）提示行带右端 5×7 小字 `By QWeather`（归因随数据视图，引导/降级态隐藏）
- **天气韧性**：端点级退避重试（2/3.5/5 分钟 + jitter、上限 3 轮、重试轮只拉失败端点、逐端点成功才覆盖）+ 任一端点成功即活刷新；`weather status` 可见连败计数；手动刷新全量清零逃生门
- **Web 配置页加固**：QR 随机会话 token 闸门（无 token 读敏感/改全拒）+ 天气 Key GET 掩码 + 和风 host 官方域白名单（ADR-0002）
- **英语打卡 App（M1/M2）**：打开即进入每日微任务（3–6 年级样本词库，新词学习卡 + 词义/语境/拼写小测 + 即时反馈 + 错题当天再练 + 自动打卡）；设备端 MCP `self.english.open/today/answer/next/progress` 与等价串口命令；纯本地、合成数据、无音频/真实用户数据（真机/真实 MCP 通联未验证）

## 🖥️ 没有硬件？浏览器直接玩

WASM 模拟器**免构建**：双击打开

```
main/boards/waveshare-s3-rlcd-4.2/sim/dist/standalone/index.html
```

键盘 `B`/`→` = BOOT 键，`K`/`←` = KEY 键；**按住**触发长按（550ms，可看凸起+词牌反馈），连按两下 = 双击，`P` = 导出 PNG。右侧面板可注入天气/日程/备忘等演示数据、切换全部页面状态。

## 🔧 硬件

[Waveshare ESP32-S3-RLCD-4.2](https://www.waveshare.net/wiki/ESP32-S3-RLCD-4.2)：ESP32-S3 16MB Flash / 8MB PSRAM，4.2" 400×300 单色反射屏（ST7305），双麦 ES7210 + 喇叭 ES8311，BOOT/KEY 两键，TF 卡座（音乐/录音/图片可选）。

### 真机实拍

照片中的开发板装在 3D 打印保护壳内（带折叠支架）。反射屏无背光，以下为室内自然光下的实际显示效果：

| 主页仪表盘 | 天气页 | 世界时钟 |
|:---:|:---:|:---:|
| ![主页仪表盘](docs/screenshots/hw_front_home.jpg) | ![天气页](docs/screenshots/hw_front_weather.jpg) | ![世界时钟](docs/screenshots/hw_front_worldclock.jpg) |

| 背面（喇叭孔 + 折叠支架） | 侧面（TF 卡座 / USB-C） |
|:---:|:---:|
| ![背面](docs/screenshots/hw_back.jpg) | ![侧面](docs/screenshots/hw_side.jpg) |

## 🚀 烧录与构建

### 在线烧录（免构建，推荐）

打开 [鹿戴马固件中心 · InkSlate 页面](https://www.16302.com/firmwarehub/zyTYq4n)，选择版本 →「单设备烧录」→ 按提示选串口连接（桌面版 Chrome / Edge）；自备本地 bin 走 [本地烧录](https://www.16302.com/localinit)，识别不到串口用 [烧写诊断向导](https://www.16302.com/flashdoctor)。

### 源码构建（开发者）

依赖：**ESP-IDF v5.5.6**、Windows + PowerShell（脚本为 pwsh；Linux/macOS 可参照手动步骤）。

```powershell
# 1. 一键引导（幂等）：set-target + sdkconfig 板型四行 + secret_config.h 模板复制
pwsh -File scripts/setup_build.ps1

# 2. 天气功能（可选）：编辑 main/boards/waveshare-s3-rlcd-4.2/secret_config.h
#    填入 QWeather API Key/Host（https://dev.qweather.com 免费订阅即可，含 24h 接口）
#    也可以烧录后在 Web 配置页里填（存 NVS，重刷不丢）

# 3. 构建
. <你的IDF路径>/export.ps1
idf.py build

# 4. 烧录（COMx 换成你的串口）
idf.py -p COMx flash
```

本板 USB-Serial-JTAG 有已知怪癖：烧录报 `Could not open COMx` 时用兜底脚本 `python scripts/rlcd_flash.py --port COMx`；烧完停在下载模式（屏不亮）时断电重上电。串口验证用 `scripts/rlcd_serial_capture.py`（不要用 `idf.py monitor`）。详见 [AGENTS.md](AGENTS.md) 与板级 [README](main/boards/waveshare-s3-rlcd-4.2/README.md)。

首次开机：屏幕出配网 QR 码 → 手机扫码进 Web 配置页 → 填 WiFi → 待命可用（语音对话无需注册；定制模型/音色见下节）。

## 🔑 服务申请（均可免费）

### 天气数据 · 和风天气 QWeather

1. 在 [和风天气开发平台](https://dev.qweather.com/) 注册账号（免费订阅即可）
2. 控制台 → 项目管理 → 创建项目，获得 **API Key**；同时记下账号专属的 **API Host**（形如 `xxxx.qweatherapi.com`）
3. 免费订阅覆盖本固件用到的全部接口：实时天气、7 天预报、24 小时逐小时，以及气压/能见度/云量等扩展指标
4. 填入设备：开机扫配网 QR 码进 Web 配置页 →「天气」栏填 Key/Host/城市（存 NVS，重刷不丢）；填写细节见 [USER_MANUAL §7](docs/USER_MANUAL.md)
5. 不填也能用：天气区显示申请引导，其余功能不受影响

> 注：v1.4 起固件使用 QWeather **v1 API**（`/weather/v1/current|daily|hourly`）；旧 v7 API 将于 2027-08-31 停服、2026-12-20 起新注册账号不可用——本仓库实现即 v1，申请 Key 后无需额外操作。

### 小智 AI · 注册与设备绑定

- **不注册直接用**：配网后设备自动连 [小智官方服务器](https://xiaozhi.me)，语音对话开箱即用
- **注册解锁定制**：在 xiaozhi.me 注册并登录控制台，绑定设备后可按设备修改**大模型、音色、记忆与角色设定**等
- **绑定方式（4 位激活码）**：设备处于未绑定状态时，开机会在屏幕显示并语音播报 4 位激活码；在官网输入该码即完成绑定
- **看不到激活码？** 激活码是"未绑定设备"的一次性绑定仪式：设备若已绑定（或想换绑定账号），先在控制台解绑该设备，或重置设备身份（擦除 NVS 后重刷，见 [AGENTS.md](AGENTS.md)），下次开机即重新弹码
- **自建服务器**（开发者可选）：部署 [xiaozhi-esp32-server](https://github.com/xinnan-tech/xiaozhi-esp32-server) 后，把设备 OTA 地址指向自建端点（NVS `wifi.ota_url`，开发向操作），走 websocket 协议、无需激活码

## 🎛️ 按键

| 键 | 短按 | 长按 550ms | 双击 |
|---|---|---|---|
| **BOOT** | 下一项/下一页 | 回主页/主菜单（全局兜底） | 语音对话开关 |
| **KEY** | 上一项 | 确认/进入（列表页进入待删节奏） | 页内次要动作（播放/勾选/滚动…） |

按下即有**顶部凸起**视觉反馈；长按到阈值瞬间浮出**语义词牌**（显示该页该键长按功能）并立即执行；双击出语义词牌+双脉冲。完整键位表见 [docs/USER_MANUAL.md](docs/USER_MANUAL.md)。

## 📖 文档

- [docs/USER_MANUAL.md](docs/USER_MANUAL.md) —— 用户手册（开箱/配网/按键/9 App/语音指令大全/串口命令/Web 配置/SD 目录/FAQ）
- [docs/english-checkin.md](docs/english-checkin.md) —— 英语打卡 App（M1/M2）：页面键位、MCP/串口契约、测试命令与明确限制
- [main/boards/waveshare-s3-rlcd-4.2/README.md](main/boards/waveshare-s3-rlcd-4.2/README.md) —— 板级开发文档
- [main/boards/waveshare-s3-rlcd-4.2/ui/README.md](main/boards/waveshare-s3-rlcd-4.2/ui/README.md) —— UI 框架架构（页面契约/锁模型/新增 App 指南）
- [main/boards/waveshare-s3-rlcd-4.2/sim/README.md](main/boards/waveshare-s3-rlcd-4.2/sim/README.md) —— 模拟器（WASM/SDL、测试体系）
- [docs/screenshots/](docs/screenshots/) —— 全部 32 张页面截图（v1.3 基线：Unifont 点阵小字 + 按键反馈瞬时态）+ 5 张真机实拍（`hw_*.jpg`）
- [AGENTS.md](AGENTS.md) —— AI 辅助开发（agent）约定

## 🧪 测试

宿主测试 + 模拟器渲染断言全在仓库内：`pwsh -File scripts/check_all.ps1`（clean shell 运行；format/host 10180/sim 296+2334/QR/lunar 74802 项）。

## 🙏 致谢与许可

**MIT License**（见 [LICENSE](LICENSE)）。

- 基于 [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32)（Terrence / 78 及全体贡献者，MIT）；板级支持源自 [ZhouhaoJiang/xiaozhi-esp32](https://github.com/ZhouhaoJiang/xiaozhi-esp32) 分支
- [GNU Unifont](https://unifoundry.com/unifont/) 16.0.04 点阵字体（© Roman Czyborra et al.，OFL-1.1 / GPLv2+字体嵌入例外；字形位图作为数据嵌入，见 `main/boards/waveshare-s3-rlcd-4.2/assets/unifont/`）
- [LVGL](https://lvgl.io)、[QWeather API](https://dev.qweather.com)、Espressif ESP-IDF 组件生态
