param(
    [string]$InstallDir = "C:\Program Files\Undulate"
)

$ErrorActionPreference = "Stop"

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    Start-Process powershell.exe -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -InstallDir `"$InstallDir`"" -Wait
    exit $LASTEXITCODE
}

Write-Host "Stopping UndulateTray..."
Get-Process -Name "UndulateTray" -ErrorAction SilentlyContinue | Stop-Process -Force

$SvcExe = Join-Path $InstallDir "UndulateService.exe"
$ApoDll = Join-Path $InstallDir "UndulateAPO.dll"

if (Test-Path $SvcExe) {
    Write-Host "Uninstalling UndulateService..."
    & $SvcExe --uninstall-service
    Write-Host "Restoring original Windows endpoint FxProperties..."
    & $SvcExe --restore-all
}

if (Test-Path $ApoDll) {
    Write-Host "Unregistering UndulateAPO.dll..."
    Start-Process -FilePath "regsvr32.exe" -ArgumentList "/u /s `"$ApoDll`"" -Wait | Out-Null
}

Remove-ItemProperty -Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" -Name "Undulate" -ErrorAction SilentlyContinue

if (Test-Path $InstallDir) {
    Write-Host "Removing $InstallDir..."
    Start-Sleep -Milliseconds 400
    Remove-Item $InstallDir -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host "`nUndulate uninstalled and Windows audio endpoints restored."
