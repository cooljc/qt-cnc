cmake_minimum_required(VERSION 3.21)

project(qt-cnc VERSION 0.1.0 LANGUAGES CXX)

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
    list(APPEND QT_COMPONENTS Test)
endif()
find_package(Qt6 6.2 REQUIRED COMPONENTS ${QT_COMPONENTS})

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
        src/consolewidget.cpp src/consolewidget.h
    )
    target_link_libraries(qt-cnc PRIVATE cnccore
        Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Concurrent)
    set_target_properties(qt-cnc PROPERTIES
        WIN32_EXECUTABLE ON
        MACOSX_BUNDLE ON
    )
    target_compile_definitions(qt-cnc PRIVATE QT_CNC_VERSION="${PROJECT_VERSION}")
    qtcnc_warnings(qt-cnc)
    install(TARGETS qt-cnc BUNDLE DESTINATION . RUNTIME DESTINATION bin)
endif()

if(QTCNC_BUILD_TESTS)
    enable_testing()

    qt_add_executable(tst_parsers tests/tst_parsers.cpp)
    target_link_libraries(tst_parsers PRIVATE cnccore Qt6::Test)
    add_test(NAME parsers COMMAND tst_parsers)

    # Integration test against the grblHAL simulator. Set GRBLHAL_SIM to the
    # grblHAL_sim binary to run it; it is skipped otherwise.
    qt_add_executable(tst_simulator tests/tst_simulator.cpp)
    target_link_libraries(tst_simulator PRIVATE cnccore Qt6::Test)
    add_test(NAME simulator COMMAND tst_simulator)
endif()
