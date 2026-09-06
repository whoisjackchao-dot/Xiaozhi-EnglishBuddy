$ErrorActionPreference = 'Continue'
$log = "D:\DSH\ESP-studyBuddy\scripts\idf-manual-install.log"
function Log($msg) { "$(Get-Date -Format 'HH:mm:ss') $msg" | Tee-Object -FilePath $log -Append }

# 0. 清理 EIM 残留
if (Test-Path 'D:\Espressif\v6.0.2') { Remove-Item -Recurse -Force 'D:\Espressif\v6.0.2' }
Log "cleaned v6.0.2 leftover"

# 1. 作用域限定的 github->乐鑫中国镜像改写（只影响 espressif org，xiaozhi 的 github.com/78 不受影响）
git config --global url."https://git.espressif.com.cn/espressif/".insteadOf "https://github.com/espressif/"
Log "insteadOf mirror set (espressif org only)"

# 2. 浅克隆 v6.0.2（含子模块）
Log "cloning esp-idf v6.0.2 ..."
git clone --depth 1 --branch v6.0.2 --recurse-submodules --shallow-submodules `
  https://git.espressif.com.cn/espressif/esp-idf.git D:\Espressif\v6.0.2\esp-idf 2>&1 | Select-Object -Last 5 | Tee-Object -FilePath $log -Append
if ($LASTEXITCODE -ne 0) { Log "CLONE FAILED"; exit 1 }
Log "clone done"

# 3. 移除镜像改写，避免影响后续 xiaozhi 等仓库
git config --global --unset url."https://git.espressif.com.cn/espressif/".insteadOf
Log "insteadOf removed"

# 4. 安装工具链（IDF_TOOLS_PATH 与既有 5.x 共存于 D:\Espressif）
$env:IDF_TOOLS_PATH = 'D:\Espressif'
Log "running install.ps1 (tools -> D:\Espressif) ..."
& 'D:\Espressif\v6.0.2\esp-idf\install.ps1' 2>&1 | Select-Object -Last 15 | Tee-Object -FilePath $log -Append
Log "install.ps1 exit=$LASTEXITCODE"

# 5. 验证
Log "verifying idf.py --version ..."
& powershell -NoProfile -ExecutionPolicy Bypass -Command ". 'D:\Espressif\v6.0.2\esp-idf\export.ps1'; idf.py --version" 2>&1 | Select-Object -Last 3 | Tee-Object -FilePath $log -Append
Log "ALL DONE"
