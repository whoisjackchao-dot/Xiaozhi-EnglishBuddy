# install-esp-idf.ps1 — ESP-IDF v6.0.2 静默安装（需管理员 PowerShell 运行）
# 用法: .\install-esp-idf.ps1                自动下载在线安装器
#       .\install-esp-idf.ps1 -InstallerPath "C:\下载\esp-idf-v6.0.2-x86_64-windows-online.exe"
param([string]$InstallerPath)
$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Host "请以管理员身份运行 PowerShell 再执行本脚本" -ForegroundColor Red; exit 1
}
if (Get-Command idf.py -ErrorAction SilentlyContinue -CommandType ExternalScript,Application) { Write-Host "idf.py 已在 PATH, 跳过"; exit 0 }

$ver = 'v6.0.2'
$candidates = @(
    "https://dl.espressif.com/dl/idf-installer/esp-idf-$ver-x86_64-windows-online.exe",
    "https://dl.espressif.cn/dl/idf-installer/esp-idf-$ver-x86_64-windows-online.exe",
    "https://github.com/espressif/idf-installer/releases/download/$ver/esp-idf-$ver-x86_64-windows-online.exe"
)
$installer = "$env:TEMP\esp-idf-$ver-setup.exe"
$downloaded = $false
foreach ($url in $candidates) {
    Write-Host "尝试下载: $url"
    try {
        Invoke-WebRequest -Uri $url -OutFile $installer -UseBasicParsing -TimeoutSec 600
        if ((Get-Item $installer).Length -gt 1MB) { $downloaded = $true; Write-Host "下载成功 ($('{0:N0}' -f (Get-Item $installer).Length) 字节)"; break }
    } catch { Write-Host "  失败: $($_.Exception.Message)" -ForegroundColor Yellow }
}
if (-not $downloaded) {
    Write-Host @"
自动下载失败。请手动下载 (浏览器打开任一地址):
  https://dl.espressif.com/dl/idf-installer/
  https://github.com/espressif/idf-installer/releases
选择 esp-idf-$ver-x86_64-windows-online.exe (在线安装器, 约 3MB) 或 offline 版 (约 2GB, 离线更稳),
保存后运行: .\install-esp-idf.ps1 -InstallerPath "下载的exe路径"
"@ -ForegroundColor Yellow; exit 2
}

if ($InstallerPath) { $installer = $InstallerPath; $downloaded = (Test-Path $installer) }

Write-Host "静默安装 ESP-IDF $ver (在线安装器需 20-60 分钟, 视网络)..."
$proc = Start-Process -FilePath $installer -ArgumentList '/S' -Wait -PassThru
Write-Host "安装器退出码 $($proc.ExitCode) (0/3010 = 成功)"
if ($proc.ExitCode -notin 0,3010) {
    Write-Host "静默安装失败, 改用图形安装: 双击 $installer, 组件保持默认 (含 ESP32-S3), 目标盘可选 D:" -ForegroundColor Yellow
    exit $proc.ExitCode
}
Write-Host @"
安装完成。验证方式:
  1. 开始菜单找 'ESP-IDF 6.0 PowerShell' 快捷方式并打开
  2. 在其中运行: idf.py --version
  3. 后续固件任务 (计划B Task4+) 请在 ESP-IDF PowerShell 中进行
注意: 安装时若 C 盘空间不足 (<15GB), 图形安装时可把 IDF 目录与 Tools 目录改到 D:\Espressif
"@ -ForegroundColor Green

