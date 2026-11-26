cmake_minimum_required(VERSION 3.20)
project(video_record_h264 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(video_record
    src/main.cpp
    src/mf_helpers.cpp
    src/frame_convert.cpp
    src/frame_source.cpp
    src/h264_writer.cpp
)

target_compile_definitions(video_record PRIVATE UNICODE _UNICODE)

if (MSVC)
    target_compile_options(video_record PRIVATE /W4 /EHsc /utf-8 /permissive-)
endif()

# 需要的全是 Windows SDK 自带的库，没有任何第三方依赖
target_link_libraries(video_record PRIVATE
    mfplat        # MFStartup / MFCreateMediaType / MFCreateFile ...
    mfreadwrite   # IMFSourceReader / IMFSinkWriter
    mfuuid        # MFVideoFormat_* 等 GUID
    mf            # MFEnumDeviceSources（新版 SDK 里在这个转发库）
    ole32         # CoInitializeEx / CoTaskMemFree
    oleaut32      # VariantInit / VariantClear（DirectShow 探针）
    shell32       # 命令行参数相关
    advapi32      # OpenProcessToken（进程权限自检）
)

set_target_properties(video_record PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
