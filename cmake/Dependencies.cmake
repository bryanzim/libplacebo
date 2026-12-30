# Optional dependencies and the sources of each backend.

set(PL_INSTALL_DEPS ${PL_DEPS})
set(PL_DIRECT_DEPS)

set(pl_lib_hints)
set(pl_inc_hints)
if(DEFINED ENV{VULKAN_SDK})
    file(TO_CMAKE_PATH "$ENV{VULKAN_SDK}" PL_VULKAN_SDK)
    if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
        # The SDK's CMake packages and Lib directory are 64-bit only
        list(APPEND pl_lib_hints "${PL_VULKAN_SDK}/Lib32")
        list(APPEND pl_inc_hints "${PL_VULKAN_SDK}/Include")
        list(APPEND CMAKE_IGNORE_PREFIX_PATH "${PL_VULKAN_SDK}")
    else()
        list(APPEND CMAKE_PREFIX_PATH "${PL_VULKAN_SDK}")
    endif()
endif()
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(pl_lib_suffixes Lib32 lib/x86)
else()
    set(pl_lib_suffixes lib/x64)
endif()

if(NOT MSVC)
    find_package(PkgConfig QUIET)
endif()

macro(pl_link)
    list(APPEND PL_DEPS ${ARGN})
    list(APPEND PL_INSTALL_DEPS ${ARGN})
endmacro()

# Wraps a manually located header and library in an imported target.
function(pl_find_manual name)
    cmake_parse_arguments(arg "" "HEADER" "LIBS;SUFFIXES" ${ARGN})
    find_path(PL_${name}_INCLUDE_DIR ${arg_HEADER} HINTS ${pl_inc_hints} PATH_SUFFIXES ${arg_SUFFIXES})
    find_library(PL_${name}_LIBRARY NAMES ${arg_LIBS} HINTS ${pl_lib_hints} PATH_SUFFIXES ${pl_lib_suffixes})
    mark_as_advanced(PL_${name}_INCLUDE_DIR PL_${name}_LIBRARY)
    if(PL_${name}_INCLUDE_DIR AND PL_${name}_LIBRARY)
        add_library(pl_dep_${name} INTERFACE IMPORTED GLOBAL)
        set_target_properties(pl_dep_${name} PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${PL_${name}_INCLUDE_DIR}"
            INTERFACE_LINK_LIBRARIES "${PL_${name}_LIBRARY}")
    endif()
endfunction()

macro(pl_find_pkg name spec)
    if(PKG_CONFIG_FOUND AND NOT TARGET pl_dep_${name})
        pkg_check_modules(pl_pc_${name} QUIET IMPORTED_TARGET GLOBAL ${spec})
        if(TARGET PkgConfig::pl_pc_${name})
            add_library(pl_dep_${name} ALIAS PkgConfig::pl_pc_${name})
        endif()
    endif()
endmacro()

# Links a dependency found through pkg-config or pl_find_manual.
macro(pl_link_manual name)
    list(APPEND PL_DEPS pl_dep_${name})
    if(TARGET PkgConfig::pl_pc_${name})
        list(APPEND PL_INSTALL_DEPS ${pl_pc_${name}_LINK_LIBRARIES})
    else()
        list(APPEND PL_INSTALL_DEPS "${PL_${name}_LIBRARY}")
    endif()
endmacro()

