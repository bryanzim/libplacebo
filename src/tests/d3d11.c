#include "d3d11/gpu.h"

#include "gpu_tests.h"

#include <libplacebo/d3d11.h>
#include <libplacebo/renderer.h>

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#include <stdlib.h>
#include <string.h>

static const struct pl_color_space linear_csp = {
    .primaries = PL_COLOR_PRIM_BT_709,
    .transfer = PL_COLOR_TRC_LINEAR,
};

static struct pl_frame rgba8_frame(pl_tex tex)
{
    return (struct pl_frame){
        .num_planes = 1,
        .planes[0] =
            {
                .texture = tex,
                .components = 4,
                .component_mapping = {0, 1, 2, 3},
            },
        .repr = pl_color_repr_rgb,
        .color = linear_csp,
        .crop = {0, 0, tex->params.w, tex->params.h},
    };
}

static void d3d11_render_once(pl_gpu gpu, bool check_pixels)
{
    enum
    {
        W = 16,
        H = 16
    };
    uint8_t src[H][W][4];
    uint8_t out[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            src[y][x][0] = src[y][x][1] = src[y][x][2] = 0x5A;
            src[y][x][3] = 255;
        }
    }

    pl_fmt fmt = pl_find_named_fmt(gpu, "rgba8");
    REQUIRE(fmt);
    pl_tex img =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .sampleable = true, .initial_data = src, ));
    pl_tex fbo =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .renderable = true, .host_readable = true, ));
    REQUIRE(img && fbo);

    pl_renderer rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);
    struct pl_frame image = rgba8_frame(img);
    struct pl_frame target = rgba8_frame(fbo);
    struct pl_render_params params = pl_render_default_params;
    params.dither_params = NULL;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    if (check_pixels)
    {
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        REQUIRE_MEMEQ(src, out, sizeof(src));
    }

    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &img);
    pl_tex_destroy(gpu, &fbo);
}

static void d3d11_basic_render(pl_gpu gpu)
{
    d3d11_render_once(gpu, true);
}

static ID3D11Texture2D *create_tex2d(ID3D11Device *dev, DXGI_FORMAT format, int w, int h, UINT bind, const void *pixels,
                                     UINT pitch, bool required)
{
    D3D11_TEXTURE2D_DESC desc = {
        .Width = (UINT)w,
        .Height = (UINT)h,
        .MipLevels = 1,
        .ArraySize = 1,
        .Format = format,
        .SampleDesc = {.Count = 1},
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = bind,
    };
    D3D11_SUBRESOURCE_DATA init = {
        .pSysMem = pixels,
        .SysMemPitch = pitch,
    };
    ID3D11Texture2D *tex = NULL;
    HRESULT hr = ID3D11Device_CreateTexture2D(dev, &desc, pixels ? &init : NULL, &tex);
    if (required)
    {
        REQUIRE(SUCCEEDED(hr));
    }
    else if (FAILED(hr))
    {
        return NULL;
    }
    return tex;
}

