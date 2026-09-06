$eim = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Espressif.EIM-CLI_Microsoft.Winget.Source_8wekyb3d8bbwe\eim.exe"
$logDir = "D:\DSH\ESP-studyBuddy\scripts"
Start-Process -FilePath $eim `
  -ArgumentList @('install','-i','v6.0.2','-p','D:\Espressif','-n','true','-a','true',
                  '--pypi-mirror','https://mirrors.aliyun.com/pypi/simple/',
                  '--log-file',"$logDir\eim-install.log") `
  -RedirectStandardOutput "$logDir\eim-stdout.log" `
  -RedirectStandardError "$logDir\eim-stderr.log" `
  -WindowStyle Hidden
Write-Host "EIM install launched"
