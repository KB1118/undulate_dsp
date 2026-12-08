param(
    [string]$SourceDir = "",
    [string]$InstallDir = "C:\Program Files\Undulate"
)

$ErrorActionPreference = "Stop"

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    $argList = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    if ($SourceDir) { $argList += " -SourceDir `"$SourceDir`"" }
    if ($InstallDir) { $argList += " -InstallDir `"$InstallDir`"" }
    Start-Process powershell.exe -Verb RunAs -ArgumentList $argList -Wait
    exit $LASTEXITCODE
}

try {
$Root = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($SourceDir)) {
    if (Test-Path (Join-Path $Root "UndulateAPO.dll")) {
        $SourceDir = $Root
    } else {
        $SourceDir = Join-Path $Root "dist\Undulate"
    }
}

if (-not (Test-Path (Join-Path $SourceDir "UndulateAPO.dll"))) {
    throw "UndulateAPO.dll not found in '$SourceDir'. Run scripts\build_dist.ps1 first."
}

Write-Host "Stopping any running Undulate processes..."
Get-Process -Name "UndulateTray" -ErrorAction SilentlyContinue | Stop-Process -Force
$svc = Get-Service -Name "UndulateService" -ErrorAction SilentlyContinue
if ($svc -and $svc.Status -ne "Stopped") {
    Stop-Service -Name "UndulateService" -Force -ErrorAction SilentlyContinue
}
Start-Sleep -Milliseconds 400

Write-Host "Installing files to $InstallDir..."
New-Item -ItemType Directory -Force -Path $InstallDir, (Join-Path $InstallDir "assets"), (Join-Path $InstallDir "web") | Out-Null
Copy-Item (Join-Path $SourceDir "UndulateAPO.dll") $InstallDir -Force
Copy-Item (Join-Path $SourceDir "UndulateService.exe") $InstallDir -Force
Copy-Item (Join-Path $SourceDir "UndulateTray.exe") $InstallDir -Force
Copy-Item (Join-Path $SourceDir "assets\*") (Join-Path $InstallDir "assets") -Recurse -Force
Copy-Item (Join-Path $SourceDir "web\*") (Join-Path $InstallDir "web") -Recurse -Force

Write-Host "Granting audiodg.exe (LOCAL SERVICE / Audiosrv) read & execute permissions..."
& icacls.exe $InstallDir /grant "*S-1-5-19:(OI)(CI)(RX)" /grant "BUILTIN\Users:(OI)(CI)(RX)" /grant "*S-1-15-2-1:(OI)(CI)(RX)" /T /Q | Out-Null

$ApoDll = Join-Path $InstallDir "UndulateAPO.dll"
$SvcExe = Join-Path $InstallDir "UndulateService.exe"
$TrayExe = Join-Path $InstallDir "UndulateTray.exe"

Write-Host "Registering UndulateAPO.dll..."
$regProc = Start-Process -FilePath "regsvr32.exe" -ArgumentList "/s `"$ApoDll`"" -Wait -PassThru
if ($regProc.ExitCode -ne 0) {
    throw "regsvr32 failed with exit code $($regProc.ExitCode)"
}

Write-Host "Attaching UndulateAPO to active audio endpoints..."
& $SvcExe --hook-all
if ($LASTEXITCODE -ne 0) {
    throw "UndulateService --hook-all failed"
}

Write-Host "Installing and starting UndulateService..."
& $SvcExe --install-service
if ($LASTEXITCODE -ne 0) {
    throw "UndulateService --install-service failed"
}
$svcCheck = Get-Service -Name "UndulateService" -ErrorAction Stop
if ($svcCheck.Status -ne "Running") {
    throw "UndulateService is not running (status: $($svcCheck.Status))"
}

Write-Host "Enabling Launch at startup and starting UndulateTray (un-elevated)..."
Set-ItemProperty -Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" -Name "Undulate" -Value "`"$TrayExe`""
Start-Process -FilePath "explorer.exe" -ArgumentList "`"$TrayExe`""
Start-Sleep -Milliseconds 900

$verifyScript = Join-Path $PSScriptRoot "verify_system.ps1"
if (Test-Path $verifyScript) {
    Write-Host ""
    & $verifyScript
}

Write-Host "`nUndulate installed and running! Check the system tray icon."
} catch {
    Write-Host "`nINSTALL FAILED: $($_.Exception.Message)" -ForegroundColor Red
    Read-Host "Press Enter to close"
    exit 1
}