# Builds a fetched dependency as static libraries private to this build.
# The pinned commits below correspond to the vulkan-sdk-1.4.370.0 tag.
function(pl_fetch name repo commit)
    include(FetchContent)
    FetchContent_Declare(${name}
        URL "https://github.com/${repo}/archive/${commit}.tar.gz"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR do-not-add)
    FetchContent_MakeAvailable(${name})
    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    foreach(opt ${ARGN})
        string(REPLACE "=" ";" kv "${opt}")
        list(GET kv 0 k)
        list(GET kv 1 v)
        set(${k} ${v})
    endforeach()
    add_subdirectory("${${name}_SOURCE_DIR}" "${${name}_BINARY_DIR}" EXCLUDE_FROM_ALL SYSTEM)
    set(${name}_SOURCE_DIR "${${name}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

# Records fetched static libraries so that a static libplacebo can install them
macro(pl_link_fetched)
    foreach(lib ${ARGN})
        if(TARGET ${lib})
            get_target_property(type ${lib} TYPE)
            if(type STREQUAL "STATIC_LIBRARY")
                list(APPEND PL_FETCHED_LIBS ${lib})
                # Their headers are private to libplacebo and are not installed
                get_target_property(inc ${lib} INTERFACE_INCLUDE_DIRECTORIES)
                if(inc)
                    string(REPLACE ";" "$<SEMICOLON>" inc "${inc}")
                    set_target_properties(${lib} PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "$<BUILD_INTERFACE:${inc}>")
                endif()
            endif()
        endif()
    endforeach()
    list(APPEND PL_DIRECT_DEPS ${ARGN})
endmacro()

# ---------------------------------------------------------------------------
# Vulkan availability (decides whether a SPIR-V compiler is worth fetching)
# ---------------------------------------------------------------------------

set(pl_vk_headers OFF)
set(pl_vk_registry "${PL_VULKAN_REGISTRY}")
if(IS_DIRECTORY "${PL_3RDPARTY}/Vulkan-Headers/include")
    list(APPEND PL_PUBLIC_INCLUDES "${PL_3RDPARTY}/Vulkan-Headers/include")
    set(pl_vk_registry "${PL_3RDPARTY}/Vulkan-Headers/registry/vk.xml")
    set(pl_vk_headers ON)
else()
    find_path(PL_VULKAN_INCLUDE_DIR vulkan/vulkan_core.h HINTS ${pl_inc_hints})
    mark_as_advanced(PL_VULKAN_INCLUDE_DIR)
    if(PL_VULKAN_INCLUDE_DIR)
        list(APPEND PL_PUBLIC_INCLUDES "${PL_VULKAN_INCLUDE_DIR}")
        if(NOT pl_vk_registry)
            find_file(pl_vk_xml vk.xml PATH_SUFFIXES share/vulkan/registry vulkan/registry
                HINTS "${PL_VULKAN_INCLUDE_DIR}/.." NO_CACHE)
            set(pl_vk_registry "${pl_vk_xml}")
        endif()
        file(STRINGS "${PL_VULKAN_INCLUDE_DIR}/vulkan/vulkan_core.h" pl_vk14 REGEX "define VK_VERSION_1_4 ")
        if(pl_vk14 AND pl_vk_registry)
            set(pl_vk_headers ON)
        endif()
    endif()
endif()

set(pl_d3d11_possible OFF)
if(WIN32 AND NOT PL_D3D11 STREQUAL "OFF")
    check_include_file(d3d11_4.h pl_has_d3d11_4)
    check_include_file(dxgi1_6.h pl_has_dxgi1_6)
    if(pl_has_d3d11_4 AND pl_has_dxgi1_6)
        set(pl_d3d11_possible ON)
    endif()
endif()

set(pl_want_spirv OFF)
if(pl_d3d11_possible OR (pl_vk_headers AND NOT PL_VULKAN STREQUAL "OFF"))
    set(pl_want_spirv ON)
endif()

# ---------------------------------------------------------------------------
# shaderc
# ---------------------------------------------------------------------------

set(pl_found OFF)
if(NOT PL_SHADERC STREQUAL "OFF")
    find_package(unofficial-shaderc CONFIG QUIET)
    if(TARGET unofficial::shaderc::shaderc)
        set(pl_shaderc unofficial::shaderc::shaderc)
        pl_link(${pl_shaderc})
        list(APPEND PL_EXPORT_FIND "unofficial-shaderc CONFIG")
        set(pl_found ON)
    else()
        pl_find_pkg(shaderc shaderc)
        if(NOT TARGET pl_dep_shaderc)
            pl_find_manual(shaderc HEADER shaderc/shaderc.h LIBS shaderc_shared shaderc_combined shaderc)
        endif()
        if(TARGET pl_dep_shaderc)
            set(pl_shaderc pl_dep_shaderc)
            pl_link_manual(shaderc)
            set(pl_found ON)
        endif()
    endif()
endif()
pl_component(SHADERC pl_found "libshaderc was not found")
if(PL_HAVE_SHADERC)
    pl_add_sources(glsl spirv_shaderc.c)
    set(CMAKE_REQUIRED_LIBRARIES ${pl_shaderc})
    check_symbol_exists(shaderc_env_version_vulkan_1_4 shaderc/shaderc.h pl_shaderc_vk14)
    check_symbol_exists(shaderc_env_version_vulkan_1_3 shaderc/shaderc.h pl_shaderc_vk13)
    unset(CMAKE_REQUIRED_LIBRARIES)
    if(pl_shaderc_vk14)
        list(APPEND PL_INTERNAL_DEFS PL_HAVE_SHADERC_VK_1_4)
    endif()
    if(pl_shaderc_vk13)
        list(APPEND PL_INTERNAL_DEFS PL_HAVE_SHADERC_VK_1_3)
    endif()
endif()

# ---------------------------------------------------------------------------
# glslang
# ---------------------------------------------------------------------------

set(pl_found OFF)
if(PL_HAVE_SHADERC AND PL_GLSLANG STREQUAL "AUTO")
    message(STATUS "Skipping glslang because shaderc is available")
elseif(NOT PL_GLSLANG STREQUAL "OFF")
    set(pl_glslang_targets glslang::SPIRV glslang::glslang glslang::glslang-default-resource-limits)
    if(NOT TARGET glslang::glslang)
        find_package(glslang CONFIG QUIET)
        if(glslang_FOUND)
            list(APPEND PL_EXPORT_FIND "glslang CONFIG")
        endif()
    endif()
    if(TARGET glslang::glslang OR TARGET glslang::SPIRV)
        foreach(t ${pl_glslang_targets})
            if(TARGET ${t})
                pl_link(${t})
            endif()
        endforeach()
        set(pl_found ON)
    else()
        pl_find_pkg(glslang glslang)
        if(TARGET pl_dep_glslang)
            pl_link_manual(glslang)
            set(pl_found ON)
        elseif(PL_FETCH_DEPS AND (pl_want_spirv OR PL_GLSLANG STREQUAL "ON"))
            message(STATUS "Fetching glslang")
            pl_fetch(glslang KhronosGroup/glslang d1af4663be4afac702c852479b233a93272165b9
                ENABLE_OPT=OFF ENABLE_HLSL=OFF ENABLE_GLSLANG_BINARIES=OFF
                GLSLANG_TESTS=OFF GLSLANG_ENABLE_INSTALL=OFF BUILD_EXTERNAL=OFF)
            # The source tree keeps SPIRV/ outside glslang/, unlike an install
            file(CONFIGURE OUTPUT "${PL_GEN}/deps/glslang/SPIRV/GlslangToSpv.h"
                CONTENT "#include \"${glslang_SOURCE_DIR}/SPIRV/GlslangToSpv.h\"\n")
            list(APPEND PL_INCLUDES "${PL_GEN}/deps")
            pl_link_fetched(glslang glslang-default-resource-limits)
            set(pl_found ON)
        endif()
    endif()
endif()
pl_component(GLSLANG pl_found "glslang was not found")
if(PL_HAVE_GLSLANG)
    pl_add_sources(glsl glslang.cc glslang_resources.c spirv_glslang.c)
endif()

# ---------------------------------------------------------------------------
# D3D11
# ---------------------------------------------------------------------------

set(pl_found OFF)
if(pl_d3d11_possible)
    if(NOT TARGET spirv-cross-c AND NOT TARGET spirv-cross-c-shared)
        find_package(spirv_cross_c_shared CONFIG QUIET)
        if(TARGET spirv-cross-c-shared)
            list(APPEND PL_EXPORT_FIND "spirv_cross_c_shared CONFIG")
        else()
            # The static packages do not declare their own dependencies
            foreach(c core glsl hlsl msl cpp reflect util c)
                find_package(spirv_cross_${c} CONFIG QUIET)
                if(spirv_cross_${c}_FOUND)
                    list(APPEND PL_EXPORT_FIND "spirv_cross_${c} CONFIG")
                endif()
            endforeach()
        endif()
    endif()
    if(TARGET spirv-cross-c-shared)
        pl_link(spirv-cross-c-shared)
        set(pl_found ON)
    elseif(TARGET spirv-cross-c)
        pl_link(spirv-cross-c)
        set(pl_found ON)
    else()
        pl_find_pkg(spvc "spirv-cross-c-shared>=0.29.0")
        if(NOT TARGET pl_dep_spvc)
            pl_find_manual(spvc HEADER spirv_cross_c.h LIBS spirv-cross-c-shared SUFFIXES spirv_cross)
        endif()
        if(TARGET pl_dep_spvc)
            pl_link_manual(spvc)
            set(pl_found ON)
        elseif(PL_FETCH_DEPS)
            message(STATUS "Fetching SPIRV-Cross")
            pl_fetch(spirv_cross KhronosGroup/SPIRV-Cross 9386697ee5848b5244ebd39009568822a9d915bb
                SPIRV_CROSS_CLI=OFF SPIRV_CROSS_ENABLE_TESTS=OFF SPIRV_CROSS_SKIP_INSTALL=ON
                SPIRV_CROSS_ENABLE_MSL=OFF SPIRV_CROSS_ENABLE_CPP=OFF
                SPIRV_CROSS_ENABLE_REFLECT=OFF SPIRV_CROSS_ENABLE_UTIL=OFF
                SPIRV_CROSS_FORCE_PIC=ON)
            pl_link_fetched(spirv-cross-c spirv-cross-hlsl spirv-cross-glsl spirv-cross-core)
            set(pl_found ON)
        endif()
    endif()
endif()
pl_component(D3D11 pl_found "the D3D11 headers or SPIRV-Cross were not found")
if(PL_HAVE_D3D11)
    pl_link(version)
    list(APPEND PL_TESTS_LIST d3d11)
    pl_add_sources(d3d11 context.c formats.c gpu.c gpu_buf.c gpu_tex.c gpu_pass.c swapchain.c utils.c)
    pl_add_sources(dxgi debug.c formats.c hlsl.c swapchain.c utils.c)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    check_c_source_compiles("#include <windows.h>\n#include <d3d11sdklayers.h>\nconst void *p = &DXGI_DEBUG_D3D11;" pl_has_dxgi_debug_d3d11)
    check_c_source_compiles("#include <windows.h>\n#include <dxgidebug.h>\nconst void *p = &IID_IDXGIInfoQueue;" pl_has_dxgi_debug)
    unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
    if(pl_has_dxgi_debug_d3d11)
        list(APPEND PL_INTERNAL_DEFS PL_HAVE_DXGI_DEBUG_D3D11)
    endif()
    if(pl_has_dxgi_debug)
        list(APPEND PL_INTERNAL_DEFS PL_HAVE_DXGI_DEBUG)
    endif()
elseif(WIN32)
    pl_add_sources(d3d11 stubs.c)
endif()

# ---------------------------------------------------------------------------
# OpenGL
# ---------------------------------------------------------------------------

set(pl_found OFF)
if(NOT PL_OPENGL STREQUAL "OFF")
    execute_process(COMMAND ${PL_RUN_TOOL} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_modules.py" glad
        RESULT_VARIABLE pl_result)
    if(pl_result EQUAL 0)
        set(pl_found ON)
    endif()
endif()
pl_component(OPENGL pl_found "glad was not found (run `git submodule update --init`)")
pl_component(GL_PROC_ADDR PL_HAVE_OPENGL "OpenGL is disabled")

if(PL_HAVE_OPENGL)
    pl_add_sources(opengl context.c formats.c loader_gl.c loader_egl.c gpu.c gpu_tex.c gpu_pass.c swapchain.c utils.c)
    set(pl_glad_loader)
    if(PL_HAVE_GL_PROC_ADDR)
        set(pl_glad_loader --loader)
        list(APPEND PL_TESTS_LIST opengl_surfaceless)
        if(CMAKE_DL_LIBS)
            pl_link(${CMAKE_DL_LIBS})
        endif()
    endif()

    # Reuse the extension list from the meson build
    set(pl_gl_meson "${PL_SRC}/opengl/meson.build")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pl_gl_meson}")
    file(STRINGS "${pl_gl_meson}" pl_gl_ext REGEX "^[ \t]*'E?GL_[A-Za-z0-9_]+'")
    list(TRANSFORM pl_gl_ext REPLACE "^[ \t]*'([A-Za-z0-9_]+)'.*$" "\\1")
    list(JOIN pl_gl_ext "," pl_gl_ext)

    set(pl_glad_dir "${PL_GEN}/glad_include")
    add_custom_command(
        OUTPUT "${pl_glad_dir}/include/glad/gl.h" "${pl_glad_dir}/include/glad/egl.h"
        COMMAND ${PL_RUN_TOOL} -m glad "--out-path=${pl_glad_dir}"
            --reproducible --merge --api=gl:core,gles2,egl "--extensions=${pl_gl_ext}"
            c --header-only --mx ${pl_glad_loader}
        DEPENDS "${pl_gl_meson}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_tool.py"
        COMMENT "Generating the OpenGL loader"
        VERBATIM)
    list(APPEND PL_SOURCES "${pl_glad_dir}/include/glad/gl.h" "${pl_glad_dir}/include/glad/egl.h")
    list(APPEND PL_INCLUDES "${pl_glad_dir}/include")