static void d3d11_wrap_tests(pl_d3d11 d3d11)
{
    enum
    {
        W = 8,
        H = 8
    };
    uint8_t src[H][W][4];
    uint8_t out[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            src[y][x][0] = (uint8_t)(x * 16);
            src[y][x][1] = (uint8_t)(y * 16);
            src[y][x][2] = 0x40;
            src[y][x][3] = 255;
        }
    }

    ID3D11Texture2D *native = create_tex2d(d3d11->device, DXGI_FORMAT_R8G8B8A8_UNORM, W, H,
                                           D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, src, W * 4, true);
    pl_tex wrapped = pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)native, ));
    REQUIRE(wrapped);
    REQUIRE_CMP(wrapped->params.w, ==, W, "d");
    REQUIRE_CMP(wrapped->params.h, ==, H, "d");

    pl_fmt fmt = pl_find_named_fmt(d3d11->gpu, "rgba8");
    REQUIRE(fmt);
    pl_tex fbo = pl_tex_create(
        d3d11->gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .renderable = true, .host_readable = true, ));
    REQUIRE(fbo);

    pl_renderer rr = pl_renderer_create(d3d11->gpu->log, d3d11->gpu);
    REQUIRE(rr);
    struct pl_frame image = rgba8_frame(wrapped);
    struct pl_frame target = rgba8_frame(fbo);
    struct pl_render_params params = pl_render_default_params;
    params.dither_params = NULL;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(d3d11->gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_MEMEQ(src, out, sizeof(src));

    pl_renderer_destroy(&rr);
    pl_tex_destroy(d3d11->gpu, &fbo);
    pl_tex_destroy(d3d11->gpu, &wrapped);
    SAFE_RELEASE(native);

    static const struct
    {
        DXGI_FORMAT resource;
        DXGI_FORMAT luma;
        DXGI_FORMAT chroma;
        const char *luma_name;
        const char *chroma_name;
    } video[] = {
        {DXGI_FORMAT_NV12, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8G8_UNORM, "r8", "rg8"},
        {DXGI_FORMAT_P010, DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R16G16_UNORM, "r16", "rg16"},
    };

    for (int i = 0; i < PL_ARRAY_SIZE(video); ++i)
    {
        ID3D11Texture2D *video_tex =
            create_tex2d(d3d11->device, video[i].resource, W, H, D3D11_BIND_SHADER_RESOURCE, NULL, 0, false);
        if (!video_tex)
        {
            continue;
        }

        pl_tex luma = pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)video_tex,
                                                                     .fmt = video[i].luma, .w = W, .h = H, ));
        pl_tex chroma =
            pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)video_tex, .fmt = video[i].chroma,
                                                           .w = W / 2, .h = H / 2, ));
        if (luma && chroma)
        {
            REQUIRE_CMP(luma->params.w, ==, W, "d");
            REQUIRE_CMP(luma->params.h, ==, H, "d");
            REQUIRE_CMP(chroma->params.w, ==, W / 2, "d");
            REQUIRE_CMP(chroma->params.h, ==, H / 2, "d");
            REQUIRE(strcmp(luma->params.format->name, video[i].luma_name) == 0);
            REQUIRE(strcmp(chroma->params.format->name, video[i].chroma_name) == 0);
        }

        pl_tex_destroy(d3d11->gpu, &luma);
        pl_tex_destroy(d3d11->gpu, &chroma);
        SAFE_RELEASE(video_tex);
    }

    D3D11_TEXTURE1D_DESC desc1d = {
        .Width = 8,
        .MipLevels = 1,
        .ArraySize = 1,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
    };
    ID3D11Texture1D *tex1d = NULL;
    if (SUCCEEDED(ID3D11Device_CreateTexture1D(d3d11->device, &desc1d, NULL, &tex1d)))
    {
        pl_tex wrapped1d = pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)tex1d, ));
        if (wrapped1d)
        {
            REQUIRE_CMP(wrapped1d->params.w, ==, 8, "d");
            REQUIRE(!wrapped1d->params.h);
        }
        pl_tex_destroy(d3d11->gpu, &wrapped1d);
        SAFE_RELEASE(tex1d);
    }

    D3D11_TEXTURE3D_DESC desc3d = {
        .Width = 4,
        .Height = 4,
        .Depth = 4,
        .MipLevels = 1,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
    };
    ID3D11Texture3D *tex3d = NULL;
    if (SUCCEEDED(ID3D11Device_CreateTexture3D(d3d11->device, &desc3d, NULL, &tex3d)))
    {
        pl_tex wrapped3d = pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)tex3d, ));
        if (wrapped3d)
        {
            REQUIRE_CMP(wrapped3d->params.w, ==, 4, "d");
            REQUIRE_CMP(wrapped3d->params.d, ==, 4, "d");
        }
        pl_tex_destroy(d3d11->gpu, &wrapped3d);
        SAFE_RELEASE(tex3d);
    }

    D3D11_TEXTURE2D_DESC mip = {
        .Width = 8,
        .Height = 8,
        .MipLevels = 2,
        .ArraySize = 1,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc = {.Count = 1},
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
    };
    ID3D11Texture2D *mip_tex = NULL;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(d3d11->device, &mip, NULL, &mip_tex)))
    {
        REQUIRE(!pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)mip_tex, )));
        SAFE_RELEASE(mip_tex);
    }

    D3D11_TEXTURE2D_DESC msaa = {
        .Width = 8,
        .Height = 8,
        .MipLevels = 1,
        .ArraySize = 1,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc = {.Count = 4},
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_RENDER_TARGET,
    };
    ID3D11Texture2D *msaa_tex = NULL;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(d3d11->device, &msaa, NULL, &msaa_tex)))
    {
        REQUIRE(!pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)msaa_tex, )));
        SAFE_RELEASE(msaa_tex);
    }

    D3D11_BUFFER_DESC buf_desc = {
        .ByteWidth = 64,
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
        .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS,
    };
    ID3D11Buffer *buf = NULL;
    if (SUCCEEDED(ID3D11Device_CreateBuffer(d3d11->device, &buf_desc, NULL, &buf)))
    {
        REQUIRE(!pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)buf, )));
        SAFE_RELEASE(buf);
    }

    D3D11_TEXTURE2D_DESC dynamic = {
        .Width = 8,
        .Height = 8,
        .MipLevels = 1,
        .ArraySize = 1,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc = {.Count = 1},
        .Usage = D3D11_USAGE_DYNAMIC,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
        .CPUAccessFlags = D3D11_CPU_ACCESS_WRITE,
    };
    ID3D11Texture2D *dynamic_tex = NULL;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(d3d11->device, &dynamic, NULL, &dynamic_tex)))
    {
        REQUIRE(!pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)dynamic_tex, )));
        SAFE_RELEASE(dynamic_tex);
    }

    D3D11_TEXTURE2D_DESC immutable = {
        .Width = 8,
        .Height = 8,
        .MipLevels = 1,
        .ArraySize = 1,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc = {.Count = 1},
        .Usage = D3D11_USAGE_IMMUTABLE,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
    };
    static const uint8_t immutable_px[8 * 8 * 4];
    D3D11_SUBRESOURCE_DATA immutable_init = {
        .pSysMem = immutable_px,
        .SysMemPitch = 8 * 4,
    };
    ID3D11Texture2D *immutable_tex = NULL;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(d3d11->device, &immutable, &immutable_init, &immutable_tex)))
    {
        REQUIRE(!pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)immutable_tex, )));
        SAFE_RELEASE(immutable_tex);
    }

    D3D11_TEXTURE2D_DESC staging = {
        .Width = 4,
        .Height = 4,
        .MipLevels = 1,
        .ArraySize = 1,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc = {.Count = 1},
        .Usage = D3D11_USAGE_STAGING,
        .CPUAccessFlags = D3D11_CPU_ACCESS_READ,
    };
    ID3D11Texture2D *staging_tex = NULL;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(d3d11->device, &staging, NULL, &staging_tex)))
    {
        REQUIRE(!pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)staging_tex, )));
        SAFE_RELEASE(staging_tex);
    }
}

