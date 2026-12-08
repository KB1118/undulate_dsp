$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
& (Join-Path $PSScriptRoot "build_and_test.ps1")

$DistDir = Join-Path $Root "dist\Undulate"
Get-Process -Name "UndulateTray" -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($DistDir, [System.StringComparison]::OrdinalIgnoreCase) } | Stop-Process -Force -ErrorAction SilentlyContinue
if (Test-Path $DistDir) {
    Remove-Item $DistDir -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $DistDir, (Join-Path $DistDir "assets"), (Join-Path $DistDir "web"), (Join-Path $DistDir "scripts") | Out-Null

Copy-Item (Join-Path $Root "build\apo\UndulateAPO.dll") $DistDir -Force
Copy-Item (Join-Path $Root "build\service\UndulateService.exe") $DistDir -Force
Copy-Item (Join-Path $Root "build\tray\UndulateTray.exe") $DistDir -Force
Copy-Item (Join-Path $Root "assets\*") (Join-Path $DistDir "assets") -Recurse -Force
Copy-Item (Join-Path $Root "web\*") (Join-Path $DistDir "web") -Recurse -Force
Copy-Item (Join-Path $PSScriptRoot "install_undulate.ps1") (Join-Path $DistDir "scripts") -Force
Copy-Item (Join-Path $PSScriptRoot "uninstall_undulate.ps1") (Join-Path $DistDir "scripts") -Force
Copy-Item (Join-Path $PSScriptRoot "verify_system.ps1") (Join-Path $DistDir "scripts") -Force

@"
@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\install_undulate.ps1" -SourceDir "%~dp0."
pause
"@ | Set-Content -Path (Join-Path $DistDir "Install-Undulate.cmd") -Encoding ASCII

@"
@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\uninstall_undulate.ps1"
pause
"@ | Set-Content -Path (Join-Path $DistDir "Uninstall-Undulate.cmd") -Encoding ASCII

Write-Host "`nPackaged self-contained distribution at: $DistDir"