else()
    pl_add_sources(opengl stubs.c)
endif()

# ---------------------------------------------------------------------------
# Vulkan
# ---------------------------------------------------------------------------

pl_component(VULKAN pl_vk_headers "Vulkan 1.4 headers or vk.xml were not found (run `git submodule update --init`)")

set(pl_found OFF)
if(PL_HAVE_VULKAN AND NOT PL_VK_PROC_ADDR STREQUAL "OFF")
    find_library(PL_VULKAN_LIBRARY NAMES vulkan-1 vulkan HINTS ${pl_lib_hints} PATH_SUFFIXES ${pl_lib_suffixes})
    mark_as_advanced(PL_VULKAN_LIBRARY)
    if(PL_VULKAN_LIBRARY)
        set(pl_found ON)
    endif()
endif()
pl_component(VK_PROC_ADDR pl_found "the Vulkan loader library was not found")

if(PL_HAVE_VULKAN)
    pl_add_sources(vulkan command.c context.c formats.c gpu.c gpu_buf.c gpu_tex.c gpu_pass.c malloc.c swapchain.c utils.c)
    add_custom_command(
        OUTPUT "${PL_GEN}/vulkan/utils_gen.c"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${PL_GEN}/vulkan"
        COMMAND ${PL_RUN_TOOL} "${PL_SRC}/vulkan/utils_gen.py" "${CMAKE_INSTALL_FULL_DATADIR}"
            "${pl_vk_registry}" "${PL_GEN}/vulkan/utils_gen.c"
        DEPENDS "${PL_SRC}/vulkan/utils_gen.py" "${PL_SRC}/vulkan/utils_gen.c.j2" "${pl_vk_registry}"
        COMMENT "Generating Vulkan helpers"
        VERBATIM)
    list(APPEND PL_SOURCES "${PL_GEN}/vulkan/utils_gen.c")
    if(PL_HAVE_VK_PROC_ADDR)
        pl_link("${PL_VULKAN_LIBRARY}")
        list(APPEND PL_TESTS_LIST vulkan)
    endif()