static ID3D11DeviceContext *get_imm(ID3D11Device *dev)
{
    ID3D11DeviceContext *imm = NULL;
    ID3D11Device_GetImmediateContext(dev, &imm);
    REQUIRE(imm);
    return imm;
}

static void render_wrapped(pl_gpu gpu, pl_tex image, pl_tex target, void *out)
{
    pl_renderer rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);
    struct pl_frame src = rgba8_frame(image);
    struct pl_frame dst = rgba8_frame(target);
    struct pl_render_params params = pl_render_default_params;
    params.dither_params = NULL;
    REQUIRE(pl_render_image(rr, &src, &dst, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = target, .ptr = out, )));
    pl_renderer_destroy(&rr);
}

static void d3d11_wrap_rt_tests(pl_d3d11 d3d11)
{
    enum
    {
        W = 8,
        H = 8
    };
    uint8_t src[H][W][4];
    uint8_t out[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            src[y][x][0] = 0x20;
            src[y][x][1] = 0x80;
            src[y][x][2] = 0xC0;
            src[y][x][3] = 255;
        }
    }

    ID3D11Texture2D *native = create_tex2d(d3d11->device, DXGI_FORMAT_R8G8B8A8_UNORM, W, H,
                                           D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, NULL, 0, true);
    pl_tex wrapped = pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)native, ));
    REQUIRE(wrapped);
    REQUIRE(wrapped->params.renderable);
    REQUIRE(wrapped->params.sampleable);

    pl_fmt fmt = pl_find_named_fmt(d3d11->gpu, "rgba8");
    REQUIRE(fmt);
    pl_tex img = pl_tex_create(d3d11->gpu,
                               pl_tex_params(.w = W, .h = H, .format = fmt, .sampleable = true, .initial_data = src, ));
    pl_tex fbo = pl_tex_create(
        d3d11->gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .renderable = true, .host_readable = true, ));
    REQUIRE(img && fbo);

    pl_renderer rr = pl_renderer_create(d3d11->gpu->log, d3d11->gpu);
    REQUIRE(rr);
    struct pl_frame image = rgba8_frame(img);
    struct pl_frame target = rgba8_frame(wrapped);
    struct pl_render_params params = pl_render_default_params;
    params.dither_params = NULL;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    image = rgba8_frame(wrapped);
    target = rgba8_frame(fbo);
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(d3d11->gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_MEMEQ(src, out, sizeof(src));

    pl_renderer_destroy(&rr);
    pl_tex_destroy(d3d11->gpu, &fbo);
    pl_tex_destroy(d3d11->gpu, &img);
    pl_tex_destroy(d3d11->gpu, &wrapped);
    SAFE_RELEASE(native);
}

