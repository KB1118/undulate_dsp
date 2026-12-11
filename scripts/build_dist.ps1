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

Write-Host "`nBuilding standalone GUI installer (dist\UndulateSetup-x64.exe)..."
$InstBuildDir = Join-Path $Root "build\installer"
New-Item -ItemType Directory -Force -Path $InstBuildDir | Out-Null

$ZipPayload = Join-Path $InstBuildDir "undulate_payload.zip"
if (Test-Path $ZipPayload) { Remove-Item $ZipPayload -Force }
Compress-Archive -Path (Join-Path $DistDir "*") -DestinationPath $ZipPayload -CompressionLevel Optimal

Copy-Item (Join-Path $Root "src\installer\UndulateSetup.manifest") $InstBuildDir -Force
Copy-Item (Join-Path $Root "src\installer\UndulateSetup.rc") $InstBuildDir -Force
Copy-Item (Join-Path $Root "src\installer\resource.h") $InstBuildDir -Force
Copy-Item (Join-Path $Root "assets\undulate.ico") $InstBuildDir -Force

$VcVars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
$SetupOut = Join-Path $Root "dist\UndulateSetup-x64.exe"
$SetupCmd = "call `"$VcVars`" >nul && rc.exe /nologo /fo `"$InstBuildDir\UndulateSetup.res`" `"$InstBuildDir\UndulateSetup.rc`" && cl.exe /nologo /MT /std:c++20 /EHsc /O2 /W4 /WX- /D_UNICODE /DUNICODE /DNOMINMAX /I`"$InstBuildDir`" /Fo`"$InstBuildDir\\`" /Fe`"$SetupOut`" `"src\installer\main.cpp`" `"$InstBuildDir\UndulateSetup.res`" /link user32.lib gdi32.lib comctl32.lib shell32.lib ole32.lib advapi32.lib uuid.lib"
Push-Location $Root
try {
    cmd.exe /c $SetupCmd
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to build UndulateSetup-x64.exe (exit code $LASTEXITCODE)"
    }
} finally {
    Pop-Location
}

Write-Host "`nPackaged self-contained distribution at: $DistDir"
Write-Host "Packaged single-file GUI installer at: $SetupOut"
