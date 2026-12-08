cmake_minimum_required(VERSION 3.20)
project(Undulate VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(undulate_dsp STATIC
    src/dsp/src/AutoEqConvolver.cpp
    src/dsp/src/BassTuner.cpp
    src/dsp/src/Biquad.cpp
    src/dsp/src/DspEngine.cpp
    src/dsp/src/EqualLoudness.cpp
    src/dsp/src/Fft.cpp
    src/dsp/src/GainControls.cpp
    src/dsp/src/GraphicEqParser.cpp
    src/dsp/src/GraphicEqualizer.cpp
    src/dsp/src/Limiter.cpp
    src/dsp/src/Reverberation.cpp
    src/dsp/src/Virtualizer.cpp
)

target_include_directories(undulate_dsp PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/dsp/include
)

if (MSVC)
    target_compile_options(undulate_dsp PRIVATE /W4 /WX- /O2 /fp:fast)
else()
    target_compile_options(undulate_dsp PRIVATE -Wall -Wextra -O2)
endif()

enable_testing()

add_executable(undulate_dsp_tests
    tests/dsp/TestMain.cpp
    tests/dsp/TestParser.cpp
    tests/dsp/TestFftAndBiquad.cpp
    tests/dsp/TestAutoEqAndGeq.cpp
    tests/dsp/TestEffectsAndGain.cpp
    tests/dsp/TestDspEngine.cpp
)

target_link_libraries(undulate_dsp_tests PRIVATE undulate_dsp)
target_include_directories(undulate_dsp_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/dsp)

add_test(NAME UndulateDspTests COMMAND undulate_dsp_tests)