static void d3d11_video_render_tests(pl_d3d11 d3d11)
{
    enum
    {
        W = 8,
        H = 8
    };
    pl_fmt fmt = pl_find_named_fmt(d3d11->gpu, "rgba8");
    REQUIRE(fmt);
    pl_tex fbo = pl_tex_create(
        d3d11->gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .renderable = true, .host_readable = true, ));
    REQUIRE(fbo);
    ID3D11DeviceContext *imm = get_imm(d3d11->device);

    static const struct
    {
        DXGI_FORMAT resource;
        DXGI_FORMAT luma;
        DXGI_FORMAT chroma;
        int bytes;
        uint16_t y;
        uint16_t uv;
    } video[] = {
        {DXGI_FORMAT_NV12, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8G8_UNORM, 1, 128, 128},
        {DXGI_FORMAT_P010, DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R16G16_UNORM, 2, 128 << 8, 128 << 8},
    };

    for (int i = 0; i < PL_ARRAY_SIZE(video); ++i)
    {
        ID3D11Texture2D *video_tex =
            create_tex2d(d3d11->device, video[i].resource, W, H, D3D11_BIND_SHADER_RESOURCE, NULL, 0, false);
        if (!video_tex)
        {
            continue;
        }

        const int y_bytes = W * H * video[i].bytes;
        const int uv_bytes = W * (H / 2) * video[i].bytes;
        uint8_t *pixels = calloc(1, (size_t)(y_bytes + uv_bytes));
        REQUIRE(pixels);
        if (video[i].bytes == 1)
        {
            memset(pixels, (int)video[i].y, (size_t)y_bytes);
            memset(pixels + y_bytes, (int)video[i].uv, (size_t)uv_bytes);
        }
        else
        {
            uint16_t *p16 = (uint16_t *)pixels;
            for (int n = 0; n < W * H; ++n)
            {
                p16[n] = video[i].y;
            }
            for (int n = 0; n < W * (H / 2); ++n)
            {
                p16[W * H + n] = video[i].uv;
            }
        }
        ID3D11DeviceContext_UpdateSubresource(imm, (ID3D11Resource *)video_tex, 0, NULL, pixels,
                                              (UINT)(W * video[i].bytes), 0);
        free(pixels);

        pl_tex luma = pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)video_tex,
                                                                     .fmt = video[i].luma, .w = W, .h = H, ));
        pl_tex chroma =
            pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)video_tex, .fmt = video[i].chroma,
                                                           .w = W / 2, .h = H / 2, ));
        if (luma && chroma && luma->params.sampleable && chroma->params.sampleable)
        {
            pl_renderer rr = pl_renderer_create(d3d11->gpu->log, d3d11->gpu);
            REQUIRE(rr);
            struct pl_frame image = {
                .num_planes = 2,
                .planes[0] =
                    {
                        .texture = luma,
                        .components = 1,
                        .component_mapping = {0},
                    },
                .planes[1] =
                    {
                        .texture = chroma,
                        .components = 2,
                        .component_mapping = {1, 2},
                    },
                .repr =
                    {
                        .sys = PL_COLOR_SYSTEM_BT_709,
                        .levels = PL_COLOR_LEVELS_FULL,
                    },
                .color = linear_csp,
                .crop = {0, 0, W, H},
            };
            struct pl_frame target = rgba8_frame(fbo);
            struct pl_render_params params = pl_render_default_params;
            params.dither_params = NULL;
            REQUIRE(pl_render_image(rr, &image, &target, &params));
            uint8_t out[H][W][4];
            REQUIRE(pl_tex_download(d3d11->gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
            for (int y = 0; y < H; ++y)
            {
                for (int x = 0; x < W; ++x)
                {
                    REQUIRE_CMP(abs((int)out[y][x][0] - (int)out[y][x][1]), <=, 8, "d");
                    REQUIRE_CMP(abs((int)out[y][x][1] - (int)out[y][x][2]), <=, 8, "d");
                    REQUIRE_CMP(abs((int)out[y][x][0] - 128), <=, 16, "d");
                }
            }
            pl_renderer_destroy(&rr);
        }

        pl_tex_destroy(d3d11->gpu, &luma);
        pl_tex_destroy(d3d11->gpu, &chroma);
        SAFE_RELEASE(video_tex);
    }

    SAFE_RELEASE(imm);
    pl_tex_destroy(d3d11->gpu, &fbo);
}

