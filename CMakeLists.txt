cmake_minimum_required(VERSION 3.24)
file(STRINGS VERSION release LIMIT_COUNT 1)
project(KWorkspaceRecall VERSION ${release} LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
enable_testing()

# Allow an extracted development kit with missing absolute CMake imports.
# Link against this machine's runtime SONAMEs, never libraries from the kit.
set(SDK "/usr" CACHE PATH "Root containing include/ and lib/qt6/libexec/moc")
set(qt "${SDK}/include/${CMAKE_LIBRARY_ARCHITECTURE}/qt6")
set(kf "${SDK}/include/KF6")
set(kw "${SDK}/include/kwin")
set(moc "${SDK}/lib/qt6/libexec/moc")
if(NOT EXISTS "${moc}")
    message(FATAL_ERROR "Set SDK to a Qt 6 development prefix")
endif()
add_compile_options(-Wall -Wextra -Wpedantic)
include_directories(src)
include_directories(SYSTEM "${SDK}/include" "${qt}" "${kw}")
foreach(part Core Gui Widgets DBus Test Sql OpenGL)
    include_directories(SYSTEM "${qt}/Qt${part}")
endforeach()
foreach(part KConfig KConfigCore KConfigGui KCoreAddons KWindowSystem KCMUtils KCMUtilsCore KWidgetsAddons KI18n KConfigWidgets KGlobalAccel)
    include_directories(SYSTEM "${kf}/${part}")
endforeach()

# Generate moc files next to the target build products, never in source.
# Arguments are a target and the translation unit containing Q_OBJECT.
function(meta target source)
    get_filename_component(stem "${source}" NAME_WE)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/${stem}.moc")
    add_custom_command(OUTPUT "${out}"
        COMMAND "${moc}" "-I${kw}" "-I${qt}" "-I${qt}/QtCore"
                "-I${kf}/KCoreAddons" "-I${kf}/KCMUtils"
                "${CMAKE_SOURCE_DIR}/${source}" -o "${out}"
        DEPENDS "${source}" ${ARGN} VERBATIM)
    target_sources(${target} PRIVATE "${out}")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()

find_program(DOXYGEN doxygen REQUIRED)
add_custom_target(docs COMMAND "${DOXYGEN}" "${CMAKE_SOURCE_DIR}/Doxyfile"
    COMMAND python3 scripts/check-docs.py
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_library(model STATIC src/core/Layout.cpp src/core/Matcher.cpp)
target_link_libraries(model PUBLIC -l:libQt6Core.so.6)
add_library(history STATIC src/storage/History.cpp)
target_link_libraries(history PUBLIC model -l:libQt6Sql.so.6)
add_executable(core-test tests/CoreTest.cpp src/service/Readiness.cpp)
meta(core-test tests/CoreTest.cpp)
target_link_libraries(core-test PRIVATE history -l:libQt6Test.so.6)
add_test(NAME core COMMAND core-test)
add_test(NAME discovery COMMAND python3 "${CMAKE_SOURCE_DIR}/tests/test_discovery.py" "${CMAKE_BINARY_DIR}")
add_test(NAME installer COMMAND /usr/bin/python3 -I -B "${CMAKE_SOURCE_DIR}/tests/test_installer.py")
add_test(NAME login-failures COMMAND /usr/bin/python3 -I -B "${CMAKE_SOURCE_DIR}/tests/test_login_failures.py")
add_executable(fixture tests/Fixture.cpp)
target_link_libraries(fixture PRIVATE -l:libQt6Gui.so.6 -l:libQt6Core.so.6)

# KWin's development package omits its tile types. Use matching upstream
# headers only, never vendor private class definitions or link copied code.
set(KWIN_SOURCE "" CACHE PATH "KWin 6.6.7 source tree (contains src/tiles)")
if(NOT EXISTS "${KWIN_SOURCE}/CMakeLists.txt")
    message(FATAL_ERROR "Set -DKWIN_SOURCE=/path/to/kwin-6.6.7 for private tile headers")
endif()
file(STRINGS "${KWIN_SOURCE}/CMakeLists.txt" source_version REGEX "^set\\(PROJECT_VERSION ")
if(NOT source_version MATCHES "6\\.6\\.7\"")
    message(FATAL_ERROR "Use the exact KWin 6.6.7 source tree")
endif()
file(STRINGS "${kw}/config-kwin.h" abi REGEX "^#define KWIN_PLUGIN_VERSION_STRING ")
if(NOT abi MATCHES "6\\.6\\.7\"" OR NOT EXISTS "${KWIN_SOURCE}/src/tiles/tilemanager.h")
    message(FATAL_ERROR "Requires KWin SDK 6.6.7 and -DKWIN_SOURCE=/path/to/kwin-6.6.7")
endif()
add_library(kworkspacerecall MODULE src/kwin/Bridge.cpp src/kwin/Placement.cpp)
target_include_directories(kworkspacerecall SYSTEM PRIVATE "${KWIN_SOURCE}/src" "${qt}/QtQml")
meta(kworkspacerecall src/kwin/Bridge.cpp src/kwin/plugin.json)
target_link_libraries(kworkspacerecall PRIVATE model -l:libkwin.so.6 -l:libQt6DBus.so.6 -l:libQt6Gui.so.6)
target_link_options(kworkspacerecall PRIVATE -Wl,-z,defs)
set_target_properties(kworkspacerecall PROPERTIES PREFIX "" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/kwin/plugins")

add_executable(kworkspacerecall-service src/service/Coordinator.cpp src/service/LoginRetry.cpp
    src/service/Readiness.cpp)
meta(kworkspacerecall-service src/service/LoginRetry.h)
meta(kworkspacerecall-service src/service/Coordinator.cpp)
target_link_libraries(kworkspacerecall-service PRIVATE history -l:libQt6DBus.so.6)

add_library(kcm_kworkspacerecall MODULE src/settings/Settings.cpp)
meta(kcm_kworkspacerecall src/settings/Settings.cpp src/settings/Settings.json)
set(kcm_libs -l:libKF6KCMUtils.so.6 -l:libKF6KCMUtilsCore.so.6 -l:libKF6CoreAddons.so.6
    -l:libQt6Widgets.so.6 -l:libQt6Gui.so.6 -l:libQt6DBus.so.6 -l:libQt6Core.so.6)
target_link_libraries(kcm_kworkspacerecall PRIVATE ${kcm_libs})
target_link_options(kcm_kworkspacerecall PRIVATE -Wl,-z,defs)
set_target_properties(kcm_kworkspacerecall PROPERTIES PREFIX "" LIBRARY_OUTPUT_DIRECTORY
    "${CMAKE_BINARY_DIR}/plasma/kcms/systemsettings")
add_executable(settings-test tests/SettingsTest.cpp)
target_link_libraries(settings-test PRIVATE ${kcm_libs})
add_test(NAME settings COMMAND settings-test $<TARGET_FILE:kcm_kworkspacerecall>)

# The same relative paths serve an inert checkout stage and the Debian package under /usr.
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${CMAKE_SOURCE_DIR}/local" CACHE PATH "Package root" FORCE)
endif()
set(plugin_root "lib/${CMAKE_LIBRARY_ARCHITECTURE}/qt6/plugins")
install(TARGETS kworkspacerecall LIBRARY DESTINATION "${plugin_root}/kwin/plugins")
install(TARGETS kcm_kworkspacerecall LIBRARY DESTINATION "${plugin_root}/plasma/kcms/systemsettings")
set(private_dir "libexec/kworkspacerecall")
install(TARGETS kworkspacerecall-service RUNTIME DESTINATION "${private_dir}")
install(FILES scripts/manage-install.py scripts/login_failures.py packaging/kworkspacerecall.conf DESTINATION "${private_dir}")
install(PROGRAMS scripts/kworkspacerecall DESTINATION bin)
install(FILES packaging/kworkspacerecall.service DESTINATION lib/systemd/user)
install(FILES packaging/org.kde.KWorkspaceRecall.desktop DESTINATION share/applications)
install(FILES VERSION README.md CHANGELOG.md TODO.md LICENSE DESTINATION share/doc/kworkspacerecall)
install(FILES LICENSE DESTINATION share/doc/kworkspacerecall RENAME copyright)
install(DIRECTORY docs/ DESTINATION share/doc/kworkspacerecall)
