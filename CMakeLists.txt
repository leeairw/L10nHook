cmake_minimum_required(VERSION 3.20)

# 静态链接 CRT：注入 DLL 必须自带 CRT，不能依赖目标进程目录里可能存在的
# 旧版 MSVCP140.dll / VCRUNTIME140.dll，否则 std::mutex / thread_local 等
# CRT 结构跨版本 ABI 不兼容，会在初始化阶段崩溃（0xC0000005）。
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(Hook LANGUAGES CXX)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(NOT WIN32)
    message(FATAL_ERROR "This project targets Windows only.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/utf-8)
    # 兜底：确保各配置都不残留 /MD（配合 CMAKE_MSVC_RUNTIME_LIBRARY）。
    foreach(flag_var
            CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELEASE
            CMAKE_CXX_FLAGS_MINSIZEREL CMAKE_CXX_FLAGS_RELWITHDEBINFO)
        if(${flag_var} MATCHES "/MD")
            string(REGEX REPLACE "/MDd?" "/MT" ${flag_var} "${${flag_var}}")
        endif()
    endforeach()
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(HOOK_TARGET_ARCH x64)
else()
    set(HOOK_TARGET_ARCH x86)
endif()

set(HOOK_PROXY_NAMES "version;winmm" CACHE STRING "DLL proxy names to build.")

function(hook_set_dll_output target project_name)
    set(output_dir ${CMAKE_SOURCE_DIR}/build/bin/${project_name}/${HOOK_TARGET_ARCH})

    set_target_properties(${target}
        PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${output_dir}
            LIBRARY_OUTPUT_DIRECTORY ${output_dir}
    )

    foreach(config IN LISTS CMAKE_CONFIGURATION_TYPES)
        string(TOUPPER ${config} config_upper)
        set_target_properties(${target}
            PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY_${config_upper} ${output_dir}
                LIBRARY_OUTPUT_DIRECTORY_${config_upper} ${output_dir}
        )
    endforeach()
endfunction()

add_subdirectory(third_party/Detours)
add_subdirectory(common)
add_subdirectory(hooks)
