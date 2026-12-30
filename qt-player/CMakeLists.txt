cmake_minimum_required(VERSION 3.21)

project(QtMp4Player
    VERSION 1.0.0
    DESCRIPTION "A small MP4 player built with Qt 6"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.4 REQUIRED COMPONENTS
    Multimedia
    MultimediaWidgets
    Widgets
)

qt_standard_project_setup()

qt_add_executable(qt-mp4-player
    src/main.cpp
    src/mainwindow.cpp
    src/mainwindow.h
    src/icons.cpp
    src/icons.h
    src/seekslider.cpp
    src/seekslider.h
    src/timeformat.cpp
    src/timeformat.h
    src/videowidget.cpp
    src/videowidget.h
)

target_link_libraries(qt-mp4-player PRIVATE
    Qt6::Multimedia
    Qt6::MultimediaWidgets
    Qt6::Widgets
)

target_include_directories(qt-mp4-player PRIVATE src)
target_compile_definitions(qt-mp4-player PRIVATE PLAYER_VERSION="${PROJECT_VERSION}")

set_target_properties(qt-mp4-player PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME "Qt MP4 Player"
)

include(GNUInstallDirs)
install(TARGETS qt-mp4-player
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)

    qt_add_executable(tst_timeformat
        tests/tst_timeformat.cpp
        src/timeformat.cpp
        src/timeformat.h
    )
    target_include_directories(tst_timeformat PRIVATE src)
    target_link_libraries(tst_timeformat PRIVATE Qt6::Test)

    add_test(NAME tst_timeformat COMMAND tst_timeformat)
endif()
