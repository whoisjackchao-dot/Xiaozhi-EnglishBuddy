# install-docker.ps1 — Docker Desktop 静默安装（需管理员 PowerShell 运行）
# 用法: 以管理员打开 PowerShell, cd 到本目录, 执行: .\install-docker.ps1
$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Host "请以管理员身份运行 PowerShell 再执行本脚本" -ForegroundColor Red; exit 1
}
if (Get-Command docker -ErrorAction SilentlyContinue) { Write-Host "Docker 已安装, 跳过"; exit 0 }

$installer = "$env:TEMP\DockerDesktopInstaller.exe"
$url = 'https://desktop.docker.com/win/main/amd64/Docker%20Desktop%20Installer.exe'
Write-Host "下载 Docker Desktop 安装器 (约 500MB)..."
Invoke-WebRequest -Uri $url -OutFile $installer -UseBasicParsing

Write-Host "静默安装中 (约 5-10 分钟)..."
$proc = Start-Process -FilePath $installer -ArgumentList 'install','--quiet','--accept-license' -Wait -PassThru
if ($proc.ExitCode -ne 0) { Write-Host "安装器退出码 $($proc.ExitCode), 请改用图形安装: 直接双击 $installer" -ForegroundColor Yellow; exit $proc.ExitCode }

Write-Host "启动 Docker Desktop (首次启动需 1-2 分钟)..."
Start-Process 'C:\Program Files\Docker\Docker\Docker Desktop.exe'
Write-Host "等待 Docker 引擎就绪..."
$ok = $false
foreach ($i in 1..24) {
    Start-Sleep 5
    $v = docker info --format '{{.ServerVersion}}' 2>$null
    if ($LASTEXITCODE -eq 0 -and $v) { Write-Host "Docker 引擎就绪, 版本 $v" -ForegroundColor Green; $ok = $true; break }
}
if (-not $ok) { Write-Host "引擎未就绪: 可能需要重启电脑 (WSL2/Hyper-V 组件), 重启后再运行 docker info 验证" -ForegroundColor Yellow }
docker --version
