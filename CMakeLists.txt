cmake_minimum_required(VERSION 3.16)

project(RemoteControl VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (MSVC)
    add_compile_options(/utf-8)
else()
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

# 协议、握手和 BMP 这些不依赖 Windows / Qt / FFmpeg，Linux 上也能跑。
add_executable(protocol_tests
    tests/protocol_test.cpp
)

target_include_directories(protocol_tests
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
)

if (MSVC)
    target_compile_definitions(protocol_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

enable_testing()
add_test(NAME protocol_tests COMMAND protocol_tests)

if (NOT WIN32)
    message(STATUS "RemoteServer and RemoteQtClient are Windows-only. Built protocol_tests only.")
    return()
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(FFMPEG REQUIRED)

if (NOT FFMPEG_LIBRARIES AND DEFINED FFmpeg_LIBRARIES)
    set(FFMPEG_LIBRARIES ${FFmpeg_LIBRARIES})
endif()
if (NOT FFMPEG_INCLUDE_DIRS AND DEFINED FFmpeg_INCLUDE_DIRS)
    set(FFMPEG_INCLUDE_DIRS ${FFmpeg_INCLUDE_DIRS})
endif()
if (NOT FFMPEG_LIBRARY_DIRS AND DEFINED FFmpeg_LIBRARY_DIRS)
    set(FFMPEG_LIBRARY_DIRS ${FFmpeg_LIBRARY_DIRS})
endif()

if (NOT FFMPEG_LIBRARIES)
    message(FATAL_ERROR
        "find_package(FFMPEG) did not set FFMPEG_LIBRARIES. "
        "Configure with the vcpkg toolchain, for example "
        "-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake")
endif()

qt_standard_project_setup()

function(remote_link_ffmpeg target_name)
    target_include_directories(${target_name}
        PRIVATE
        ${FFMPEG_INCLUDE_DIRS}
    )
    if (FFMPEG_LIBRARY_DIRS)
        target_link_directories(${target_name}
            PRIVATE
            ${FFMPEG_LIBRARY_DIRS}
        )
    endif()
    target_link_libraries(${target_name}
        PRIVATE
        ${FFMPEG_LIBRARIES}
    )
endfunction()

# ==============================
# 服务端
# ==============================

add_executable(RemoteServer
    server/server_main.cpp
)

target_include_directories(RemoteServer
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${CMAKE_CURRENT_SOURCE_DIR}/server
)

target_link_libraries(RemoteServer
    PRIVATE
    ws2_32
    d3d11
    dxgi
)

remote_link_ffmpeg(RemoteServer)

# ==============================
# Qt 客户端
# ==============================

qt_add_executable(RemoteQtClient
    qt_client/client_main.cpp
    qt_client/remote_viewer.h
    qt_client/remote_viewer.cpp
    qt_client/qt_client.ui
)

target_include_directories(RemoteQtClient
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
)

target_link_libraries(RemoteQtClient
    PRIVATE
    Qt6::Widgets
    ws2_32
)

remote_link_ffmpeg(RemoteQtClient)

# ==============================
# 采集探针，不参与正常远程桌面流程
# ==============================

add_executable(CaptureProbe
    tools/capture_text.cpp
)

target_include_directories(CaptureProbe
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${CMAKE_CURRENT_SOURCE_DIR}/server
)

target_link_libraries(CaptureProbe
    PRIVATE
    d3d11
    dxgi
)