static void d3d11_array_slice_tests(pl_d3d11 d3d11)
{
    enum
    {
        W = 8,
        H = 8
    };
    uint8_t red[H][W][4];
    uint8_t green[H][W][4];
    uint8_t out[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            red[y][x][0] = 255;
            red[y][x][1] = 0;
            red[y][x][2] = 0;
            red[y][x][3] = 255;
            green[y][x][0] = 0;
            green[y][x][1] = 255;
            green[y][x][2] = 0;
            green[y][x][3] = 255;
        }
    }

    D3D11_TEXTURE2D_DESC desc = {
        .Width = W,
        .Height = H,
        .MipLevels = 1,
        .ArraySize = 2,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc = {.Count = 1},
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
    };
    ID3D11Texture2D *native = NULL;
    HRESULT hr = ID3D11Device_CreateTexture2D(d3d11->device, &desc, NULL, &native);
    REQUIRE(SUCCEEDED(hr));

    ID3D11DeviceContext *imm = get_imm(d3d11->device);
    ID3D11DeviceContext_UpdateSubresource(imm, (ID3D11Resource *)native, 0, NULL, red, W * 4, 0);
    ID3D11DeviceContext_UpdateSubresource(imm, (ID3D11Resource *)native, 1, NULL, green, W * 4, 0);
    SAFE_RELEASE(imm);

    pl_fmt fmt = pl_find_named_fmt(d3d11->gpu, "rgba8");
    REQUIRE(fmt);
    pl_tex fbo = pl_tex_create(
        d3d11->gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .renderable = true, .host_readable = true, ));
    REQUIRE(fbo);

    for (int slice = 0; slice < 2; ++slice)
    {
        pl_tex wrapped =
            pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)native, .array_slice = slice, ));
        REQUIRE(wrapped);
        render_wrapped(d3d11->gpu, wrapped, fbo, out);
        REQUIRE_MEMEQ(slice ? green : red, out, sizeof(out));
        pl_tex_destroy(d3d11->gpu, &wrapped);
    }
    REQUIRE(!pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)native, .array_slice = 2, )));
    REQUIRE(!pl_d3d11_wrap(d3d11->gpu, pl_d3d11_wrap_params(.tex = (ID3D11Resource *)native, .array_slice = -1, )));

    pl_tex_destroy(d3d11->gpu, &fbo);
    SAFE_RELEASE(native);
}

static void run_swapchain_frames(pl_d3d11 d3d11, pl_swapchain sw)
{
    enum
    {
        W = 16,
        H = 16
    };
    uint8_t src[H][W][4];
    memset(src, 0x3C, sizeof(src));
    pl_fmt fmt = pl_find_named_fmt(d3d11->gpu, "rgba8");
    REQUIRE(fmt);
    pl_tex img = pl_tex_create(d3d11->gpu,
                               pl_tex_params(.w = W, .h = H, .format = fmt, .sampleable = true, .initial_data = src, ));
    REQUIRE(img);
    pl_renderer rr = pl_renderer_create(d3d11->gpu->log, d3d11->gpu);
    REQUIRE(rr);

    for (int i = 0; i < 3; ++i)
    {
        struct pl_swapchain_frame frame;
        REQUIRE(pl_swapchain_start_frame(sw, &frame));
        struct pl_frame target;
        pl_frame_from_swapchain(&target, &frame);
        struct pl_frame image = rgba8_frame(img);
        REQUIRE(pl_render_image(rr, &image, &target, NULL));
        REQUIRE(pl_swapchain_submit_frame(sw));
        pl_swapchain_swap_buffers(sw);
    }

    pl_renderer_destroy(&rr);
    pl_tex_destroy(d3d11->gpu, &img);
}

