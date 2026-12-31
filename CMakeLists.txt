cmake_minimum_required(VERSION 3.25)

# PL_BUILD_ALL configures four inner builds (MSVC and Clang, x86 and x64).
# Each inner build includes this file again with PL_BUILD_ALL left OFF.
option(PL_BUILD_ALL "Build x86 and x64 libplacebo with both MSVC and Clang" OFF)

if(PL_BUILD_ALL)
    project(libplacebo LANGUAGES NONE)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/MatrixBuild.cmake")
    return()
endif()

# meson.build stays the single source of the version number.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/meson.build")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/meson.build" pl_meson)
string(REGEX MATCH "# Major version[ \t\r\n]+([0-9]+)" _ "${pl_meson}")
set(majorver "${CMAKE_MATCH_1}")
string(REGEX MATCHALL "\n[ \t]*'[0-9]+':" pl_api_entries "${pl_meson}")
list(LENGTH pl_api_entries apiver)
string(REGEX MATCH "# Fix version[ \t\r\n]+([0-9]+)" _ "${pl_meson}")
set(fixver "${CMAKE_MATCH_1}")
if(majorver STREQUAL "" OR apiver EQUAL 0 OR fixver STREQUAL "")
    message(FATAL_ERROR "Could not read the version number from meson.build")
endif()

# project() may fill in its own default, so look before calling it
get_property(pl_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND NOT CMAKE_BUILD_TYPE AND NOT pl_multi_config)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

project(libplacebo VERSION ${majorver}.${apiver}.${fixver} LANGUAGES C CXX)
if(WIN32)
    enable_language(RC)
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CheckCSourceCompiles)
include(CheckSymbolExists)
include(CheckIncludeFile)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    set(PL_MSVC TRUE)
    if(MSVC_VERSION LESS 1939)
        message(FATAL_ERROR "MSVC 19.39 (Visual Studio 2022 17.9) or newer is required")
    endif()
else()
    set(PL_MSVC FALSE)
endif()
set(PL_CLANG_CL FALSE)
if(CMAKE_C_COMPILER_ID MATCHES "Clang" AND CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(PL_CLANG_CL TRUE)
endif()

# Use the newest dialects this compiler and CMake support. On current MSVC
# and clang-cl that is C23 and C++26, compiled as /std:clatest and /std:c++latest.
set(pl_c_std 23)
if(CMAKE_C_STANDARD_LATEST)
    set(pl_c_std "${CMAKE_C_STANDARD_LATEST}")
endif()
set(pl_cxx_std 26)
if(CMAKE_CXX_STANDARD_LATEST)
    set(pl_cxx_std "${CMAKE_CXX_STANDARD_LATEST}")
endif()
set(CMAKE_C_STANDARD "${pl_c_std}")
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD "${pl_cxx_std}")
set(CMAKE_CXX_STANDARD_REQUIRED ON)
message(STATUS "Language standards: C${CMAKE_C_STANDARD}, C++${CMAKE_CXX_STANDARD}")

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------

if(NOT DEFINED BUILD_SHARED_LIBS)
    option(BUILD_SHARED_LIBS "Build libplacebo as a shared library" ON)
endif()
option(PL_TESTS "Build the test suite" OFF)
option(PL_DEBUG_ABORT "abort() on most runtime errors (only for debugging purposes)" OFF)
option(PL_INSTALL "Generate install rules" ${PROJECT_IS_TOP_LEVEL})

if(WIN32 AND PROJECT_IS_TOP_LEVEL)
    set(pl_fetch_default ON)
else()
    set(pl_fetch_default OFF)
endif()
option(PL_FETCH_DEPS "Download and build glslang and SPIRV-Cross when they are not installed" ${pl_fetch_default})

