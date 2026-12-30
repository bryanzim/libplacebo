// The few constants from <winuser.h> and <winver.h> used by libplacebo.rc.
// Those headers pull in <vadefs.h>, which rc.exe cannot parse when the
// Visual Studio ClangCL toolset puts Clang's include directory first.
#define VS_VERSION_INFO                     1
#define VS_FFI_FILEFLAGSMASK                0x0000003FL
#define VOS__WINDOWS32                      0x00000004L
#define VFT_DLL                             0x00000002L
#define VFT2_UNKNOWN                        0x00000000L
#define CREATEPROCESS_MANIFEST_RESOURCE_ID  1
#define RT_MANIFEST                         24
