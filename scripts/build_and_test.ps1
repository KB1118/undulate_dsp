$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$DspBuildDir = Join-Path $Root "build\dsp"
$ApoBuildDir = Join-Path $Root "build\apo"
$SvcBuildDir = Join-Path $Root "build\service"
$TestBuildDir = Join-Path $Root "build\tests"

New-Item -ItemType Directory -Force -Path $DspBuildDir, $ApoBuildDir, $SvcBuildDir, $TestBuildDir | Out-Null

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

function Invoke-MsvcBuild($ObjDir, $ExtraFlags, $Sources, $Libs) {
    $SrcArgs = ($Sources | ForEach-Object { "`"$_`"" }) -join " "
    $Cmd = "call `"$VcVars`" >nul && cl.exe /nologo /MP /std:c++20 /EHsc /O2 /W4 /WX- /D_UNICODE /DUNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I`"src\dsp\include`" /I`"src\ipc\include`" /I`"src\apo\include`" /I`"src\service\include`" /I`"tests\dsp`" /Fo`"$ObjDir\\`" $ExtraFlags $SrcArgs /link $Libs"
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
    Invoke-MsvcBuild "build\service" "/Fe`"build\service\UndulateService.exe`"" $ServiceSources "ole32.lib uuid.lib advapi32.lib"

    Write-Host "4/4 Building Undulate APO & IPC integration tests..."
    Invoke-MsvcBuild "build\tests" "/Fe`"build\tests\undulate_apo_tests.exe`"" $ApoTestSources "ole32.lib uuid.lib advapi32.lib"

    Write-Host "`nRunning DSP unit tests..."
    & (Join-Path $Root "build\dsp\undulate_dsp_tests.exe")
    if ($LASTEXITCODE -ne 0) { throw "DSP tests failed" }

    Write-Host "`nRunning APO, SharedMemory, and WASAPI integration tests..."
    & (Join-Path $Root "build\tests\undulate_apo_tests.exe")
    if ($LASTEXITCODE -ne 0) { throw "APO integration tests failed" }

    Write-Host "`nChecking UndulateService.exe --list-endpoints..."
    & (Join-Path $Root "build\service\UndulateService.exe") --list-endpoints
    if ($LASTEXITCODE -ne 0) { throw "UndulateService --list-endpoints failed" }
} finally {
    Pop-Location
}