function(pl_feature name description)
    set(PL_${name} AUTO CACHE STRING "${description} (AUTO, ON, OFF)")
    set_property(CACHE PL_${name} PROPERTY STRINGS AUTO ON OFF)
    string(TOUPPER "${PL_${name}}" value)
    if(value STREQUAL "AUTO" OR value STREQUAL "")
        set(value AUTO)
    elseif(value OR value STREQUAL "ENABLED")
        set(value ON)
    else()
        set(value OFF)
    endif()
    set(PL_${name} ${value} PARENT_SCOPE)
endfunction()

pl_feature(VULKAN "Vulkan-based renderer")
pl_feature(VK_PROC_ADDR "Link directly against vkGetInstanceProcAddr")
pl_feature(OPENGL "OpenGL-based renderer")
pl_feature(GL_PROC_ADDR "Enable built-in OpenGL loader")
pl_feature(D3D11 "Direct3D 11 based renderer")
pl_feature(GLSLANG "glslang SPIR-V compiler")
pl_feature(SHADERC "libshaderc SPIR-V compiler")
pl_feature(LCMS "LittleCMS 2 support")
pl_feature(DOVI "Dolby Vision reshaping support")
pl_feature(LIBDOVI "libdovi support")
pl_feature(XXHASH "Use libxxhash as a faster replacement for internal siphash")
set(PL_VULKAN_REGISTRY "" CACHE FILEPATH "Path to the Vulkan XML registry (vk.xml)")

# Resolves a tri-state feature into PL_HAVE_<name> and records it.
macro(pl_component name found reason)
    if(PL_${name} STREQUAL "OFF")
        set(PL_HAVE_${name} OFF)
    elseif(${found})
        set(PL_HAVE_${name} ON)
    elseif(PL_${name} STREQUAL "ON")
        message(FATAL_ERROR "PL_${name} is ON, but ${reason}")
    else()
        set(PL_HAVE_${name} OFF)
    endif()
    list(APPEND PL_COMPONENTS ${name})
endmacro()

# ---------------------------------------------------------------------------
# Code generation
# ---------------------------------------------------------------------------

