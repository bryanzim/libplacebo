# Building libplacebo with CMake

The CMake build supports MSVC (Visual Studio 2022 17.9 or newer), clang-cl,
and Clang or GCC with the GNU-style driver, for both x86 and x64. It needs
CMake 3.25 or newer and Python 3.8 or newer. Sources are compiled with the
latest C and C++ standards the selected compiler supports.

Fetch the bundled dependencies once:

```sh
git submodule update --init
```

## Visual Studio generator

```sh
cmake -S . -B build/msvc-x64  -A x64
cmake -S . -B build/msvc-x86  -A Win32
cmake -S . -B build/clang-x64 -A x64   -T ClangCL
cmake -S . -B build/clang-x86 -A Win32 -T ClangCL

cmake --build build/msvc-x64 --config Release --parallel
cmake --install build/msvc-x64 --config Release --prefix C:/libplacebo
```

If CMake picks a different generator by default, add
`-G "Visual Studio 18 2026"` or `-G "Visual Studio 17 2022"`. The Clang
builds need the "C++ Clang Compiler for Windows" and "MSBuild support for
LLVM (clang-cl) toolset" components of Visual Studio.

## Ninja

Run these from a Visual Studio developer prompt for the target architecture
("x64 Native Tools Command Prompt" or "x86 Native Tools Command Prompt"):

```sh
cmake -S . -B build/msvc  -G Ninja -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl
cmake -S . -B build/clang -G Ninja -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
cmake --build build/msvc
```

The GNU-style `clang` and `clang++` drivers work as well. On Linux, pass
`-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++`.

## All four variants at once

```sh
cmake -S . -B build/all -DPL_BUILD_ALL=ON
cmake --build build/all
```

This builds `pl-msvc-x86`, `pl-msvc-x64`, `pl-clang-x86`, and `pl-clang-x64`
under `build/all` and installs each one to `build/all/install/<compiler>-<arch>`.
Build a single variant with `cmake --build build/all --target pl-clang-x86`.

Options passed to the outer build apply to every variant. Additional options:

- `PL_BUILD_ALL_CONFIG`: configuration to build (default `RelWithDebInfo`).
- `PL_PREFIX_PATH_X86`, `PL_PREFIX_PATH_X64`: where to look for prebuilt
  dependencies of each architecture.

## Options

| Option | Default | Meaning |
| --- | --- | --- |
| `BUILD_SHARED_LIBS` | `ON` | Build a DLL, or a static library when `OFF` |
| `PL_TESTS` | `OFF` | Build the tests; run them with `ctest --test-dir <dir> -C Release` |
| `PL_FETCH_DEPS` | `ON` on Windows | Download and build glslang and SPIRV-Cross if they are not installed |
| `PL_DEBUG_ABORT` | `OFF` | Abort on most runtime errors |
| `PL_INSTALL` | `ON` for top-level builds | Generate install rules |
| `PL_PYTHON` | auto-detected | Path to the Python interpreter |
| `PL_VULKAN_REGISTRY` | auto-detected | Path to `vk.xml` when the bundled headers are absent |

Each optional feature accepts `AUTO` (default), `ON`, or `OFF`:
`PL_VULKAN`, `PL_VK_PROC_ADDR`, `PL_OPENGL`, `PL_GL_PROC_ADDR`, `PL_D3D11`,
`PL_GLSLANG`, `PL_SHADERC`, `PL_LCMS`, `PL_DOVI`, `PL_LIBDOVI`, `PL_XXHASH`.

```sh
cmake -S . -B build -DPL_VULKAN=OFF -DPL_D3D11=ON -DPL_TESTS=ON
```

## Dependencies

Installed dependencies are found through `CMAKE_PREFIX_PATH`, a vcpkg
toolchain, `VULKAN_SDK`, or pkg-config (outside MSVC). When glslang or
SPIRV-Cross is missing on Windows, pinned versions are downloaded and linked
statically into libplacebo. To build offline, point
`FETCHCONTENT_SOURCE_DIR_GLSLANG` and `FETCHCONTENT_SOURCE_DIR_SPIRV_CROSS`
at local checkouts.

## Using libplacebo from CMake

From an installed copy:

```cmake
find_package(libplacebo CONFIG REQUIRED)
target_link_libraries(app PRIVATE libplacebo::libplacebo)
```

Or as a subdirectory:

```cmake
set(PL_FETCH_DEPS ON)
add_subdirectory(libplacebo)
target_link_libraries(app PRIVATE libplacebo::libplacebo)
```

The demos, benchmarks, fuzzers, and the libav and dav1d tests are only
available through the meson build.
