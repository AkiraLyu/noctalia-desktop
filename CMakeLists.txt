cmake_minimum_required(VERSION 3.20 FATAL_ERROR)

project(noctalia-desktop
    VERSION 0.1.0
    DESCRIPTION "Transparent Wayland desktop icon layer for Noctalia Shell"
    LANGUAGES CXX
)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not supported. Use a separate build directory such as 'cmake -B build'.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

include(GNUInstallDirs)
include(CTest)

set(QT_MINIMUM_VERSION "6.6.0")
set(LIBFMQT_MINIMUM_VERSION "2.0.0")
set(LAYERSHELLQT_MINIMUM_VERSION "6.0.0")

find_package(Qt6 ${QT_MINIMUM_VERSION} REQUIRED COMPONENTS Core DBus Gui Widgets)
find_package(Qt6 ${QT_MINIMUM_VERSION} QUIET COMPONENTS LinguistTools)
find_package(Qt6GuiPrivate ${QT_MINIMUM_VERSION} QUIET)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
endif()
find_package(fm-qt6 ${LIBFMQT_MINIMUM_VERSION} REQUIRED)
find_package(LayerShellQt ${LAYERSHELLQT_MINIMUM_VERSION} REQUIRED)
find_package(KF6WindowSystem QUIET)

message(STATUS "Building ${PROJECT_NAME} ${PROJECT_VERSION} with Qt ${Qt6Core_VERSION}")

add_subdirectory(src)
add_subdirectory(config)
add_subdirectory(autostart)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
