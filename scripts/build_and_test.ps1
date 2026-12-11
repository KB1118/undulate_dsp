$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$DspBuildDir = Join-Path $Root "build\dsp"
$ApoBuildDir = Join-Path $Root "build\apo"
$SvcBuildDir = Join-Path $Root "build\service"
$TrayBuildDir = Join-Path $Root "build\tray"
$TestBuildDir = Join-Path $Root "build\tests"

New-Item -ItemType Directory -Force -Path $DspBuildDir, $ApoBuildDir, $SvcBuildDir, $TrayBuildDir, $TestBuildDir | Out-Null

$VcVars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $VcVars)) {
    throw "Visual Studio 2022 vcvars64.bat not found at $VcVars"
}

$DspSources = @(
    "src\dsp\src\AutoEqConvolver.cpp",
    "src\dsp\src\BassTuner.cpp",
    "src\dsp\src\Biquad.cpp",
    "src\dsp\src\DspEngine.cpp",
    "src\dsp\src\EqualLoudness.cpp",
    "src\dsp\src\Fft.cpp",
    "src\dsp\src\GainControls.cpp",
    "src\dsp\src\GraphicEqParser.cpp",
    "src\dsp\src\GraphicEqualizer.cpp",
    "src\dsp\src\Limiter.cpp",
    "src\dsp\src\Reverberation.cpp",
    "src\dsp\src\Virtualizer.cpp"
)

$IpcSources = @("src\ipc\src\SharedMemoryTransport.cpp")

$DspTestSources = $DspSources + @(
    "tests\dsp\TestMain.cpp",
    "tests\dsp\TestParser.cpp",
    "tests\dsp\TestFftAndBiquad.cpp",
    "tests\dsp\TestAutoEqAndGeq.cpp",
    "tests\dsp\TestEffectsAndGain.cpp",
    "tests\dsp\TestDspEngine.cpp"
)

$ApoSources = $DspSources + $IpcSources + @(
    "src\apo\src\DllMain.cpp",
    "src\apo\src\UndulateApo.cpp"
)

$ServiceSources = $IpcSources + @(
    "src\service\src\EndpointMonitor.cpp",
    "src\service\src\EndpointRegistryHook.cpp",
    "src\service\src\main.cpp"
)

$ApoTestSources = $DspSources + $IpcSources + @(
    "src\service\src\EndpointMonitor.cpp",
    "src\service\src\EndpointRegistryHook.cpp",
    "tests\dsp\TestMain.cpp",
    "tests\apo\TestApoAndIpc.cpp"
)

$TrayCoreSources = $DspSources + $IpcSources + @(
    "src\service\src\EndpointMonitor.cpp",
    "src\service\src\EndpointRegistryHook.cpp",
    "src\tray\src\AutoEqDatabase.cpp",
    "src\tray\src\HttpWsServer.cpp",
    "src\tray\src\Json.cpp",
    "src\tray\src\ProfileManager.cpp"
)

$TrayAppSources = $TrayCoreSources + @(
    "src\tray\src\TrayApp.cpp",
    "src\tray\src\main.cpp"
)

$TrayTestSources = $TrayCoreSources + @(
    "tests\dsp\TestMain.cpp",
    "tests\tray\TestTrayBackend.cpp"
)

function Invoke-MsvcRc($RcPath, $ResOut) {
    $Cmd = "call `"$VcVars`" >nul && rc.exe /nologo /fo `"$ResOut`" `"$RcPath`""
    cmd.exe /c $Cmd
    if ($LASTEXITCODE -ne 0) {
        throw "RC failed for $RcPath (exit code $LASTEXITCODE)"
    }
}

