$ErrorActionPreference = "Continue"

$Clsid = "{9C4B7E2A-8F31-4D62-B9E4-7A1C3F5D2048}"
Write-Host "=== Undulate System Verification ==="
Write-Host "1. CLSID registered:       $(Test-Path "HKLM:\SOFTWARE\Classes\CLSID\$Clsid")"
Write-Host "2. AudioEngine APO reg:    $(Test-Path "HKLM:\SOFTWARE\Classes\AudioEngine\AudioProcessingObjects\$Clsid")"
$audioReg = Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio" -ErrorAction SilentlyContinue
Write-Host "3. DisableProtectedAudioDG: $($audioReg.DisableProtectedAudioDG)"

$svc = Get-Service -Name "UndulateService" -ErrorAction SilentlyContinue
Write-Host "4. UndulateService status: $(if ($svc) { $svc.Status } else { 'Not installed' })"

$tray = Get-Process -Name "UndulateTray" -ErrorAction SilentlyContinue
Write-Host "5. UndulateTray running:   $(if ($tray) { 'Yes (PID ' + $tray.Id + ')' } else { 'No' })"

$SvcExe = "C:\Program Files\Undulate\UndulateService.exe"
if (-not (Test-Path $SvcExe)) {
    $SvcExe = Join-Path (Split-Path -Parent $PSScriptRoot) "build\service\UndulateService.exe"
}
if (Test-Path $SvcExe) {
    Write-Host "`n6. Endpoint Status:"
    & $SvcExe --list-endpoints
}

$apoLog = "C:\ProgramData\Undulate\apo.log"
if (Test-Path $apoLog) {
    Write-Host "`n7. APO Diagnostic Log (C:\ProgramData\Undulate\apo.log):"
    Get-Content $apoLog -Tail 10
}

try {
    $st = Invoke-RestMethod -Uri "http://127.0.0.1:48123/api/state" -TimeoutSec 2
    Write-Host "`n8. Live Tray / Engine State:"
    Write-Host "   Active Device:    $($st.device.name) ($($st.device.windowsVolumeDb) dB)"
    Write-Host "   APO Active:       $($st.telemetry.apoActive) (Rate=$($st.telemetry.sampleRate) Hz, Frames=$($st.telemetry.processedFrames))"
} catch {
    Write-Host "`n8. Live Tray / Engine State: (Web API not reachable on port 48123)"
}