static HWND create_test_window(void)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc = {
        .lpfnWndProc = DefWindowProcA,
        .hInstance = inst,
        .lpszClassName = "pl_d3d11_test",
    };
    RegisterClassA(&wc);
    return CreateWindowA(wc.lpszClassName, "pl_d3d11_test", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 64, 64,
                         NULL, NULL, inst, NULL);
}

static void d3d11_hwnd_swapchain_tests(pl_d3d11 d3d11)
{
    HWND hwnd = create_test_window();
    if (!hwnd)
    {
        printf("D3D11 HWND unavailable, skipping window swapchain tests\n");
        return;
    }

    pl_swapchain sw =
        pl_d3d11_create_swapchain(d3d11, pl_d3d11_swapchain_params(.window = hwnd, .width = 64, .height = 64, ));
    if (sw)
    {
        run_swapchain_frames(d3d11, sw);
        pl_swapchain_destroy(&sw);
    }
    else
    {
        printf("D3D11 HWND swapchain unavailable, skipping\n");
    }

    sw = pl_d3d11_create_swapchain(
        d3d11, pl_d3d11_swapchain_params(.window = hwnd, .width = 64, .height = 64, .blit = true, ));
    if (sw)
    {
        run_swapchain_frames(d3d11, sw);
        pl_swapchain_destroy(&sw);
    }
    else
    {
        printf("D3D11 blit swapchain unavailable, skipping\n");
    }

    sw = pl_d3d11_create_swapchain(d3d11, pl_d3d11_swapchain_params(.window = hwnd, ));
    if (sw)
    {
        run_swapchain_frames(d3d11, sw);
        pl_swapchain_destroy(&sw);
    }

    DestroyWindow(hwnd);
}

static void d3d11_swapchain_hint_tests(pl_d3d11 d3d11)
{
    pl_swapchain sw = pl_d3d11_create_swapchain(
        d3d11, pl_d3d11_swapchain_params(.width = 64, .height = 64, .color_bits = 10, .alpha_bits = 2, ));
    if (!sw)
    {
        printf("D3D11 hinted swapchain unavailable, skipping\n");
        return;
    }

    run_swapchain_frames(d3d11, sw);
    pl_swapchain_destroy(&sw);

    sw = pl_d3d11_create_swapchain(d3d11,
                                   pl_d3d11_swapchain_params(.width = 64, .height = 64, .disable_10bit_sdr = true, ));
    if (sw)
    {
        run_swapchain_frames(d3d11, sw);
        pl_swapchain_destroy(&sw);
    }
}

static void d3d11_latency_tests(pl_log log)
{
    pl_d3d11 d3d11 = pl_d3d11_create(log, pl_d3d11_params(.debug = true, .max_frame_latency = 2, ));
    REQUIRE(d3d11);
    pl_swapchain sw = pl_d3d11_create_swapchain(d3d11, pl_d3d11_swapchain_params(.width = 64, .height = 64, ));
    if (sw)
    {
        REQUIRE_CMP(pl_swapchain_latency(sw), ==, 2, "d");
        pl_swapchain_destroy(&sw);
    }
    pl_d3d11_destroy(&d3d11);
}

static void d3d11_import_device_tests(pl_log log)
{
    HMODULE d3d11_mod = LoadLibraryW(L"d3d11.dll");
    if (!d3d11_mod)
    {
        printf("d3d11.dll unavailable, skipping import test\n");
        return;
    }

    PFN_D3D11_CREATE_DEVICE create_device =
        (PFN_D3D11_CREATE_DEVICE)(uintptr_t)GetProcAddress(d3d11_mod, "D3D11CreateDevice");
    if (!create_device)
    {
        printf("D3D11CreateDevice unavailable, skipping import test\n");
        return;
    }

    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *imm = NULL;
    HRESULT hr = create_device(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &imm);
    if (FAILED(hr))
    {
        hr = create_device(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &imm);
    }
    if (FAILED(hr))
    {
        printf("D3D11CreateDevice failed, skipping import test\n");
        return;
    }

    SAFE_RELEASE(imm);
    pl_d3d11 d3d11 = pl_d3d11_create(log, pl_d3d11_params(.device = dev, ));
    REQUIRE(d3d11);
    REQUIRE(d3d11->device == dev);
    d3d11_basic_render(d3d11->gpu);
    pl_d3d11_destroy(&d3d11);
    SAFE_RELEASE(dev);
}

