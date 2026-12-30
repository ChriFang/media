cmake_minimum_required(VERSION 3.21)

project(QtMp4Player
    VERSION 1.0.0
    DESCRIPTION "A small MP4 player built with Qt 6"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# First try the Qt installation found via CMAKE_PREFIX_PATH / the system paths.
# Qt Base can be installed without Qt Multimedia, in which case a local
# development tree can be used as a fallback (see the README).
set(QT_MP4_LOCAL_QT_ROOT
    "${CMAKE_CURRENT_SOURCE_DIR}/.deps/root/usr"
    CACHE PATH
    "Root of an optional local Qt Multimedia development tree (fallback)"
)

find_package(Qt6 6.4 QUIET COMPONENTS
    Multimedia
    MultimediaWidgets
    Widgets
)

if(NOT Qt6_FOUND)
    file(GLOB _qt_local_lib_dirs LIST_DIRECTORIES true
        "${QT_MP4_LOCAL_QT_ROOT}/lib/*")
    list(APPEND _qt_local_lib_dirs "${QT_MP4_LOCAL_QT_ROOT}/lib")

    set(_qt_local_multimedia_dir "")
    set(_qt_local_multimedia_widgets_dir "")

    foreach(_qt_lib_dir IN LISTS _qt_local_lib_dirs)
        set(_qt_multimedia_config
            "${_qt_lib_dir}/cmake/Qt6Multimedia/Qt6MultimediaConfig.cmake")
        set(_qt_multimedia_widgets_config
            "${_qt_lib_dir}/cmake/Qt6MultimediaWidgets/Qt6MultimediaWidgetsConfig.cmake")

        if(EXISTS "${_qt_multimedia_config}" AND EXISTS "${_qt_multimedia_widgets_config}")
            set(_qt_local_multimedia_dir "${_qt_lib_dir}/cmake/Qt6Multimedia")
            set(_qt_local_multimedia_widgets_dir
                "${_qt_lib_dir}/cmake/Qt6MultimediaWidgets")
            break()
        endif()
    endforeach()

    if(_qt_local_multimedia_dir)
        message(STATUS
            "Qt Multimedia was not found in the system Qt installation; "
            "using local fallback: ${_qt_local_multimedia_dir}"
        )
        set(Qt6Multimedia_DIR
            "${_qt_local_multimedia_dir}" CACHE PATH "" FORCE)
        set(Qt6MultimediaWidgets_DIR
            "${_qt_local_multimedia_widgets_dir}" CACHE PATH "" FORCE)

        find_package(Qt6 6.4 QUIET COMPONENTS
            Multimedia
            MultimediaWidgets
            Widgets
        )
    endif()
endif()

if(NOT Qt6_FOUND)
    message(FATAL_ERROR
        "Qt 6.4 or newer with the Widgets, Multimedia and MultimediaWidgets "
        "modules is required.\n"
        "Install Qt Multimedia (for example 'sudo apt install qt6-multimedia-dev'), "
        "or provide a local Qt Multimedia tree at '${QT_MP4_LOCAL_QT_ROOT}'."
    )
endif()

# Remember whether the multimedia modules came from the fallback tree. This
# also works when Qt6Multimedia_DIR was already cached by a previous run.
set(QT_MP4_USING_LOCAL_QT_MULTIMEDIA FALSE)
if(EXISTS "${QT_MP4_LOCAL_QT_ROOT}" AND Qt6Multimedia_DIR)
    get_filename_component(_qt_local_root_real
        "${QT_MP4_LOCAL_QT_ROOT}" REALPATH)
    get_filename_component(_qt_multimedia_dir_real
        "${Qt6Multimedia_DIR}" REALPATH)
    string(FIND
        "${_qt_multimedia_dir_real}"
        "${_qt_local_root_real}/"
        _qt_local_index
    )

    if(_qt_local_index EQUAL 0)
        set(QT_MP4_USING_LOCAL_QT_MULTIMEDIA TRUE)

        get_filename_component(_qt_multimedia_cmake_dir
            "${_qt_multimedia_dir_real}" DIRECTORY)
        get_filename_component(_qt_multimedia_lib_dir
            "${_qt_multimedia_cmake_dir}" DIRECTORY)

        if(EXISTS "${_qt_multimedia_lib_dir}/qt6/plugins/multimedia")
            set(QT_MP4_LOCAL_QT_MULTIMEDIA_PLUGIN_DIR
                "${_qt_multimedia_lib_dir}/qt6/plugins/multimedia")
        elseif(EXISTS "${_qt_local_root_real}/plugins/multimedia")
            set(QT_MP4_LOCAL_QT_MULTIMEDIA_PLUGIN_DIR
                "${_qt_local_root_real}/plugins/multimedia")
        endif()

        message(STATUS
            "Using local Qt Multimedia fallback: ${_qt_multimedia_dir_real}")
    endif()
endif()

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

if(QT_MP4_USING_LOCAL_QT_MULTIMEDIA AND QT_MP4_LOCAL_QT_MULTIMEDIA_PLUGIN_DIR)
    add_custom_command(TARGET qt-mp4-player POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${QT_MP4_LOCAL_QT_MULTIMEDIA_PLUGIN_DIR}"
            "$<TARGET_FILE_DIR:qt-mp4-player>/multimedia"
        COMMENT "Copying the Qt Multimedia backend plugin to the build directory"
        VERBATIM
    )
endif()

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
