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
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(undulate_dsp PRIVATE /W4 /WX- /O2 /fp:fast)
else()
    target_compile_options(undulate_dsp PRIVATE -Wall -Wextra -O2)
endif()

if (WIN32)
    target_compile_definitions(undulate_dsp PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    add_library(undulate_ipc STATIC
        src/ipc/src/SharedMemoryTransport.cpp
    )
    target_include_directories(undulate_ipc PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ipc/include
    )
    target_link_libraries(undulate_ipc PUBLIC undulate_dsp advapi32)

    add_library(UndulateAPO SHARED
        src/apo/src/DllMain.cpp
        src/apo/src/UndulateApo.cpp
        src/apo/src/UndulateAPO.def
    )
    target_include_directories(UndulateAPO PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/apo/include
    )
    target_link_libraries(UndulateAPO PRIVATE
        undulate_ipc
        undulate_dsp
        ole32
        uuid
        advapi32
    )

    add_executable(UndulateService
        src/service/src/EndpointMonitor.cpp
        src/service/src/EndpointRegistryHook.cpp
        src/service/src/main.cpp
        src/service/UndulateService.rc
    )
    target_include_directories(UndulateService PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/service/include
    )
    target_link_libraries(UndulateService PRIVATE
        undulate_ipc
        ole32
        uuid
        advapi32
    )

    add_library(undulate_tray_core STATIC
        src/tray/src/AutoEqDatabase.cpp
        src/tray/src/HttpWsServer.cpp
        src/tray/src/Json.cpp
        src/tray/src/ProfileManager.cpp
        src/tray/src/TrayApp.cpp
        src/service/src/EndpointMonitor.cpp
        src/service/src/EndpointRegistryHook.cpp
    )
    target_include_directories(undulate_tray_core PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/tray/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/service/include
    )
    target_link_libraries(undulate_tray_core PUBLIC
        undulate_ipc
        undulate_dsp
        ws2_32
        winhttp
        bcrypt
        shell32
        user32
        gdi32
        ole32
        uuid
        advapi32
    )

    add_executable(UndulateTray WIN32
        src/tray/src/main.cpp
        src/tray/UndulateTray.rc
    )
    target_link_libraries(UndulateTray PRIVATE undulate_tray_core)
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

if (WIN32)
    add_executable(undulate_apo_tests
        tests/dsp/TestMain.cpp
        tests/apo/TestApoAndIpc.cpp
        src/service/src/EndpointMonitor.cpp
        src/service/src/EndpointRegistryHook.cpp
    )
    target_include_directories(undulate_apo_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/dsp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/apo/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/service/include
    )
    target_link_libraries(undulate_apo_tests PRIVATE
        undulate_ipc
        undulate_dsp
        ole32
        uuid
        advapi32
    )
    add_test(NAME UndulateApoTests COMMAND undulate_apo_tests)

    add_executable(undulate_tray_tests
        tests/dsp/TestMain.cpp
        tests/tray/TestTrayBackend.cpp
    )
    target_include_directories(undulate_tray_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/dsp
    )
    target_link_libraries(undulate_tray_tests PRIVATE undulate_tray_core)
    add_test(NAME UndulateTrayTests COMMAND undulate_tray_tests)
endif()
