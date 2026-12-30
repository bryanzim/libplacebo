# Configures and builds four variants of libplacebo:
#   MSVC x86, MSVC x64, Clang x86, Clang x64
# Each inner build is this same source tree with PL_BUILD_ALL left OFF.
# Options given to the outer build (-DPL_*, -DBUILD_SHARED_LIBS, ...) are
# forwarded to every inner build.

if(NOT CMAKE_HOST_WIN32)
    message(FATAL_ERROR "PL_BUILD_ALL is only supported on Windows")
endif()

set(PL_BUILD_ALL_CONFIG "${CMAKE_BUILD_TYPE}" CACHE STRING "Configuration used for every variant")
set(pl_config "${PL_BUILD_ALL_CONFIG}")
if(NOT pl_config)
    set(pl_config RelWithDebInfo)
endif()
set(PL_PREFIX_PATH_X86 "" CACHE STRING "CMAKE_PREFIX_PATH for the x86 variants")
set(PL_PREFIX_PATH_X64 "" CACHE STRING "CMAKE_PREFIX_PATH for the x64 variants")

# ---------------------------------------------------------------------------
# Locate Visual Studio and a CMake that can generate projects for it
# ---------------------------------------------------------------------------

find_program(PL_VSWHERE vswhere
    PATHS
        "$ENV{ProgramFiles\(x86\)}/Microsoft Visual Studio/Installer"
        "$ENV{ProgramFiles}/Microsoft Visual Studio/Installer")
mark_as_advanced(PL_VSWHERE)
if(NOT PL_VSWHERE)
    message(FATAL_ERROR "vswhere.exe was not found. Install Visual Studio with the MSVC x86/x64 toolset.")
endif()

set(pl_vs_query "${PL_VSWHERE}" -latest -products * -version 17.9
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64)
execute_process(COMMAND ${pl_vs_query} -property installationVersion
    OUTPUT_VARIABLE pl_vs_version OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND ${pl_vs_query} -property installationPath
    OUTPUT_VARIABLE pl_vs_path OUTPUT_STRIP_TRAILING_WHITESPACE)
if(pl_vs_version STREQUAL "")
    message(FATAL_ERROR "Visual Studio 2022 17.9 or newer with the MSVC x86 and x64 toolsets was not found.")
endif()
file(TO_CMAKE_PATH "${pl_vs_path}" pl_vs_path)
string(REGEX MATCH "^[0-9]+" pl_vs_major "${pl_vs_version}")

execute_process(COMMAND "${PL_VSWHERE}" -products * -path "${pl_vs_path}"
        -requires Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset -property installationPath
    OUTPUT_VARIABLE pl_vs_clang OUTPUT_STRIP_TRAILING_WHITESPACE)
if(pl_vs_clang STREQUAL "")
    message(FATAL_ERROR
        "The Visual Studio C++ Clang tools are not installed in ${pl_vs_path}. "
        "Install the \"C++ Clang Compiler for Windows\" and \"MSBuild support for LLVM (clang-cl) toolset\" components.")
endif()

# An older CMake may not know this Visual Studio; fall back to the bundled one
set(pl_cmake "")
foreach(candidate "${CMAKE_COMMAND}" "${pl_vs_path}/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe")
    if(EXISTS "${candidate}")
        execute_process(COMMAND "${candidate}" --help OUTPUT_VARIABLE pl_help ERROR_QUIET)
        string(REGEX MATCH "Visual Studio ${pl_vs_major} [0-9]+" pl_generator "${pl_help}")
        if(pl_generator)
            set(pl_cmake "${candidate}")
            break()
        endif()
    endif()
endforeach()
if(NOT pl_cmake)
    message(FATAL_ERROR
        "CMake ${CMAKE_VERSION} has no Visual Studio ${pl_vs_major} generator. "
        "Install a newer CMake or the \"C++ CMake tools for Windows\" component of Visual Studio.")
endif()
get_filename_component(pl_cmake_dir "${pl_cmake}" DIRECTORY)
find_program(pl_ctest ctest PATHS "${pl_cmake_dir}" NO_DEFAULT_PATH NO_CACHE REQUIRED)

message(STATUS "Matrix generator: ${pl_generator} (${pl_cmake})")
message(STATUS "Matrix configuration: ${pl_config}")