else()
    pl_add_sources(vulkan stubs.c)
endif()

# ---------------------------------------------------------------------------
# Other optional libraries
# ---------------------------------------------------------------------------

set(pl_found OFF)
if(NOT PL_LCMS STREQUAL "OFF")
    find_package(lcms2 CONFIG QUIET)
    if(TARGET lcms2::lcms2)
        pl_link(lcms2::lcms2)
        list(APPEND PL_EXPORT_FIND "lcms2 CONFIG")
        set(pl_found ON)
    else()
        pl_find_pkg(lcms "lcms2>=2.9")
        if(NOT TARGET pl_dep_lcms)
            pl_find_manual(lcms HEADER lcms2.h LIBS lcms2 lcms2_static)
        endif()
        if(TARGET pl_dep_lcms)
            pl_link_manual(lcms)
            set(pl_found ON)
        endif()
    endif()
endif()
pl_component(LCMS pl_found "lcms2 was not found")
if(PL_HAVE_LCMS)
    list(APPEND PL_TESTS_LIST icc)
endif()

set(pl_found ON)
pl_component(DOVI pl_found "")

set(pl_found OFF)
if(PL_HAVE_DOVI AND NOT PL_LIBDOVI STREQUAL "OFF")
    pl_find_pkg(dovi "dovi>=1.6.7")
    if(NOT TARGET pl_dep_dovi)
        pl_find_manual(dovi HEADER libdovi/rpu_parser.h LIBS dovi)
    endif()
    if(TARGET pl_dep_dovi)
        pl_link_manual(dovi)
        set(pl_found ON)
    endif()
endif()
pl_component(LIBDOVI pl_found "libdovi was not found")

set(pl_found OFF)
if(NOT PL_XXHASH STREQUAL "OFF")
    find_path(PL_XXHASH_INCLUDE_DIR xxhash.h)
    mark_as_advanced(PL_XXHASH_INCLUDE_DIR)
    if(PL_XXHASH_INCLUDE_DIR)
        list(APPEND PL_INCLUDES "${PL_XXHASH_INCLUDE_DIR}")
        set(pl_found ON)
    endif()
endif()
pl_component(XXHASH pl_found "xxhash.h was not found")

if(NOT (PL_HAVE_VULKAN OR PL_HAVE_OPENGL OR PL_HAVE_D3D11))
    message(WARNING "Building without any graphics API.")
endif()
if((PL_HAVE_VULKAN OR PL_HAVE_D3D11) AND NOT (PL_HAVE_SHADERC OR PL_HAVE_GLSLANG))
    message(WARNING "Building without a GLSL compiler (shaderc, glslang). Vulkan and D3D11 need one. "
                    "Install one or configure with -DPL_FETCH_DEPS=ON.")
endif()
