# Update the screen app over Wi-Fi (no USB cable). From the repo root in PowerShell:
#   tools/ota_upload.ps1 <screen-ip>          build env "home", then send it
#   tools/ota_upload.ps1 <screen-ip> -NoBuild send the last build as is
# The screen's address is on its About screen page. The screen runs a small update
# page on port 8032 (digest auth, user "screen", password OTA_PASSWORD from
# firmware/include/secrets.h). The PC only connects out, so no firewall change is needed.
# The password goes to curl on stdin: it is never on the command line or printed.
param([Parameter(Mandatory = $true)][string]$ScreenIp, [switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$fw = Join-Path $root 'firmware'
$m = Select-String -Path (Join-Path $fw 'include/secrets.h') -Pattern '^\s*#define\s+OTA_PASSWORD\s+"([^"]*)"' | Select-Object -First 1
if (-not $m -or -not $m.Matches[0].Groups[1].Value) { throw 'OTA_PASSWORD is not set in firmware/include/secrets.h' }
if (-not $NoBuild) {
  Push-Location $fw
  try { & "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e home; if ($LASTEXITCODE) { exit $LASTEXITCODE } } finally { Pop-Location }
}
$bin = Join-Path $fw '.pio/build/home/firmware.bin'
$size = (Get-Item $bin).Length
Write-Host "Sending $([math]::Round($size / 1KB)) KB to $ScreenIp ..."
"user = `"screen:$($m.Matches[0].Groups[1].Value)`"" | & curl.exe -K - --digest -sS --max-time 300 `
  -H 'Content-Type: application/octet-stream' --data-binary "@$bin" "http://${ScreenIp}:8032/update"
exit $LASTEXITCODE
