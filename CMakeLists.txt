cmake_minimum_required(VERSION 3.25)
project(liquidroundedcorners VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(ECM 6.0 REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Quick Widgets DBus)
find_package(Wayland REQUIRED COMPONENTS Server)
find_package(epoxy REQUIRED)
find_package(Vulkan REQUIRED)
find_package(KF6 REQUIRED COMPONENTS Config CoreAddons WindowSystem KCMUtils)
find_package(KWin REQUIRED)

# KDECompilerSettings is strict about implicit casts; KWin's headers are not.
remove_definitions(-DQT_NO_CAST_FROM_ASCII -DQT_NO_CAST_TO_ASCII -DQT_NO_CAST_FROM_BYTEARRAY -DQT_NO_KEYWORDS)

add_library(liquidroundedcorners MODULE
    src/main.cpp
    src/roundedcornerseffect.cpp
    src/roundedcorners.qrc
)
target_link_libraries(liquidroundedcorners PRIVATE KWin::kwin KF6::ConfigCore KF6::CoreAddons Qt6::Gui)

# Build output mirrors the install layout so a nested KWin can load it via QT_PLUGIN_PATH.
set_target_properties(liquidroundedcorners PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins/kwin/effects/plugins)

install(TARGETS liquidroundedcorners DESTINATION ${KDE_INSTALL_PLUGINDIR}/kwin/effects/plugins)

# Settings page (System Settings > Desktop Effects > Liquid Rounded Corners > Configure).
add_library(kwin_liquidroundedcorners_config MODULE src/config/roundedcorners_config.cpp)
target_include_directories(kwin_liquidroundedcorners_config PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(kwin_liquidroundedcorners_config PRIVATE KF6::KCMUtils KF6::ConfigCore KF6::CoreAddons Qt6::Widgets Qt6::DBus)
set_target_properties(kwin_liquidroundedcorners_config PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins/kwin/effects/configs)
install(TARGETS kwin_liquidroundedcorners_config DESTINATION ${KDE_INSTALL_PLUGINDIR}/kwin/effects/configs)
