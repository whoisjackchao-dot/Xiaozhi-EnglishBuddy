# 模拟器测试一键入口（工单 03）：
#   阶段 1（秒级）：纯逻辑断言（按键状态机 / Mock 服务 / PNG 编码器）——g++ 直编，不依赖 LVGL；
#   阶段 2（分钟级，增量缓存后秒级）：渲染快照断言（LVGL + hello 页 + 1-bit 阈值管线）——CMake/Ninja。
# 用法：pwsh -File sim/tests/run_sim_tests.ps1
# 依赖：g++、cmake、ninja（MinGW/WinLibs 在 PATH）。
$ErrorActionPreference = 'Stop'
$testsDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$simDir = (Resolve-Path (Join-Path $testsDir '..')).Path
$boardDir = (Resolve-Path (Join-Path $simDir '..')).Path

# ---- 阶段 1：纯逻辑（无 LVGL）----
Write-Host "== 阶段 1：模拟器核心纯逻辑测试 ==" -ForegroundColor Cyan
$exe = Join-Path $env:TEMP 'rlcd_sim_core_test.exe'
$mainDir = (Resolve-Path (Join-Path $boardDir '..\..')).Path
$sources = @(
    (Join-Path $boardDir 'ui\framework\key_state_machine.cc'),
    (Join-Path $boardDir 'ui\apps\calendar_model.cc'),
    (Join-Path $boardDir 'ui\apps\memo_model.cc'),
    (Join-Path $boardDir 'ui\apps\english_model.cc'),
    (Join-Path $boardDir 'ui\apps\english_tools.cc'),
    (Join-Path $boardDir 'ui\apps\music_model.cc'),
    (Join-Path $boardDir 'ui\apps\recorder_model.cc'),
    (Join-Path $boardDir 'ui\apps\wav_format.cc'),
    (Join-Path $mainDir 'lunar\lunar_calendar.cc'),
    (Join-Path $simDir 'core\mock_services.cc'),
    (Join-Path $simDir 'core\pic_fixtures.cc'),
    (Join-Path $simDir 'core\png_writer.cc'),
    (Join-Path $testsDir 'test_sim_core.cc')
)
Push-Location $boardDir
& g++ -std=c++17 -Wall -Wextra -Werror -I . -I $mainDir @sources -o $exe
if ($LASTEXITCODE -ne 0) { Pop-Location; Write-Host "阶段 1 编译失败" -ForegroundColor Red; exit 1 }
& $exe
$coreExit = $LASTEXITCODE
Pop-Location

# ---- 阶段 2：渲染快照（LVGL，CMake 原生构建）----
Write-Host "`n== 阶段 2：渲染快照测试（LVGL 原生构建）==" -ForegroundColor Cyan
Push-Location $simDir
cmake -B build/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ . | Out-Null
if ($LASTEXITCODE -ne 0) { Pop-Location; Write-Host "CMake configure 失败" -ForegroundColor Red; exit 1 }
cmake --build build/native --target rlcd_sim_tests
if ($LASTEXITCODE -ne 0) { Pop-Location; Write-Host "阶段 2 编译失败" -ForegroundColor Red; exit 1 }
& .\build\native\rlcd_sim_tests.exe
$renderExit = $LASTEXITCODE
Pop-Location

# ---- 阶段 3（工单 31，可选）：QR 矩阵离线验证（python qrcode/numpy/cv2）----
# 依赖缺失时跳过不阻塞（pip install qrcode numpy opencv-python-headless 启用）；
# 输入 = 阶段 2 §12 写出的 %TEMP%\rlcd_sim_webcfg_snapshot.png
# 工单 51（审计 Q-03）：跳过时如实报告"未执行"——旧文案把跳过打印成"全部通过：
# …QR 离线验证"（假绿）；QR 的强制门禁在 check_all.ps1 独立 qr 段（-Strict 必需）。
Write-Host "`n== 阶段 3：QR 矩阵离线验证（工单 31）==" -ForegroundColor Cyan
$qrExit = 0
$qrRan = $false
python -c "import qrcode, numpy, cv2" 2>$null
if ($LASTEXITCODE -eq 0) {
    python (Join-Path $testsDir 'verify_qr.py')
    $qrExit = $LASTEXITCODE
    $qrRan = ($qrExit -eq 0)
} else {
    Write-Host "跳过：python 依赖缺失（qrcode/numpy/opencv-python-headless）" -ForegroundColor Yellow
}

if ($coreExit -eq 0 -and $renderExit -eq 0 -and $qrExit -eq 0) {
    if ($qrRan) {
        Write-Host "`n全部通过：模拟器核心 + 渲染快照 + QR 离线验证" -ForegroundColor Green
    } else {
        Write-Host "`n通过（QR 离线验证未执行——python 依赖缺失被跳过；覆盖口径见 check_all qr 段）：模拟器核心 + 渲染快照" -ForegroundColor Yellow
    }
    exit 0
}
Write-Host "`n存在失败（core=$coreExit render=$renderExit qr=$qrExit）" -ForegroundColor Red
exit 1
