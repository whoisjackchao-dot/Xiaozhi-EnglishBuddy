foreach ($u in @('https://github.com','https://dl.espressif.com','https://gitee.com','https://pypi.org')) {
  try {
    $r = Invoke-WebRequest -Uri $u -UseBasicParsing -TimeoutSec 8 -Method Head
    Write-Host "$u -> $($r.StatusCode)"
  } catch {
    Write-Host "$u -> FAIL"
  }
}