static void d3d11_swapchain_tests(pl_d3d11 d3d11)
{
    pl_swapchain sw = pl_d3d11_create_swapchain(d3d11, pl_d3d11_swapchain_params(.width = 64, .height = 64, ));
    if (!sw)
    {
        printf("D3D11 composition swapchain unavailable, skipping\n");
        return;
    }

    int w = 64, h = 64;
    REQUIRE(pl_swapchain_resize(sw, &w, &h));
    REQUIRE_CMP(pl_swapchain_latency(sw), >=, 0, "d");
    pl_swapchain_colorspace_hint(sw, &pl_color_space_srgb);
    pl_swapchain_colorspace_hint(sw, NULL);
    IDXGISwapChain *native = pl_d3d11_swapchain_unwrap(sw);
    REQUIRE(native);
    pl_swapchain wrapped_sw = pl_d3d11_create_swapchain(d3d11, pl_d3d11_swapchain_params(.swapchain = native, ));
    REQUIRE(wrapped_sw);
    run_swapchain_frames(d3d11, wrapped_sw);
    SAFE_RELEASE(native);

    enum
    {
        W = 16,
        H = 16
    };
    uint8_t src[H][W][4];
    memset(src, 0x3C, sizeof(src));
    pl_fmt fmt = pl_find_named_fmt(d3d11->gpu, "rgba8");
    REQUIRE(fmt);
    pl_tex img = pl_tex_create(d3d11->gpu,
                               pl_tex_params(.w = W, .h = H, .format = fmt, .sampleable = true, .initial_data = src, ));
    REQUIRE(img);
    pl_renderer rr = pl_renderer_create(d3d11->gpu->log, d3d11->gpu);
    REQUIRE(rr);

    for (int i = 0; i < 4; ++i)
    {
        struct pl_swapchain_frame frame;
        REQUIRE(pl_swapchain_start_frame(sw, &frame));
        struct pl_frame target;
        pl_frame_from_swapchain(&target, &frame);
        struct pl_frame image = rgba8_frame(img);
        REQUIRE(pl_render_image(rr, &image, &target, NULL));
        REQUIRE(pl_swapchain_submit_frame(sw));
        pl_swapchain_swap_buffers(sw);

        if (i == 1)
        {
            w = 32;
            h = 32;
            REQUIRE(pl_swapchain_resize(sw, &w, &h));
        }
    }

    pl_renderer_destroy(&rr);
    pl_tex_destroy(d3d11->gpu, &img);
    pl_swapchain_destroy(&wrapped_sw);
    pl_swapchain_destroy(&sw);
}

static void d3d11_compile_tests(pl_d3d11 d3d11)
{
    pl_gpu gpu = d3d11->gpu;
    pl_cache cache = pl_cache_create(&pl_cache_default_params);
    REQUIRE(cache);
    pl_gpu_set_cache(gpu, cache);

    pl_d3d11_background_compile(gpu, 2);
    pl_d3d11_discover_passes(gpu, true);
    const uint64_t deferred_before = pl_d3d11_deferred_passes(gpu);
    d3d11_render_once(gpu, false);
    const uint64_t deferred_after = pl_d3d11_deferred_passes(gpu);
    REQUIRE_CMP(deferred_after, >=, deferred_before, PRIu64);
    pl_d3d11_discover_passes(gpu, false);

    for (int i = 0; (i < 500) && (pl_d3d11_pending_compiles(gpu) > 0); ++i)
    {
        Sleep(10);
    }
    REQUIRE_CMP(pl_d3d11_pending_compiles(gpu), ==, 0, "d");

    pl_d3d11_compile_in_place(gpu, true);
    d3d11_basic_render(gpu);
    REQUIRE(!pl_gpu_is_failed(gpu));

    pl_d3d11_background_compile(gpu, 0);
    pl_gpu_set_cache(gpu, NULL);
    pl_cache_destroy(&cache);
}

static void d3d11_backend_tests(pl_d3d11 d3d11)
{
    printf("d3d11 backend tests\n");
    REQUIRE(pl_d3d11_get(d3d11->gpu) == d3d11);
    d3d11_wrap_tests(d3d11);
    d3d11_wrap_rt_tests(d3d11);
    d3d11_video_render_tests(d3d11);
    d3d11_array_slice_tests(d3d11);
    d3d11_swapchain_tests(d3d11);
    d3d11_hwnd_swapchain_tests(d3d11);
    d3d11_swapchain_hint_tests(d3d11);
    d3d11_compile_tests(d3d11);
}

