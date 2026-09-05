# install-esp-idf.ps1 — ESP-IDF v6.0.2 安装（修正版：官方 v6.0+ 采用 EIM 安装管理器，旧版单文件安装器已废弃）
# 用法(需管理员):  .\install-esp-idf.ps1
# 说明: 本脚本不会假装能自动下载 EIM(下载页文件名不固定) —— 先引导你下载 EIM, 再执行安装命令
$ErrorActionPreference = 'Stop'

Write-Host @"

ESP-IDF v6.0.2 安装指引 (官方推荐: Espressif Installation Manager)

第 1 步  下载 EIM 安装器 (GUI 或 CLI 版均可, 约几十 MB):
        浏览器打开:  https://dl.espressif.com/dl/eim/
        若打不开, 用 winget:  winget install Espressif.EIM

第 2 步  安装 EIM (双击安装器, 按提示完成), 然后新开一个终端

第 3 步  安装 ESP-IDF v6.0.2:
        CLI 方式(最快):   eim install -i v6.0.2
        GUI 方式:         打开 EIM -> Custom Installation -> 版本 v6.0.2
                         -> 安装目录选 D:\Espressif (与现有 5.x 共存)

第 4 步  验证:
        在 'ESP-IDF 6.0 PowerShell' 快捷方式中运行:  idf.py --version
        应输出:  ESP-IDF v6.0.2

注意: 安装时确保磁盘剩余 >= 15GB; 网络下载工具链需 20-60 分钟。
如需无人值守自动安装, 下载 CLI 版 EIM 后执行:
        eim install -i v6.0.2 --install-dir D:\Espressif
"@ -ForegroundColor Cyan