set(PL_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src")
set(PL_GEN "${CMAKE_CURRENT_BINARY_DIR}/gen")
set(PL_3RDPARTY "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty")

if(Python3_EXECUTABLE)
    set(PL_PYTHON "${Python3_EXECUTABLE}")
elseif(CMAKE_HOST_WIN32)
    # Prefer a real interpreter: the WindowsApps alias is unreliable under CMake
    file(GLOB pl_py_dirs "$ENV{LOCALAPPDATA}/Python/pythoncore-*" "$ENV{LOCALAPPDATA}/Programs/Python/Python*"
        "$ENV{ProgramFiles}/Python*" "C:/Python*")
    list(SORT pl_py_dirs COMPARE NATURAL ORDER DESCENDING)
    find_program(PL_PYTHON NAMES python PATHS ${pl_py_dirs} NO_DEFAULT_PATH)
endif()
if(NOT PL_PYTHON)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    set(PL_PYTHON "${Python3_EXECUTABLE}")
endif()
message(STATUS "Python interpreter: ${PL_PYTHON}")
set(PL_RUN_TOOL "${PL_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_tool.py")
execute_process(
    COMMAND ${PL_RUN_TOOL} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_modules.py" jinja2
    RESULT_VARIABLE pl_result)
if(NOT pl_result EQUAL 0)
    message(FATAL_ERROR "The Python module jinja2 was not found. Run `git submodule update --init`.")
endif()

set(pl_glsl_tool "${CMAKE_CURRENT_SOURCE_DIR}/tools/glsl_preproc")
file(GLOB pl_glsl_deps "${pl_glsl_tool}/*.py" "${pl_glsl_tool}/templates/*.j2")
list(APPEND pl_glsl_deps "${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_tool.py")

function(pl_glsl_source file out)
    set(output "${PL_GEN}/${file}")
    get_filename_component(dir "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${dir}")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND ${PL_RUN_TOOL} "${pl_glsl_tool}/main.py" "${PL_SRC}/${file}" "${output}"
        DEPENDS "${PL_SRC}/${file}" ${pl_glsl_deps}
        COMMENT "Preprocessing GLSL in ${file}"
        VERBATIM)
    set(${out} "${output}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# Sources and dependencies
# ---------------------------------------------------------------------------

set(PL_SOURCES)
set(PL_COMPONENTS)
set(PL_INTERNAL_DEFS)
set(PL_DEPS)
set(PL_INCLUDES "${PL_GEN}" "${PL_SRC}" "${PL_SRC}/shaders")
set(PL_PUBLIC_INCLUDES)
set(PL_EXPORT_FIND)
set(PL_FETCHED_LIBS)

set(PL_TESTS_LIST cache colorspace common compositor dither dummy lut filters scene options queue string tone_mapping utils)

foreach(f cache colorspace common compositor dither dispatch dummy filters format gamut_mapping
          glsl/spirv gpu gpu/utils log options pl_alloc pl_string scene swapchain tone_mapping
          utils/dolbyvision utils/frame_queue utils/upload)
    list(APPEND PL_SOURCES "${PL_SRC}/${f}.c")
endforeach()
list(APPEND PL_SOURCES "${PL_SRC}/convert.cc")

foreach(f renderer shaders
          shaders/colorspace shaders/custom shaders/custom_mpv shaders/deinterlacing shaders/dithering
          shaders/film_grain shaders/film_grain_av1 shaders/film_grain_h274 shaders/icc shaders/lut
          shaders/motion shaders/pyramid shaders/sampling)
    pl_glsl_source("${f}.c" generated)
    list(APPEND PL_SOURCES "${generated}")
endforeach()

macro(pl_add_sources dir)
    foreach(f ${ARGN})
        list(APPEND PL_SOURCES "${PL_SRC}/${dir}/${f}")
    endforeach()
endmacro()

if(WIN32)
    list(APPEND PL_INTERNAL_DEFS PL_HAVE_DBGHELP)
    list(APPEND PL_DEPS shlwapi)
else()
    find_package(Threads REQUIRED)
    list(APPEND PL_DEPS Threads::Threads m)
    list(APPEND PL_EXPORT_FIND Threads)
    set(CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
    set(CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    check_symbol_exists(pthread_condattr_setclock pthread.h pl_has_setclock)
    unset(CMAKE_REQUIRED_LIBRARIES)
    unset(CMAKE_REQUIRED_DEFINITIONS)
    check_symbol_exists(backtrace_symbols execinfo.h pl_has_execinfo)
    if(pl_has_execinfo)
        list(APPEND PL_INTERNAL_DEFS PL_HAVE_EXECINFO)
    endif()
endif()

if(IS_DIRECTORY "${PL_3RDPARTY}/fast_float/include")
    list(APPEND PL_INCLUDES "${PL_3RDPARTY}/fast_float/include")
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Dependencies.cmake")

# ---------------------------------------------------------------------------
# Generated configuration
# ---------------------------------------------------------------------------

set(extra_defs "")
foreach(name ${PL_COMPONENTS})
    if(PL_HAVE_${name})
        string(APPEND extra_defs "#define PL_HAVE_${name} 1\n")
        message(STATUS "  ${name}: YES")
    else()
        string(APPEND extra_defs "#undef PL_HAVE_${name}\n")
        message(STATUS "  ${name}: NO")
    endif()
endforeach()
configure_file("${PL_SRC}/include/libplacebo/config.h.in" "${PL_GEN}/include/libplacebo/config.h" @ONLY)

set(pl_config "#define BUILD_API_VER ${apiver}\n#define BUILD_FIX_VER ${fixver}\n")
if(PL_DEBUG_ABORT)
    list(APPEND PL_INTERNAL_DEFS PL_DEBUG_ABORT)
endif()
foreach(def ${PL_INTERNAL_DEFS})
    string(APPEND pl_config "#define ${def}\n")
endforeach()
file(CONFIGURE OUTPUT "${PL_GEN}/config_internal.h" CONTENT "${pl_config}")

set(pl_version_cmd "${PL_PYTHON}" "${PL_SRC}/version.py" "${PL_SRC}/version.h.in"
    "${PL_GEN}/version.h" "${PL_SRC}" "v${PROJECT_VERSION}")
execute_process(COMMAND ${pl_version_cmd})
add_custom_target(pl_version COMMAND ${pl_version_cmd} BYPRODUCTS "${PL_GEN}/version.h" VERBATIM)

# ---------------------------------------------------------------------------
# Compile settings
# ---------------------------------------------------------------------------

add_library(pl_settings INTERFACE)
target_include_directories(pl_settings INTERFACE
    "${PL_GEN}/include" "${PL_SRC}/include" ${PL_INCLUDES} ${PL_PUBLIC_INCLUDES})
target_link_libraries(pl_settings INTERFACE ${PL_DEPS} ${PL_DIRECT_DEPS})

if(WIN32)
    target_compile_definitions(pl_settings INTERFACE
        _WIN32_WINNT=0x0601 _USE_MATH_DEFINES WIN32_LEAN_AND_MEAN NOMINMAX
        _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
else()
    target_compile_definitions(pl_settings INTERFACE
        PL_HAVE_PTHREAD _ISOC99_SOURCE _ISOC11_SOURCE _GNU_SOURCE)
    if(pl_has_setclock)
        target_compile_definitions(pl_settings INTERFACE PTHREAD_HAS_SETCLOCK)
    endif()
endif()
if(PL_HAVE_D3D11)
    target_compile_definitions(pl_settings INTERFACE COBJMACROS)
endif()

# C and C++ sources are compiled by separate targets, because the Visual
# Studio generator drops per-language compile options in mixed targets.
if(PL_MSVC)
    # typeof and empty initializers need C23 mode. CMake maps the latest C
    # standard to /std:clatest on MSVC.
    set(pl_c_flags /experimental:c11atomics)
    set(pl_test_flags /wd4505)
    target_compile_options(pl_settings INTERFACE
        /utf-8 /Zc:preprocessor
        /wd4018 # signed/unsigned mismatch
        /wd4068 # unknown pragma
        /wd4090 # different const qualifiers
        /wd4100 # unreferenced parameter
        /wd4101 # unreferenced local variable
        /wd4146 # unary minus on unsigned type
        /wd4200 # zero-sized array in struct
        /wd4204 # non-constant aggregate initializer
        /wd4221 # non-constant initializer using address of automatic
        /wd4244 /wd4245 /wd4267 /wd4305 # conversions
        /wd4308 # negative integer converted to unsigned
        /wd4389 # signed/unsigned mismatch
        /wd4456 /wd4457 /wd4459 # shadowed declarations
        /wd4701 /wd4703 /wd4706
        /wd5287
        /wd4024 /wd4047 # pointer converted to bool
        /we4013 # implicit function declaration
        /we4133) # incompatible pointer types
else()
    set(pl_gnu_flags -Wundef -Wshadow -Wparentheses -Wpointer-arith
        -fno-math-errno -fno-signed-zeros -fno-trapping-math)
    set(pl_c_flags -Wmissing-prototypes -Wno-sign-compare -Wno-unused-parameter
        -Wno-missing-field-initializers -Wno-type-limits
        -Werror=implicit-function-declaration -Werror=incompatible-pointer-types)
    if(CMAKE_C_COMPILER_ID MATCHES "Clang")
        list(APPEND pl_c_flags -Wno-missing-braces -Wno-c23-extensions -Wno-unknown-warning-option)
    endif()
    set(pl_test_flags -Wno-unused-function)
    if(PL_CLANG_CL)
        # clang-cl: the sources rely on GNU extensions such as __typeof__
        list(APPEND pl_c_flags -std=gnu23)
        list(TRANSFORM pl_gnu_flags PREPEND "/clang:")
        list(TRANSFORM pl_c_flags PREPEND "/clang:")
        list(TRANSFORM pl_test_flags PREPEND "/clang:")
    else()
        list(PREPEND pl_gnu_flags -Wall -Wextra)
    endif()
    target_compile_options(pl_settings INTERFACE ${pl_gnu_flags})
endif()
if(PL_CLANG_CL)
    # lld-link keeps unreferenced code when debug info is on. Strip it in
    # optimized builds; without this, Windows refused to run some x86 tests.
    set(pl_link_opts "$<$<NOT:$<CONFIG:Debug>>:/INCREMENTAL:NO>"
        "$<$<NOT:$<CONFIG:Debug>>:/OPT:REF>" "$<$<NOT:$<CONFIG:Debug>>:/OPT:ICF>")
    target_link_options(pl_settings INTERFACE ${pl_link_opts})
endif()

# ---------------------------------------------------------------------------
# Library
# ---------------------------------------------------------------------------

set(pl_c_sources ${PL_SOURCES})
set(pl_cxx_sources ${PL_SOURCES})
list(FILTER pl_c_sources EXCLUDE REGEX "\\.cc$")
list(FILTER pl_cxx_sources INCLUDE REGEX "\\.cc$")

add_library(pl_objects OBJECT ${pl_c_sources})
target_compile_options(pl_objects PRIVATE ${pl_c_flags})
add_library(pl_objects_cxx OBJECT ${pl_cxx_sources})
set(pl_objects $<TARGET_OBJECTS:pl_objects> $<TARGET_OBJECTS:pl_objects_cxx>)

foreach(t pl_objects pl_objects_cxx)
    target_link_libraries(${t} PRIVATE pl_settings)
    add_dependencies(${t} pl_version)
    set_target_properties(${t} PROPERTIES
        C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
    if(BUILD_SHARED_LIBS)
        target_compile_definitions(${t} PRIVATE PL_EXPORT)
    else()
        target_compile_definitions(${t} PRIVATE PL_STATIC)
    endif()
endforeach()

add_library(placebo ${pl_objects})
add_library(libplacebo::libplacebo ALIAS placebo)
target_link_options(placebo PRIVATE ${pl_link_opts})
set_target_properties(placebo PROPERTIES
    EXPORT_NAME libplacebo
    OUTPUT_NAME placebo
    VERSION ${PROJECT_VERSION}
    SOVERSION ${apiver}
    LINKER_LANGUAGE CXX)
target_include_directories(placebo PUBLIC
    "$<BUILD_INTERFACE:${PL_GEN}/include>"
    "$<BUILD_INTERFACE:${PL_SRC}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
foreach(dir ${PL_PUBLIC_INCLUDES})
    target_include_directories(placebo PUBLIC "$<BUILD_INTERFACE:${dir}>")
endforeach()

if(BUILD_SHARED_LIBS)
    target_link_libraries(placebo PRIVATE "$<BUILD_INTERFACE:${PL_DEPS};${PL_DIRECT_DEPS}>")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(placebo PRIVATE -Wl,--exclude-libs,ALL)
    endif()
    if(WIN32)
        set_target_properties(placebo PROPERTIES PREFIX lib OUTPUT_NAME "placebo-${apiver}")
        set(PL_MAJOR ${majorver})
        set(PL_MINOR ${apiver})
        set(PL_PATCH ${fixver})
        set(pl_rc_in "${CMAKE_CURRENT_SOURCE_DIR}/win32/libplacebo.rc.in")
        set(pl_rc_defs "${CMAKE_CURRENT_SOURCE_DIR}/cmake/winres.h")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pl_rc_in}" "${pl_rc_defs}")
        file(READ "${pl_rc_in}" pl_rc)
        file(READ "${pl_rc_defs}" pl_rc_consts)
        string(REPLACE "#include <winuser.h>" "${pl_rc_consts}" pl_rc "${pl_rc}")
        string(REPLACE "#include <winver.h>" "" pl_rc "${pl_rc}")
        string(REPLACE "\"libplacebo.manifest\""
            "\"${CMAKE_CURRENT_SOURCE_DIR}/win32/libplacebo.manifest\"" pl_rc "${pl_rc}")
        file(CONFIGURE OUTPUT "${PL_GEN}/libplacebo.rc" CONTENT "${pl_rc}" @ONLY)
        target_sources(placebo PRIVATE "${PL_GEN}/libplacebo.rc")
        set_source_files_properties("${PL_GEN}/libplacebo.rc" PROPERTIES
            OBJECT_DEPENDS "${PL_GEN}/version.h")
        if(MSVC)
            # The resource script already embeds the manifest
            target_link_options(placebo PRIVATE /MANIFEST:NO)
        endif()
    endif()
else()
    target_compile_definitions(placebo PUBLIC PL_STATIC)
    target_link_libraries(placebo PRIVATE "$<BUILD_INTERFACE:${PL_DEPS}>" ${PL_DIRECT_DEPS})
    if(PL_INSTALL)
        target_link_libraries(placebo PRIVATE "$<INSTALL_INTERFACE:${PL_INSTALL_DEPS}>")
    endif()
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------

if(PL_INSTALL)
    install(TARGETS placebo EXPORT libplacebo-targets
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(DIRECTORY "${PL_SRC}/include/libplacebo" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        FILES_MATCHING PATTERN "*.h")
    install(FILES "${PL_GEN}/include/libplacebo/config.h" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/libplacebo)

    if(NOT BUILD_SHARED_LIBS AND PL_FETCHED_LIBS)
        install(TARGETS ${PL_FETCHED_LIBS} EXPORT libplacebo-targets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/libplacebo)
    endif()

    set(PL_FIND_DEPENDENCIES "")
    if(NOT BUILD_SHARED_LIBS)
        foreach(pkg ${PL_EXPORT_FIND})
            string(APPEND PL_FIND_DEPENDENCIES "find_dependency(${pkg})\n")
        endforeach()
    endif()

    set(pl_cmake_dir ${CMAKE_INSTALL_LIBDIR}/cmake/libplacebo)
    configure_package_config_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/libplacebo-config.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/libplacebo-config.cmake" INSTALL_DESTINATION ${pl_cmake_dir})
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/libplacebo-config-version.cmake"
        COMPATIBILITY SameMajorVersion)
    install(EXPORT libplacebo-targets NAMESPACE libplacebo:: DESTINATION ${pl_cmake_dir})
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/libplacebo-config.cmake"
                  "${CMAKE_CURRENT_BINARY_DIR}/libplacebo-config-version.cmake"
            DESTINATION ${pl_cmake_dir})
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------

if(PL_TESTS)
    enable_testing()
    # Tests use internal symbols, so they link the objects directly.
    add_library(pl_test_lib STATIC ${pl_objects})
    target_link_libraries(pl_test_lib PUBLIC pl_settings)
    target_compile_definitions(pl_test_lib INTERFACE PL_STATIC)
    set_target_properties(pl_test_lib PROPERTIES LINKER_LANGUAGE CXX)

    foreach(t ${PL_TESTS_LIST})
        set(srcs "${PL_SRC}/tests/${t}.c")
        set(timeout 120)
        if(t MATCHES "^(vulkan|opengl_surfaceless|d3d11|dummy)$")
            list(APPEND srcs "${PL_SRC}/tests/gpu_tests.c")
            # Shader compilation on real GPUs can take several minutes
            set(timeout 600)
        endif()
        add_executable(test_${t} ${srcs})
        target_link_libraries(test_${t} PRIVATE pl_test_lib)
        target_compile_options(test_${t} PRIVATE ${pl_c_flags} ${pl_test_flags})
        add_test(NAME ${t} COMMAND test_${t})
        set_tests_properties(${t} PROPERTIES TIMEOUT ${timeout} SKIP_RETURN_CODE 77)
    endforeach()

    # Optional decoder helper tests, matching the Meson suite when the
    # corresponding libraries and headers are available.
    set(pl_have_dav1d OFF)
    pl_find_pkg(dav1d "dav1d")
    if(NOT TARGET pl_dep_dav1d)
        pl_find_manual(dav1d HEADER dav1d/dav1d.h LIBS dav1d libdav1d)
    endif()
    if(TARGET pl_dep_dav1d)
        set(pl_have_dav1d ON)
        add_executable(test_dav1d "${PL_SRC}/tests/dav1d.c")
        target_link_libraries(test_dav1d PRIVATE pl_test_lib pl_dep_dav1d)
        target_compile_options(test_dav1d PRIVATE ${pl_c_flags} ${pl_test_flags})
        add_test(NAME dav1d COMMAND test_dav1d)
        set_tests_properties(dav1d PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
    endif()

    set(pl_have_libav OFF)
    pl_find_pkg(libavutil "libavutil>=55.74.100")
    pl_find_pkg(libavcodec "libavcodec")
    pl_find_pkg(libavformat "libavformat")
    if(NOT TARGET pl_dep_libavutil)
        pl_find_manual(libavutil HEADER libavutil/pixdesc.h LIBS avutil libavutil)
    endif()
    if(NOT TARGET pl_dep_libavcodec)
        pl_find_manual(libavcodec HEADER libavcodec/avcodec.h LIBS avcodec libavcodec)
    endif()
    if(NOT TARGET pl_dep_libavformat)
        pl_find_manual(libavformat HEADER libavformat/avformat.h LIBS avformat libavformat)
    endif()
    if(TARGET pl_dep_libavutil AND TARGET pl_dep_libavcodec AND TARGET pl_dep_libavformat)
        set(pl_have_libav ON)
        add_executable(test_libav "${PL_SRC}/tests/libav.c")
        target_link_libraries(test_libav PRIVATE pl_test_lib pl_dep_libavutil pl_dep_libavcodec pl_dep_libavformat)
        target_compile_options(test_libav PRIVATE ${pl_c_flags} ${pl_test_flags})
        add_test(NAME libav COMMAND test_libav)
        set_tests_properties(libav PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
    endif()

    # Make sure every public header compiles on its own as C and as C++
    file(GLOB_RECURSE pl_headers RELATIVE "${PL_SRC}/include/libplacebo"
        "${PL_SRC}/include/libplacebo/*.h")
    list(FILTER pl_headers EXCLUDE REGEX "internal")
    if(NOT pl_have_dav1d)
        list(FILTER pl_headers EXCLUDE REGEX "dav1d")
    endif()
    if(NOT pl_have_libav)
        list(FILTER pl_headers EXCLUDE REGEX "libav")
    endif()
    if(NOT WIN32)
        list(FILTER pl_headers EXCLUDE REGEX "d3d11")
    endif()
    if(NOT PL_PUBLIC_INCLUDES)
        list(FILTER pl_headers EXCLUDE REGEX "^vulkan")
    endif()
    set(pl_include_srcs)
    foreach(header config.h ${pl_headers})
        string(MAKE_C_IDENTIFIER "${header}" id)
        foreach(lang c cpp)
            set(out "${PL_GEN}/test_include/include_${id}.${lang}")
            configure_file("${PL_SRC}/tests/include/include_tmpl.${lang}" "${out}" @ONLY)
            list(APPEND pl_include_srcs "${out}")
        endforeach()
    endforeach()
    add_library(pl_test_include OBJECT ${pl_include_srcs})
    target_include_directories(pl_test_include PRIVATE
        "${PL_GEN}/include" "${PL_SRC}/include" ${PL_PUBLIC_INCLUDES})
    target_compile_definitions(pl_test_include PRIVATE PL_STATIC)
    if(pl_have_dav1d)
        target_link_libraries(pl_test_include PRIVATE pl_dep_dav1d)
    endif()
    if(pl_have_libav)
        target_link_libraries(pl_test_include PRIVATE pl_dep_libavutil pl_dep_libavcodec pl_dep_libavformat)
    endif()
    if(PL_MSVC)
        target_compile_options(pl_test_include PRIVATE /wd4068)
    endif()
endif()
