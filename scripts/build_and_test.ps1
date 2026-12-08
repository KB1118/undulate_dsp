$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $Root "build\dsp"
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

$VcVars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $VcVars)) {
    throw "Visual Studio 2022 vcvars64.bat not found at $VcVars"
}

$Sources = @(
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
    "src\dsp\src\Virtualizer.cpp",
    "tests\dsp\TestMain.cpp",
    "tests\dsp\TestParser.cpp",
    "tests\dsp\TestFftAndBiquad.cpp",
    "tests\dsp\TestAutoEqAndGeq.cpp",
    "tests\dsp\TestEffectsAndGain.cpp",
    "tests\dsp\TestDspEngine.cpp"
) | ForEach-Object { "`"$_`"" }

$SourceList = $Sources -join " "
$ExePath = "build\dsp\undulate_dsp_tests.exe"

$Cmd = "call `"$VcVars`" >nul && cl.exe /nologo /std:c++20 /EHsc /O2 /W4 /WX- /I`"src\dsp\include`" /I`"tests\dsp`" /Fo`"build\dsp\\`" /Fe`"$ExePath`" $SourceList"
Write-Host "Building Undulate DSP core & tests (MSVC C++20)..."
Push-Location $Root
try {
    cmd.exe /c $Cmd
    if ($LASTEXITCODE -ne 0) {
        throw "MSVC build failed with exit code $LASTEXITCODE"
    }
    Write-Host "Running Undulate DSP tests..."
    & (Join-Path $Root $ExePath)
    if ($LASTEXITCODE -ne 0) {
        throw "Unit tests failed with exit code $LASTEXITCODE"
    }
} finally {
    Pop-Location
}
