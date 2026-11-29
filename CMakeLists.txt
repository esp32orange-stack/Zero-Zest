cmake_minimum_required(VERSION 3.16)
project(zerozest VERSION 0.1.0 LANGUAGES C)

option(ZZ_SIM "Build the SDL2 desktop simulator instead of the fbdev/evdev device build" OFF)
set(ZZ_LVGL_TAG "v9.5.0" CACHE STRING "LVGL git tag (used when third_party/lvgl is absent)")
set(ZZ_DEB_ARCH "arm64" CACHE STRING "Debian architecture field")
set(ZZ_ICON_DIR "usr/share/APPLaunch/share/images" CACHE STRING "Install dir (no leading /) of zerozest.png")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---- LVGL (EXCLUDE_FROM_ALL stops LVGL headers from being packed into the .deb) ----
set(LV_CONF_PATH "${CMAKE_SOURCE_DIR}/lv_conf.h" CACHE PATH "" FORCE)
if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/lvgl/CMakeLists.txt")
  add_subdirectory(third_party/lvgl EXCLUDE_FROM_ALL)
else()
  include(FetchContent)
  FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git
                            GIT_TAG ${ZZ_LVGL_TAG} GIT_SHALLOW TRUE
                            EXCLUDE_FROM_ALL)
  FetchContent_MakeAvailable(lvgl)
endif()
target_compile_definitions(lvgl PUBLIC LV_CONF_PATH="${LV_CONF_PATH}")

if(ZZ_SIM)
  find_package(SDL2 REQUIRED)
  target_compile_definitions(lvgl PUBLIC ZZ_SIM)
  target_include_directories(lvgl PRIVATE ${SDL2_INCLUDE_DIRS})
endif()

# ---- app ----
add_executable(zerozest src/main.c src/ui.c src/lib.c src/player.c src/bt.c)
target_include_directories(zerozest PRIVATE src)
target_compile_options(zerozest PRIVATE -Wall -Wextra)
target_link_libraries(zerozest PRIVATE lvgl m pthread)
if(ZZ_SIM)
  target_link_libraries(zerozest PRIVATE ${SDL2_LIBRARIES})
endif()

# ---- install layout (relative: CPack installs under "/") ----
set(ZZ_ICON_PATH "/${ZZ_ICON_DIR}/zerozest.png")
configure_file(packaging/zerozest.desktop.in ${CMAKE_BINARY_DIR}/zerozest.desktop @ONLY)
install(TARGETS zerozest RUNTIME DESTINATION usr/share/APPLaunch/bin)
install(FILES ${CMAKE_BINARY_DIR}/zerozest.desktop DESTINATION usr/share/APPLaunch/applications)
install(FILES assets/zerozest.png DESTINATION ${ZZ_ICON_DIR})

# ---- CPack / .deb ----
set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGE_NAME "zerozest")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "ZeroZest Maintainers <maintainers@zerozest.invalid>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Minimal music player with Bluetooth output for CardputerZero")
set(CPACK_PACKAGE_DESCRIPTION "ZeroZest plays music from ~/Music through mpv, with a 320x150 LVGL interface\n and Bluetooth/headphone-jack output switching, built for the CardputerZero keyboard.")
set(CPACK_PACKAGING_INSTALL_PREFIX "/")
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "${ZZ_DEB_ARCH}")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "mpv, bluez")
set(CPACK_DEBIAN_PACKAGE_SECTION "sound")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
set(CPACK_DEBIAN_FILE_NAME "zerozest_${PROJECT_VERSION}_${ZZ_DEB_ARCH}.deb")
set(CPACK_STRIP_FILES ON)
include(CPack)