function Invoke-MsvcBuild($ObjDir, $ExtraFlags, $Sources, $Libs) {
    $SrcArgs = ($Sources | ForEach-Object { "`"$_`"" }) -join " "
    $Cmd = "call `"$VcVars`" >nul && cl.exe /nologo /MP /MT /std:c++20 /EHsc /O2 /W4 /WX- /D_UNICODE /DUNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I`"src\dsp\include`" /I`"src\ipc\include`" /I`"src\apo\include`" /I`"src\service\include`" /I`"src\tray\include`" /I`"tests\dsp`" /Fo`"$ObjDir\\`" $ExtraFlags $SrcArgs /link $Libs"
    cmd.exe /c $Cmd
    if ($LASTEXITCODE -ne 0) {
        throw "MSVC build failed in $ObjDir (exit code $LASTEXITCODE)"
    }
}

Push-Location $Root
try {
    Write-Host "1/4 Building Undulate DSP tests..."
    Invoke-MsvcBuild "build\dsp" "/Fe`"build\dsp\undulate_dsp_tests.exe`"" $DspTestSources ""

    Write-Host "2/4 Building UndulateAPO.dll..."
    Invoke-MsvcBuild "build\apo" "/LD /Fe`"build\apo\UndulateAPO.dll`"" $ApoSources "/DEF:`"src\apo\src\UndulateAPO.def`" ole32.lib uuid.lib advapi32.lib"

    Write-Host "3/4 Building UndulateService.exe..."
    Invoke-MsvcRc "src\service\UndulateService.rc" "build\service\UndulateService.res"
    Invoke-MsvcBuild "build\service" "/Fe`"build\service\UndulateService.exe`"" $ServiceSources "`"build\service\UndulateService.res`" ole32.lib uuid.lib advapi32.lib"

    Write-Host "4/6 Building UndulateTray.exe..."
    Invoke-MsvcRc "src\tray\UndulateTray.rc" "build\tray\UndulateTray.res"
    Invoke-MsvcBuild "build\tray" "/Fe`"build\tray\UndulateTray.exe`"" $TrayAppSources "`"build\tray\UndulateTray.res`" /SUBSYSTEM:WINDOWS ws2_32.lib winhttp.lib bcrypt.lib shell32.lib user32.lib gdi32.lib ole32.lib uuid.lib advapi32.lib"

    Write-Host "5/6 Building Undulate APO & IPC integration tests..."
    Invoke-MsvcBuild "build\tests" "/Fe`"build\tests\undulate_apo_tests.exe`"" $ApoTestSources "ole32.lib uuid.lib advapi32.lib"

    Write-Host "6/6 Building Undulate Tray backend tests..."
    Invoke-MsvcBuild "build\tests" "/Fe`"build\tests\undulate_tray_tests.exe`"" $TrayTestSources "ws2_32.lib winhttp.lib bcrypt.lib ole32.lib uuid.lib advapi32.lib"

    Write-Host "7/7 Building Material 3 Web UI (src/web -> web/)..."
    Push-Location (Join-Path $Root "src\web")
    try {
        if (-not (Test-Path "node_modules")) {
            npm install
            if ($LASTEXITCODE -ne 0) { throw "npm install failed" }
        }
        npm run build
        if ($LASTEXITCODE -ne 0) { throw "Web UI build failed" }
    } finally {
        Pop-Location
    }

    Write-Host "`nRunning DSP unit tests..."
    & (Join-Path $Root "build\dsp\undulate_dsp_tests.exe")
    if ($LASTEXITCODE -ne 0) { throw "DSP tests failed" }

    Write-Host "`nRunning APO, SharedMemory, and WASAPI integration tests..."
    & (Join-Path $Root "build\tests\undulate_apo_tests.exe")
    if ($LASTEXITCODE -ne 0) { throw "APO integration tests failed" }

    Write-Host "`nRunning Tray, ProfileManager, AutoEqDB, and HTTP API tests..."
    & (Join-Path $Root "build\tests\undulate_tray_tests.exe")
    if ($LASTEXITCODE -ne 0) { throw "Tray backend tests failed" }

    Write-Host "`nChecking UndulateService.exe --list-endpoints..."
    & (Join-Path $Root "build\service\UndulateService.exe") --list-endpoints
    if ($LASTEXITCODE -ne 0) { throw "UndulateService --list-endpoints failed" }
} finally {
    Pop-Location
}
