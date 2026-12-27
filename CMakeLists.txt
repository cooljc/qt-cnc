cmake_minimum_required(VERSION 3.21)

project(qt-cnc VERSION 0.3.0
    DESCRIPTION "Native Qt controller for Grbl and grblHAL CNC machines"
    LANGUAGES CXX)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

option(QTCNC_BUILD_APP "Build the GUI application" ON)
option(QTCNC_BUILD_TESTS "Build the tests" ON)

set(QT_COMPONENTS Core Gui Network SerialPort)
if(QTCNC_BUILD_APP)
    list(APPEND QT_COMPONENTS Widgets OpenGL OpenGLWidgets Concurrent)
endif()
if(QTCNC_BUILD_TESTS)
    list(APPEND QT_COMPONENTS Test Widgets)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS ${QT_COMPONENTS})

function(qtcnc_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# Core logic (no widgets) lives in a static library so the tests can link it.
add_library(cnccore STATIC
    src/grblstrings.cpp src/grblstrings.h
    src/statusreport.cpp src/statusreport.h
    src/gcodeparser.cpp src/gcodeparser.h
    src/gcodejob.cpp src/gcodejob.h
    src/grblcontroller.cpp src/grblcontroller.h
    src/jobplanner.cpp src/jobplanner.h
    src/jobrunner.cpp src/jobrunner.h
    src/probeprograms.cpp src/probeprograms.h
    src/surfacing.cpp src/surfacing.h
    src/settingsmodel.cpp src/settingsmodel.h
    src/settingsdata.cpp src/settingsdata.h
)
target_include_directories(cnccore PUBLIC src)
target_link_libraries(cnccore PUBLIC Qt6::Core Qt6::Gui Qt6::Network Qt6::SerialPort)
qtcnc_warnings(cnccore)

if(QTCNC_BUILD_APP)
    qt_add_executable(qt-cnc
        src/main.cpp
        src/mainwindow.cpp src/mainwindow.h
        src/toolpathview.cpp src/toolpathview.h
        src/drowidget.cpp src/drowidget.h
        src/jogwidget.cpp src/jogwidget.h
        src/overridewidget.cpp src/overridewidget.h
        src/spindlewidget.cpp src/spindlewidget.h
        src/gcodeeditor.cpp src/gcodeeditor.h
        src/consolewidget.cpp src/consolewidget.h
        src/shortcuts.cpp src/shortcuts.h
        src/macros.cpp src/macros.h
        src/settingsdialog.cpp src/settingsdialog.h
        src/probedialog.cpp src/probedialog.h
        src/wizarddialogs.cpp src/wizarddialogs.h
        src/resources.qrc
    )
    target_link_libraries(qt-cnc PRIVATE cnccore
        Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Concurrent)
    set_target_properties(qt-cnc PROPERTIES
        WIN32_EXECUTABLE ON
        MACOSX_BUNDLE ON
    )
    target_compile_definitions(qt-cnc PRIVATE QT_CNC_VERSION="${PROJECT_VERSION}")
    qtcnc_warnings(qt-cnc)
    install(TARGETS qt-cnc BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

    if(UNIX AND NOT APPLE)
        install(FILES packaging/linux/qt-cnc.desktop
                DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
        install(FILES packaging/icons/qt-cnc.svg
                DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
        foreach(size 16 24 32 48 64 128 256 512)
            install(FILES packaging/icons/qt-cnc-${size}.png
                    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
                    RENAME qt-cnc.png)
        endforeach()
        install(FILES README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
        install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR} RENAME copyright)
    endif()
endif()

if(QTCNC_BUILD_TESTS)
    enable_testing()

    qt_add_executable(tst_parsers tests/tst_parsers.cpp)
    target_link_libraries(tst_parsers PRIVATE cnccore Qt6::Test)
    add_test(NAME parsers COMMAND tst_parsers)

    # The planner tests also cover the macro format, which lives with the UI.
    qt_add_executable(tst_planner tests/tst_planner.cpp src/macros.cpp src/macros.h src/shortcuts.cpp src/shortcuts.h
        src/jogwidget.cpp src/jogwidget.h)
    target_link_libraries(tst_planner PRIVATE cnccore Qt6::Test Qt6::Widgets)
    add_test(NAME planner COMMAND tst_planner)

    # Integration test against the grblHAL simulator. Set GRBLHAL_SIM to the
    # grblHAL_sim binary to run it; it is skipped otherwise.
    qt_add_executable(tst_keyjog tests/tst_keyjog.cpp src/shortcuts.cpp src/shortcuts.h src/jogwidget.cpp src/jogwidget.h)
    target_link_libraries(tst_keyjog PRIVATE cnccore Qt6::Test Qt6::Widgets)
    add_test(NAME keyjog COMMAND tst_keyjog)

    qt_add_executable(tst_spindle tests/tst_spindle.cpp src/spindlewidget.cpp src/spindlewidget.h)
    target_link_libraries(tst_spindle PRIVATE cnccore Qt6::Test Qt6::Widgets)
    add_test(NAME spindle COMMAND tst_spindle)
    qt_add_executable(tst_editor tests/tst_editor.cpp src/gcodeeditor.cpp src/gcodeeditor.h)
    target_link_libraries(tst_editor PRIVATE cnccore Qt6::Test Qt6::Widgets)
    add_test(NAME editor COMMAND tst_editor)
    set_tests_properties(keyjog spindle editor PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

    qt_add_executable(tst_simulator tests/tst_simulator.cpp)
    target_link_libraries(tst_simulator PRIVATE cnccore Qt6::Test)
    add_test(NAME simulator COMMAND tst_simulator)
endif()

# Packaging: `cpack -G DEB` in the build directory (see tools/build-deb.sh).
set(CPACK_PACKAGE_NAME qt-cnc)
set(CPACK_PACKAGE_VENDOR "qt-cnc")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_CONTACT "Jon Cross <joncross.cooljc@gmail.com>")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_STRIP_FILES ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION electronics)
set(CPACK_PACKAGE_DESCRIPTION "A desktop G-code sender ported from OpenBuilds CONTROL: \
serial and network connections, job streaming with pause/resume/stop, 3D toolpath \
preview, position readout, jogging, overrides and a console.")
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
# Library dependencies are worked out from the binary by dpkg-shlibdeps; the
# Qt platform plugins are loaded at run time, so name them explicitly.
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-qpa-plugins, qt6-wayland")
include(CPack)