int main()
{
    pl_log log = pl_test_logger();
    IDXGIFactory1 *factory = NULL;
    IDXGIAdapter1 *adapter1 = NULL;
    HRESULT hr;
    bool tested_backend = false;

    HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
    if (!dxgi)
    {
        return SKIP;
    }

    __typeof__(&CreateDXGIFactory1) pCreateDXGIFactory1 =
        (__typeof__(&CreateDXGIFactory1))(uintptr_t)GetProcAddress(dxgi, "CreateDXGIFactory1");
    if (!pCreateDXGIFactory1)
    {
        return SKIP;
    }

    hr = pCreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
    if (FAILED(hr))
    {
        printf("Failed to create DXGI factory\n");
        return SKIP;
    }

    // Test all attached devices
    for (int i = 0;; ++i)
    {
        hr = IDXGIFactory1_EnumAdapters1(factory, i, &adapter1);
        if (hr == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }
        if (FAILED(hr))
        {
            printf("Failed to enumerate adapters\n");
            return SKIP;
        }

        DXGI_ADAPTER_DESC1 desc;
        hr = IDXGIAdapter1_GetDesc1(adapter1, &desc);
        if (FAILED(hr))
        {
            printf("Failed to enumerate adapters\n");
            return SKIP;
        }
        SAFE_RELEASE(adapter1);

        const struct pl_d3d11_t *d3d11 =
            pl_d3d11_create(log, pl_d3d11_params(.debug = true, .adapter_luid = desc.AdapterLuid, ));
        REQUIRE(d3d11);

        gpu_shader_tests(d3d11->gpu);
        if (!tested_backend)
        {
            d3d11_backend_tests(d3d11);
            tested_backend = true;
        }

        pl_d3d11_destroy(&d3d11);
    }

    SAFE_RELEASE(factory);

    pl_d3d11 warp = pl_d3d11_create(log, pl_d3d11_params(.debug = true, .force_software = true, ));
    REQUIRE(warp);
    REQUIRE(warp->software);
    d3d11_basic_render(warp->gpu);
    pl_d3d11_destroy(&warp);

    pl_d3d11 no_compute = pl_d3d11_create(log, pl_d3d11_params(.debug = true, .no_compute = true, ));
    REQUIRE(no_compute);
    d3d11_basic_render(no_compute->gpu);
    pl_d3d11_destroy(&no_compute);

    d3d11_latency_tests(log);
    d3d11_import_device_tests(log);

    pl_d3d11 defaults = pl_d3d11_create(log, NULL);
    REQUIRE(defaults);
    REQUIRE(pl_d3d11_default_params.allow_software);
    d3d11_basic_render(defaults->gpu);

    IDXGIDevice *dxgi_dev = NULL;
    IDXGIAdapter *adapter = NULL;
    if (SUCCEEDED(ID3D11Device_QueryInterface(defaults->device, &IID_IDXGIDevice, (void **)&dxgi_dev)))
    {
        if (SUCCEEDED(IDXGIDevice_GetAdapter(dxgi_dev, &adapter)))
        {
            pl_d3d11 from_adapter = pl_d3d11_create(log, pl_d3d11_params(.debug = true, .adapter = adapter, ));
            REQUIRE(from_adapter);
            d3d11_basic_render(from_adapter->gpu);
            pl_d3d11_destroy(&from_adapter);
            SAFE_RELEASE(adapter);
        }
        SAFE_RELEASE(dxgi_dev);
    }
    pl_d3d11_destroy(&defaults);

    pl_d3d11 software = pl_d3d11_create(log, pl_d3d11_params(.debug = true, .allow_software = true, ));
    REQUIRE(software);
    d3d11_basic_render(software->gpu);
    pl_d3d11_destroy(&software);

    pl_d3d11 fl11 = pl_d3d11_create(log, pl_d3d11_params(.debug = true, .min_feature_level = D3D_FEATURE_LEVEL_11_0,
                                                         .max_feature_level = D3D_FEATURE_LEVEL_11_0, ));
    if (fl11)
    {
        d3d11_basic_render(fl11->gpu);
        pl_d3d11_destroy(&fl11);
    }
}
