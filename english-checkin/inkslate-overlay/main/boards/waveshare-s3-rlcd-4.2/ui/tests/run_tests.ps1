# 宿主端框架测试 + include 审计（MinGW g++，不烧录、不进设备）。
# 用法：pwsh -File ui/tests/run_tests.ps1
# 依赖：g++（MinGW，在 PATH）、python。
$ErrorActionPreference = 'Stop'
$testsDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$boardDir = (Resolve-Path (Join-Path $testsDir '..\..')).Path
# 工单 22：test_framework.cc 第 16 节引用 main/ota_server_time.h（设备同源纯函数头）
$repoRoot = (Resolve-Path (Join-Path $boardDir '..\..\..')).Path

$exe = Join-Path $env:TEMP 'rlcd_ui_fw_test.exe'
$engExe = Join-Path $env:TEMP 'rlcd_english_test.exe'
$mainDir = (Resolve-Path (Join-Path $boardDir '..\..')).Path
$engSources = @(
    (Join-Path $boardDir 'ui\apps\english_model.cc'),
    (Join-Path $boardDir 'ui\apps\english_tools.cc'),
    (Join-Path $boardDir 'ui\tests\test_english.cc')
)
$sources = @(
    (Join-Path $boardDir 'ui\framework\page_registry.cc'),
    (Join-Path $boardDir 'ui\framework\ui_router.cc'),
    (Join-Path $boardDir 'ui\framework\delete_rhythm.cc'),
    (Join-Path $boardDir 'ui\framework\chat_flow_policy.cc'),
    (Join-Path $boardDir 'ui\framework\key_semantics.cc'),
    (Join-Path $boardDir 'ui\framework\key_feedback_model.cc'),
    # 工单 54 §27 联动断言：真实状态机喂反馈模型（阈值执行/抑制边界同源验证）
    (Join-Path $boardDir 'ui\framework\key_state_machine.cc'),
    (Join-Path $boardDir 'ui\apps\menu_model.cc'),
    (Join-Path $boardDir 'ui\apps\music_model.cc'),
    (Join-Path $boardDir 'ui\apps\pomodoro_model.cc'),
    (Join-Path $boardDir 'ui\apps\recorder_model.cc'),
    (Join-Path $boardDir 'ui\apps\wav_format.cc'),
    (Join-Path $boardDir 'ui\apps\chat_model.cc'),
    (Join-Path $boardDir 'ui\apps\settings_model.cc'),
    (Join-Path $boardDir 'ui\apps\webcfg_model.cc'),
    (Join-Path $boardDir 'ui\apps\calendar_model.cc'),
    (Join-Path $boardDir 'ui\apps\dayview_model.cc'),
    (Join-Path $mainDir 'lunar\lunar_calendar.cc'),
    (Join-Path $mainDir 'lunar\solar_position.cc'),
    (Join-Path $boardDir 'ui\apps\worldclock_model.cc'),
    (Join-Path $boardDir 'ui\apps\weather_model.cc'),
    (Join-Path $boardDir 'ui\apps\hour_chart_model.cc'),
    (Join-Path $boardDir 'ui\apps\pics_model.cc'),
    (Join-Path $boardDir 'ui\apps\home_model.cc'),
    (Join-Path $boardDir 'ui\apps\memo_model.cc'),
    (Join-Path $testsDir 'test_framework.cc')
)

Write-Host "== 编译宿主框架测试 ==" -ForegroundColor Cyan
& g++ -std=c++17 -Wall -Wextra -Werror -I $boardDir -I $mainDir -I $repoRoot @sources -o $exe
if ($LASTEXITCODE -ne 0) { Write-Host "编译失败" -ForegroundColor Red; exit 1 }

Write-Host "== 运行宿主框架测试 ==" -ForegroundColor Cyan
# 工单 34：真机来源 WAV 样本目录（gitignored test/testfile/record；缺失时相关断言自动跳过）
$env:RLCD_WAV_SAMPLES = Join-Path $repoRoot 'test\testfile\record'
& $exe
$testExit = $LASTEXITCODE

Write-Host "`n== 英语打卡 M1/M2 目标测试 ==" -ForegroundColor Cyan
& g++ -std=c++17 -Wall -Wextra -Werror -I $boardDir @engSources -o $engExe
if ($LASTEXITCODE -ne 0) { Write-Host "英语测试编译失败" -ForegroundColor Red; exit 1 }
& $engExe
$engExit = $LASTEXITCODE

Write-Host "`n== include 审计 ==" -ForegroundColor Cyan
python (Join-Path $testsDir 'audit_includes.py')
$auditExit = $LASTEXITCODE

Write-Host "`n== contract 审计（工单 14：legacy 清零/注册完整/按键单路径） ==" -ForegroundColor Cyan
python (Join-Path $testsDir 'audit_contract.py')
$contractExit = $LASTEXITCODE

Write-Host "`n== 构建配置持久化审计（工单 31：QR 开关载体守门） ==" -ForegroundColor Cyan
python (Join-Path $testsDir 'audit_build_config.py')
$buildCfgExit = $LASTEXITCODE

if ($testExit -eq 0 -and $engExit -eq 0 -and $auditExit -eq 0 -and $contractExit -eq 0 -and $buildCfgExit -eq 0) {
    Write-Host "`n全部通过：宿主测试 + 英语打卡测试 + include 审计 + contract 审计 + 构建配置审计" -ForegroundColor Green
    exit 0
}
Write-Host "`n存在失败（test=$testExit english=$engExit audit=$auditExit contract=$contractExit buildcfg=$buildCfgExit）" -ForegroundColor Red
exit 1