# ---------------------------------------------------------------------------
# Options forwarded to the inner builds
# ---------------------------------------------------------------------------

set(pl_forward "set(PL_BUILD_ALL OFF CACHE BOOL \"\" FORCE)\n")
get_cmake_property(pl_cache_vars CACHE_VARIABLES)
foreach(var ${pl_cache_vars})
    if(var MATCHES "^PL_(BUILD_ALL|PREFIX_PATH_|VSWHERE)")
        continue()
    endif()
    if(var MATCHES "^(PL_.*|BUILD_SHARED_LIBS|FETCHCONTENT_.*|CMAKE_MSVC_RUNTIME_LIBRARY|CMAKE_TOOLCHAIN_FILE|Python3_EXECUTABLE)$")
        get_property(type CACHE ${var} PROPERTY TYPE)
        if(type STREQUAL "UNINITIALIZED" OR type STREQUAL "INTERNAL")
            set(type STRING)
        endif()
        string(APPEND pl_forward "set(${var} [==[${${var}}]==] CACHE ${type} \"\" FORCE)\n")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# Variants
# ---------------------------------------------------------------------------

if(POLICY CMP0225)
    cmake_policy(SET CMP0225 NEW)
endif()
include(ExternalProject)
if(PL_TESTS)
    enable_testing()
endif()

function(pl_add_variant compiler arch)
    set(name "pl-${compiler}-${arch}")
    set(dir "${CMAKE_BINARY_DIR}/${name}")
    set(prefix "${CMAKE_BINARY_DIR}/install/${compiler}-${arch}")

    if(arch STREQUAL "x86")
        set(platform Win32)
        set(prefix_path "${PL_PREFIX_PATH_X86}")
    else()
        set(platform x64)
        set(prefix_path "${PL_PREFIX_PATH_X64}")
    endif()
    set(toolset)
    if(compiler STREQUAL "clang")
        set(toolset -T ClangCL,host=x64)
    else()
        set(toolset -T host=x64)
    endif()

    # Initial cache for the inner build; changing it triggers a reconfigure
    set(cache "${CMAKE_BINARY_DIR}/${name}-cache.cmake")
    set(content "${pl_forward}set(CMAKE_INSTALL_PREFIX [==[${prefix}]==] CACHE PATH \"\" FORCE)\n")
    if(prefix_path)
        string(APPEND content "set(CMAKE_PREFIX_PATH [==[${prefix_path}]==] CACHE STRING \"\" FORCE)\n")
    endif()
    file(CONFIGURE OUTPUT "${cache}" CONTENT "${content}" @ONLY)

    set(install_cmd "")
    if(NOT DEFINED PL_INSTALL OR PL_INSTALL)
        set(install_cmd "${pl_cmake}" --install "${dir}" --config ${pl_config})
    endif()

    ExternalProject_Add(${name}
        PREFIX "${CMAKE_BINARY_DIR}/${name}-steps"
        SOURCE_DIR "${CMAKE_SOURCE_DIR}"
        BINARY_DIR "${dir}"
        DOWNLOAD_COMMAND ""
        CONFIGURE_COMMAND "${pl_cmake}" -S "${CMAKE_SOURCE_DIR}" -B "${dir}"
            -G "${pl_generator}" -A ${platform} ${toolset}
            "-DCMAKE_GENERATOR_INSTANCE=${pl_vs_path}" -C "${cache}"
        BUILD_COMMAND "${pl_cmake}" --build "${dir}" --config ${pl_config} --parallel
        INSTALL_COMMAND ${install_cmd}
        BUILD_ALWAYS TRUE
        USES_TERMINAL_CONFIGURE TRUE
        USES_TERMINAL_BUILD TRUE
        USES_TERMINAL_INSTALL TRUE)
    ExternalProject_Add_StepDependencies(${name} configure "${cache}")

    if(PL_TESTS)
        add_test(NAME ${name}
            COMMAND "${pl_ctest}" --test-dir "${dir}" -C ${pl_config} --output-on-failure)
    endif()
endfunction()

pl_add_variant(msvc x86)
pl_add_variant(msvc x64)
pl_add_variant(clang x86)
pl_add_variant(clang x64)

add_custom_target(pl-all DEPENDS pl-msvc-x86 pl-msvc-x64 pl-clang-x86 pl-clang-x64)
