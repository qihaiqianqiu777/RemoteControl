cmake_minimum_required(VERSION 3.16)

project(RemoteControl VERSION 2.2.0 LANGUAGES CXX)
set(REMOTE_APP_VERSION "${PROJECT_VERSION}" CACHE STRING "Application version shown in UI and update checker")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (MSVC)
    add_compile_options(/utf-8)
    add_compile_definitions(_CRT_RAND_S)
else()
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

# 协议、握手和 BMP 这些不依赖 Windows / Qt / FFmpeg，Linux 上也能跑。
add_executable(protocol_tests
    tests/protocol_test.cpp
    qt_client/recent_store.cpp
)

target_include_directories(protocol_tests
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${CMAKE_CURRENT_SOURCE_DIR}/qt_client
)

if (MSVC)
    target_compile_definitions(protocol_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

enable_testing()
add_test(NAME protocol_tests COMMAND protocol_tests)

find_package(Threads REQUIRED)
find_package(OpenSSL)
if (OpenSSL_FOUND)
    message(STATUS "OpenSSL ${OPENSSL_VERSION}: --tls is available, default remains ChaCha20")
else()
    message(STATUS "OpenSSL not found: --tls will report that this build cannot use it")
endif()

if (WIN32)
    set(REMOTE_WIN_ICON_RC ${CMAKE_CURRENT_SOURCE_DIR}/assets/app_icon.rc)
    set(REMOTE_SOCKET_LIBS ws2_32)
    set(REMOTE_CAPTURE_LIBS d3d11 dxgi)
    set(REMOTE_SERVER_PLATFORM_LIBS shell32 user32 advapi32)
else()
    find_package(X11 REQUIRED COMPONENTS Xext Xrandr Xfixes Xtst)
    set(REMOTE_SOCKET_LIBS)
    set(REMOTE_CAPTURE_LIBS X11::X11 X11::Xext X11::Xrandr X11::Xfixes X11::Xtst)
    set(REMOTE_SERVER_PLATFORM_LIBS)
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

# Windows 上 vcpkg 的 FindFFMPEG 会填 FFMPEG_LIBRARIES。
# Linux 发行版没有这个模块，改用 pkg-config 的 libavcodec/libavutil/libswscale。
set(REMOTE_USE_PKGCONFIG_FFMPEG OFF)
find_package(FFMPEG QUIET)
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
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavutil libswscale)
    set(REMOTE_USE_PKGCONFIG_FFMPEG ON)
endif()

qt_standard_project_setup()

function(remote_link_ffmpeg target_name)
    if (REMOTE_USE_PKGCONFIG_FFMPEG)
        target_link_libraries(${target_name}
            PRIVATE
            PkgConfig::FFMPEG
        )
    else()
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
    endif()
endfunction()

# ==============================
# 服务端
# ==============================

add_executable(RemoteServer
    server/server_main.cpp
    server/viewer_hub.cpp
    ${REMOTE_WIN_ICON_RC}
)

target_include_directories(RemoteServer
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${CMAKE_CURRENT_SOURCE_DIR}/server
)

target_link_libraries(RemoteServer
    PRIVATE
    Threads::Threads
    ${REMOTE_SOCKET_LIBS}
    ${REMOTE_CAPTURE_LIBS}
    ${REMOTE_SERVER_PLATFORM_LIBS}
)

remote_link_ffmpeg(RemoteServer)

if (NOT WIN32)
    add_executable(linux_key_inject
        tests/linux_key_inject.cpp
    )
    target_include_directories(linux_key_inject
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/common
        ${CMAKE_CURRENT_SOURCE_DIR}/server
    )
    target_link_libraries(linux_key_inject
        PRIVATE
        X11::X11
        X11::Xtst
    )
endif()
if (OpenSSL_FOUND)
    target_compile_definitions(RemoteServer PRIVATE REMOTE_HAS_OPENSSL)
    target_link_libraries(RemoteServer PRIVATE OpenSSL::SSL OpenSSL::Crypto)
endif()

# ==============================
# Qt 客户端
# ==============================

qt_add_executable(RemoteQtClient
    ${REMOTE_WIN_ICON_RC}
    qt_client/client_main.cpp
    qt_client/remote_viewer.h
    qt_client/remote_viewer.cpp
    qt_client/remote_viewer_session.cpp
    qt_client/remote_viewer_input.cpp
    qt_client/device_book.hpp
    qt_client/home_page.hpp
    qt_client/home_page.cpp
    qt_client/mobile_drop_dialog.hpp
    qt_client/mobile_drop_dialog.cpp
    qt_client/share_host_dialog.hpp
    qt_client/share_host_dialog.cpp
    qt_client/settings_dialog.hpp
    qt_client/settings_dialog.cpp
    qt_client/update_checker.hpp
    qt_client/update_checker.cpp
    qt_client/floating_ball.hpp
    qt_client/floating_ball.cpp
    qt_client/client_log_store.hpp
    qt_client/log_viewer_dialog.hpp
    qt_client/log_viewer_dialog.cpp
    qt_client/connect_page.hpp
    qt_client/connect_page.cpp
    qt_client/session_toolbar.hpp
    qt_client/session_toolbar.cpp
    qt_client/recent_store.hpp
    qt_client/recent_store.cpp
)

target_include_directories(RemoteQtClient
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
)

target_compile_definitions(RemoteQtClient
    PRIVATE
    REMOTE_APP_VERSION="${REMOTE_APP_VERSION}"
)

target_link_libraries(RemoteQtClient
    PRIVATE
    Qt6::Widgets
    Qt6::Network
    Threads::Threads
    ${REMOTE_SOCKET_LIBS}
)

if (WIN32)
    set_target_properties(RemoteQtClient PROPERTIES WIN32_EXECUTABLE TRUE)
    if (MSVC)
        target_link_options(RemoteQtClient PRIVATE "/ENTRY:mainCRTStartup")
    endif()
endif()

remote_link_ffmpeg(RemoteQtClient)
if (OpenSSL_FOUND)
    target_compile_definitions(RemoteQtClient PRIVATE REMOTE_HAS_OPENSSL)
    target_link_libraries(RemoteQtClient PRIVATE OpenSSL::SSL OpenSSL::Crypto)
endif()

# ==============================
# 采集探针，不参与正常远程桌面流程。Linux 上会多链 XTest，探针本身不注入输入。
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
    ${REMOTE_CAPTURE_LIBS}
)

# ==============================
# 中继。双方都能连到这台机器时，用它代替直连。
# ==============================

add_executable(RemoteRelay
    relay/relay_main.cpp
    relay/relay_session.cpp
)

target_include_directories(RemoteRelay
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
)

target_link_libraries(RemoteRelay
    PRIVATE
    Threads::Threads
    ${REMOTE_SOCKET_LIBS}
)
