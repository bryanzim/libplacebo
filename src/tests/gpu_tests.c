
#include "gpu_tests.h"

#include "shaders.h"
#include "dispatch.h"

#include <libplacebo/renderer.h>
#include <libplacebo/shaders/colorspace.h>
#include <libplacebo/shaders/custom.h>
#include <libplacebo/shaders/lut.h>
#include <libplacebo/shaders/motion.h>
#include <libplacebo/shaders/sampling.h>
#include <libplacebo/utils/frame_queue.h>
#include <libplacebo/utils/upload.h>
#ifdef PL_HAVE_LCMS
#include <libplacebo/shaders/icc.h>
#endif

// #define PRINT_OUTPUT

void pl_buffer_tests(pl_gpu gpu)
{
    const size_t buf_size = 1024;
    if (buf_size > gpu->limits.max_buf_size)
    {
        return;
    }
    printf("pl_buffer_tests:\n");

    uint8_t *test_src = malloc(buf_size * 2);
    uint8_t *test_dst = test_src + buf_size;
    assert(test_src && test_dst);
    memset(test_dst, 0, buf_size);
    for (int i = 0; i < buf_size; ++i)
    {
        test_src[i] = RANDOM_U8;
    }

    pl_buf buf = NULL, tbuf = NULL;

    printf("- test buffer static creation and readback\n");
    buf = pl_buf_create(gpu, pl_buf_params(.size = buf_size, .host_readable = true, .initial_data = test_src, ));

    REQUIRE(buf);
    REQUIRE(pl_buf_read(gpu, buf, 0, test_dst, buf_size));
    REQUIRE_MEMEQ(test_src, test_dst, buf_size);
    pl_buf_destroy(gpu, &buf);

    printf("- test buffer empty creation, update and readback\n");
    memset(test_dst, 0, buf_size);
    buf = pl_buf_create(gpu, pl_buf_params(.size = buf_size, .host_writable = true, .host_readable = true, ));

    REQUIRE(buf);
    pl_buf_write(gpu, buf, 0, test_src, buf_size);
    REQUIRE(pl_buf_read(gpu, buf, 0, test_dst, buf_size));
    REQUIRE_MEMEQ(test_src, test_dst, buf_size);
    pl_buf_destroy(gpu, &buf);

    printf("- test buffer-buffer copy and readback\n");
    memset(test_dst, 0, buf_size);
    buf = pl_buf_create(gpu, pl_buf_params(.size = buf_size, .initial_data = test_src, ));

    tbuf = pl_buf_create(gpu, pl_buf_params(.size = buf_size, .host_readable = true, ));

    REQUIRE(buf && tbuf);
    pl_buf_copy(gpu, tbuf, 0, buf, 0, buf_size);
    REQUIRE(pl_buf_read(gpu, tbuf, 0, test_dst, buf_size));
    REQUIRE_MEMEQ(test_src, test_dst, buf_size);
    pl_buf_destroy(gpu, &buf);
    pl_buf_destroy(gpu, &tbuf);

    if (buf_size <= gpu->limits.max_mapped_size)
    {
        printf("- test host mapped buffer readback\n");
        buf = pl_buf_create(gpu, pl_buf_params(.size = buf_size, .host_mapped = true, .initial_data = test_src, ));

        REQUIRE(buf);
        REQUIRE(!pl_buf_poll(gpu, buf, 0));
        REQUIRE_MEMEQ(test_src, buf->data, buf_size);
        pl_buf_destroy(gpu, &buf);
    }

    // `compute_queues` check is to exclude dummy GPUs here
    if ((buf_size <= gpu->limits.max_ssbo_size) && gpu->limits.compute_queues)
    {
        printf("- test endian swapping\n");
        buf = pl_buf_create(gpu, pl_buf_params(.size = buf_size, .storable = true, .initial_data = test_src, ));

        tbuf = pl_buf_create(gpu, pl_buf_params(.size = buf_size, .storable = true, .host_readable = true, ));

        REQUIRE(buf && tbuf);
        REQUIRE(pl_buf_copy_swap(gpu, &(struct pl_buf_copy_swap_params){
                                          .src = buf,
                                          .dst = tbuf,
                                          .size = buf_size,
                                          .wordsize = 2,
                                      }));
        REQUIRE(pl_buf_read(gpu, tbuf, 0, test_dst, buf_size));
        for (int i = 0; i < buf_size / 2; ++i)
        {
            REQUIRE_CMP(test_src[2 * i + 0], ==, test_dst[2 * i + 1], PRIu8);
            REQUIRE_CMP(test_src[2 * i + 1], ==, test_dst[2 * i + 0], PRIu8);
        }
        // test endian swap in-place
        REQUIRE(pl_buf_copy_swap(gpu, &(struct pl_buf_copy_swap_params){
                                          .src = tbuf,
                                          .dst = tbuf,
                                          .size = buf_size,
                                          .wordsize = 4,
                                      }));
        REQUIRE(pl_buf_read(gpu, tbuf, 0, test_dst, buf_size));
        for (int i = 0; i < buf_size / 4; ++i)
        {
            REQUIRE_CMP(test_src[4 * i + 0], ==, test_dst[4 * i + 2], PRIu8);
            REQUIRE_CMP(test_src[4 * i + 1], ==, test_dst[4 * i + 3], PRIu8);
            REQUIRE_CMP(test_src[4 * i + 2], ==, test_dst[4 * i + 0], PRIu8);
            REQUIRE_CMP(test_src[4 * i + 3], ==, test_dst[4 * i + 1], PRIu8);
        }
        pl_buf_destroy(gpu, &buf);
        pl_buf_destroy(gpu, &tbuf);
    }

    printf("- test buffer recreate\n");
    buf = NULL;
    REQUIRE(
        pl_buf_recreate(gpu, &buf, pl_buf_params(.size = buf_size, .host_writable = true, .host_readable = true, )));
    REQUIRE(buf);
    pl_buf_write(gpu, buf, 0, test_src, buf_size);
    REQUIRE(pl_buf_read(gpu, buf, 0, test_dst, buf_size));
    REQUIRE_MEMEQ(test_src, test_dst, buf_size);
    pl_buf kept = buf;
    REQUIRE(
        pl_buf_recreate(gpu, &buf, pl_buf_params(.size = buf_size, .host_writable = true, .host_readable = true, )));
    REQUIRE(buf == kept);
    REQUIRE(pl_buf_recreate(gpu, &buf,
                            pl_buf_params(.size = buf_size * 2, .host_writable = true, .host_readable = true, )));
    REQUIRE(buf);
    REQUIRE_CMP(buf->params.size, >=, buf_size * 2, "zu");
    pl_buf_destroy(gpu, &buf);

    free(test_src);
}

static void test_cb(void *priv)
{
    bool *flag = priv;
    *flag = true;
}

static void pl_test_roundtrip(pl_gpu gpu, pl_tex tex[2], uint8_t *src, uint8_t *dst)
{
    if (!tex[0] || !tex[1])
    {
        printf("failed creating test textures... skipping this test\n");
        return;
    }

    int texels = tex[0]->params.w;
    texels *= tex[0]->params.h ? tex[0]->params.h : 1;
    texels *= tex[0]->params.d ? tex[0]->params.d : 1;

    pl_fmt fmt = tex[0]->params.format;
    size_t bytes = texels * fmt->texel_size;
    memset(src, 0, bytes);
    memset(dst, 0, bytes);

    for (int i = 0; i < texels; ++i)
    {
        uint8_t *data = &src[i * fmt->texel_size];
        if (fmt->type == PL_FMT_FLOAT)
        {
            for (int n = 0; n < fmt->num_components; ++n)
            {
                switch (fmt->component_depth[n])
                {
                case 16:
                    *(uint16_t *)data = RANDOM_F16;
                    data += 2;
                    break;
                case 32:
                    *(float *)data = RANDOM_F32;
                    data += 4;
                    break;
                case 64:
                    *(double *)data = RANDOM_F64;
                    data += 8;
                    break;
                }
            }
        }
        else
        {
            for (int n = 0; n < fmt->texel_size; ++n)
            {
                data[n] = RANDOM_U8;
            }
        }
    }

    pl_timer ul, dl;
    ul = pl_timer_create(gpu);
    dl = pl_timer_create(gpu);

    bool ran_ul = false, ran_dl = false;

    REQUIRE(pl_tex_upload(gpu, &(struct pl_tex_transfer_params){
                                   .tex = tex[0],
                                   .ptr = src,
                                   .timer = ul,
                                   .callback = gpu->limits.callbacks ? test_cb : NULL,
                                   .priv = &ran_ul,
                               }));

    // Test blitting, if possible for this format
    pl_tex dst_tex = tex[0];
    if (tex[0]->params.blit_src && tex[1]->params.blit_dst)
    {
        pl_tex_clear_ex(gpu, tex[1], (union pl_clear_color){0}); // for testing
        pl_tex_blit(gpu, &(struct pl_tex_blit_params){
                             .src = tex[0],
                             .dst = tex[1],
                         });
        dst_tex = tex[1];
    }

    REQUIRE(pl_tex_download(gpu, &(struct pl_tex_transfer_params){
                                     .tex = dst_tex,
                                     .ptr = dst,
                                     .timer = dl,
                                     .callback = gpu->limits.callbacks ? test_cb : NULL,
                                     .priv = &ran_dl,
                                 }));

    pl_gpu_finish(gpu);
    if (gpu->limits.callbacks)
    {
        REQUIRE(ran_ul && ran_dl);
    }

    if (fmt->emulated && (fmt->type == PL_FMT_FLOAT))
    {
        // TODO: can't memcmp here because bits might be lost due to the
        // emulated 16/32 bit upload paths, figure out a better way to
        // generate data and verify the roundtrip!
    }
    else
    {
        REQUIRE_MEMEQ(src, dst, bytes);
    }

    // Test flipped blits. Flipped in every dimension.
    pl_rect3d rc = {0, 0, 0, tex[0]->params.w, tex[0]->params.h, tex[0]->params.d};
    pl_rect3d flipped = {rc.x1, rc.y1, rc.z1, rc.x0, rc.y0, rc.z0};
    for (int i = 0; (dst_tex == tex[1]) && (i < 2); ++i)
    {
        pl_tex_clear_ex(gpu, tex[1], (union pl_clear_color){0});
        pl_tex_blit(gpu, &(struct pl_tex_blit_params){
                             .src = tex[0],
                             .dst = tex[1],
                             .src_rc = i ? flipped : rc,
                             .dst_rc = i ? rc : flipped,
                         });

        REQUIRE(pl_tex_download(gpu, &(struct pl_tex_transfer_params){
                                         .tex = tex[1],
                                         .ptr = dst,
                                     }));

        // Such a blit may convert the values. SNORM has two encodings of -1.0,
        // and denormal floats may get flushed to zero
        if ((fmt->type == PL_FMT_SNORM) || (fmt->type == PL_FMT_FLOAT))
        {
            continue;
        }

        for (int n = 0; n < texels; ++n)
        {
            REQUIRE_MEMEQ(&src[n * fmt->texel_size], &dst[(texels - 1 - n) * fmt->texel_size], fmt->texel_size);
        }
    }

    // Exercise timer queries
    (void)pl_timer_query(gpu, ul);
    (void)pl_timer_query(gpu, dl);

    pl_timer_destroy(gpu, &ul);
    pl_timer_destroy(gpu, &dl);
}

void pl_texture_tests(pl_gpu gpu)
{
    const size_t max_size = 16 * 16 * 16 * 4 * sizeof(double);
    uint8_t *test_src = malloc(max_size * 2);
    uint8_t *test_dst = test_src + max_size;
    printf("pl_texture_tests:\n");

    for (int f = 0; f < gpu->num_formats; ++f)
    {
        pl_fmt fmt = gpu->formats[f];
        if (fmt->opaque || !(fmt->caps & PL_FMT_CAP_HOST_READABLE))
        {
            continue;
        }

        printf("- testing texture roundtrip for format %s\n", fmt->name);
        assert(fmt->texel_size <= 4 * sizeof(double));

        struct pl_tex_params ref_params = {
            .format = fmt,
            .blit_src = (fmt->caps & PL_FMT_CAP_BLITTABLE),
            .blit_dst = (fmt->caps & PL_FMT_CAP_BLITTABLE),
            .host_writable = true,
            .host_readable = true,
            .debug_tag = PL_DEBUG_TAG,
        };

        pl_tex tex[2];

        if (gpu->limits.max_tex_1d_dim >= 16)
        {
            struct pl_tex_params params = ref_params;
            params.w = 16;
            if (!gpu->limits.blittable_1d_3d)
            {
                params.blit_src = params.blit_dst = false;
            }
            for (int i = 0; i < PL_ARRAY_SIZE(tex); ++i)
            {
                tex[i] = pl_tex_create(gpu, &params);
            }
            pl_test_roundtrip(gpu, tex, test_src, test_dst);
            for (int i = 0; i < PL_ARRAY_SIZE(tex); ++i)
            {
                pl_tex_destroy(gpu, &tex[i]);
            }
        }

        if (gpu->limits.max_tex_2d_dim >= 16)
        {
            struct pl_tex_params params = ref_params;
            params.w = params.h = 16;
            for (int i = 0; i < PL_ARRAY_SIZE(tex); ++i)
            {
                tex[i] = pl_tex_create(gpu, &params);
            }
            pl_test_roundtrip(gpu, tex, test_src, test_dst);
            for (int i = 0; i < PL_ARRAY_SIZE(tex); ++i)
            {
                pl_tex_destroy(gpu, &tex[i]);
            }
        }

        if (gpu->limits.max_tex_3d_dim >= 16)
        {
            struct pl_tex_params params = ref_params;
            params.w = params.h = params.d = 16;
            if (!gpu->limits.blittable_1d_3d)
            {
                params.blit_src = params.blit_dst = false;
            }
            for (int i = 0; i < PL_ARRAY_SIZE(tex); ++i)
            {
                tex[i] = pl_tex_create(gpu, &params);
            }
            pl_test_roundtrip(gpu, tex, test_src, test_dst);
            for (int i = 0; i < PL_ARRAY_SIZE(tex); ++i)
            {
                pl_tex_destroy(gpu, &tex[i]);
            }
        }
    }

    pl_fmt rgba8 = pl_find_named_fmt(gpu, "rgba8");
    if (rgba8)
    {
        printf("- testing format helpers\n");
        REQUIRE(pl_fmt_is_ordered(rgba8));
        REQUIRE(pl_fmt_is_float(rgba8));
        REQUIRE(!pl_fmt_has_modifier(rgba8, 1));
        if (rgba8->fourcc)
        {
            REQUIRE(pl_find_fourcc(gpu, rgba8->fourcc) == rgba8);
        }
        REQUIRE(!pl_find_fourcc(gpu, 0));

        printf("- testing texture recreate, invalidate and poll\n");
        pl_tex tex = NULL;
        REQUIRE(pl_tex_recreate(gpu, &tex,
                                pl_tex_params(.w = 8, .h = 8, .format = rgba8, .sampleable = true,
                                              .host_writable = true, .host_readable = true, )));
        REQUIRE(tex);
        pl_tex kept = tex;
        REQUIRE(pl_tex_recreate(gpu, &tex,
                                pl_tex_params(.w = 8, .h = 8, .format = rgba8, .sampleable = true,
                                              .host_writable = true, .host_readable = true, )));
        REQUIRE(tex == kept);
        REQUIRE(pl_tex_recreate(gpu, &tex,
                                pl_tex_params(.w = 16, .h = 16, .format = rgba8, .sampleable = true,
                                              .host_writable = true, .host_readable = true, )));
        REQUIRE(tex);
        REQUIRE_CMP(tex->params.w, ==, 16, "d");
        uint8_t pixels[16 * 16 * 4];
        memset(pixels, 0x5A, sizeof(pixels));
        REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = tex, .ptr = pixels, )));
        pl_tex_invalidate(gpu, tex);
        REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = tex, .ptr = pixels, )));
        uint8_t out[16 * 16 * 4];
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = tex, .ptr = out, )));
        REQUIRE_MEMEQ(pixels, out, sizeof(pixels));
        pl_gpu_finish(gpu);
        REQUIRE(!pl_tex_poll(gpu, tex, 0));

        uint8_t full[16 * 16 * 4];
        uint8_t sub[4 * 4 * 4];
        memset(full, 0x11, sizeof(full));
        memset(sub, 0x77, sizeof(sub));
        REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = tex, .ptr = full, )));
        REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = tex, .ptr = sub, .rc = {2, 2, 0, 6, 6, 1}, )));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = tex, .ptr = full, )));
        REQUIRE_MEMEQ(full + ((2 * 16 + 2) * 4), sub, 4);
        REQUIRE_CMP(full[0], ==, 0x11, PRIu8);
        pl_tex_destroy(gpu, &tex);
    }

    pl_fmt uint_fmt = pl_find_fmt(gpu, PL_FMT_UINT, 1, 8, 8, PL_FMT_CAP_BLITTABLE | PL_FMT_CAP_HOST_READABLE);
    if (uint_fmt)
    {
        pl_tex uint_tex = pl_tex_create(gpu, pl_tex_params(.w = 4, .h = 4, .format = uint_fmt, .blit_dst = true,
                                                           .host_readable = true, .host_writable = true, ));
        if (uint_tex)
        {
            pl_tex_clear_ex(gpu, uint_tex, (union pl_clear_color){.u = {7, 0, 0, 0}});
            uint8_t uint_out[4 * 4] = {0};
            REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = uint_tex, .ptr = uint_out, )));
            REQUIRE_CMP(uint_out[0], ==, 7, PRIu8);
            pl_tex_destroy(gpu, &uint_tex);
        }
    }

    if (rgba8 && gpu->limits.buf_transfer)
    {
        uint8_t buf_px[8 * 8 * 4];
        uint8_t buf_out[8 * 8 * 4];
        memset(buf_px, 0x2C, sizeof(buf_px));
        pl_buf xfer_buf = pl_buf_create(gpu, pl_buf_params(.size = sizeof(buf_px), .host_writable = true,
                                                           .host_readable = true, .initial_data = buf_px, ));
        pl_tex buf_tex = pl_tex_create(
            gpu, pl_tex_params(.w = 8, .h = 8, .format = rgba8, .host_writable = true, .host_readable = true, ));
        REQUIRE(xfer_buf && buf_tex);
        REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = buf_tex, .buf = xfer_buf, )));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = buf_tex, .ptr = buf_out, )));
        REQUIRE_MEMEQ(buf_px, buf_out, sizeof(buf_px));
        memset(buf_out, 0, sizeof(buf_out));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = buf_tex, .buf = xfer_buf, )));
        REQUIRE(pl_buf_read(gpu, xfer_buf, 0, buf_out, sizeof(buf_out)));
        REQUIRE_MEMEQ(buf_px, buf_out, sizeof(buf_px));
        pl_tex_destroy(gpu, &buf_tex);
        pl_buf_destroy(gpu, &xfer_buf);
    }

    if (rgba8)
    {
        struct pl_var from_fmt = pl_var_from_fmt(rgba8, "fmt");
        REQUIRE_CMP(from_fmt.type, ==, PL_VAR_FLOAT, "d");
        REQUIRE_CMP(from_fmt.dim_v, ==, 4, "d");
        REQUIRE_CMP(pl_desc_namespace(gpu, PL_DESC_SAMPLED_TEX), >=, 0, "d");
        REQUIRE_CMP(pl_desc_namespace(gpu, PL_DESC_BUF_UNIFORM), <, PL_DESC_TYPE_COUNT, "d");
    }

    free(test_src);
}

static void pl_planar_tests(pl_gpu gpu)
{
    pl_fmt fmt = pl_find_named_fmt(gpu, "g8_b8_r8_420");
    if (!fmt)
    {
        return;
    }
    printf("pl_planar_tests:\n");
    REQUIRE_CMP(fmt->num_planes, ==, 3, "d");

    enum
    {
        width = 64,
        height = 32
    };
    pl_tex tex = pl_tex_create(
        gpu, pl_tex_params(.w = width, .h = height, .format = fmt, .blit_dst = true, .host_readable = true, ));
    if (!tex)
    {
        return;
    }
    for (int i = 0; i < fmt->num_planes; ++i)
    {
        REQUIRE(tex->planes[i]);
    }

    pl_tex plane = tex->planes[1];
    uint8_t data[(width * height) >> 2];
    REQUIRE_CMP(plane->params.w * plane->params.h, ==, PL_ARRAY_SIZE(data), "d");

    pl_tex_clear(gpu, plane, (float[]){(float)0x80 / 0xFF, 0.0, 0.0, 1.0});
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = plane, .ptr = data, )));

    uint8_t ref[PL_ARRAY_SIZE(data)];
    memset(ref, 0x80, sizeof(ref));
    REQUIRE_MEMEQ(data, ref, PL_ARRAY_SIZE(data));

    pl_tex_destroy(gpu, &tex);
}

static void pl_shader_tests(pl_gpu gpu)
{
    if (gpu->glsl.version < 410)
    {
        return;
    }
    printf("pl_shader_tests:\n");

    const char *vert_shader = "#version 410                               \n"
                              "layout(location=0) in vec2 vertex_pos;     \n"
                              "layout(location=1) in vec3 vertex_color;   \n"
                              "layout(location=0) out vec3 frag_color;    \n"
                              "void main() {                              \n"
                              "    gl_Position = vec4(vertex_pos, 0, 1);  \n"
                              "    frag_color = vertex_color;             \n"
                              "}";

    const char *frag_shader = "#version 410                               \n"
                              "layout(location=0) in vec3 frag_color;     \n"
                              "layout(location=0) out vec4 out_color;     \n"
                              "void main() {                              \n"
                              "    out_color = vec4(frag_color, 1.0);     \n"
                              "}";

    pl_fmt fbo_fmt;
    enum pl_fmt_caps caps = PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_BLITTABLE | PL_FMT_CAP_LINEAR;

    fbo_fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 4, 16, 32, caps);
    if (!fbo_fmt)
    {
        return;
    }

#define FBO_W 16
#define FBO_H 16

    pl_tex fbo;
    fbo = pl_tex_create(gpu, &(struct pl_tex_params){
                                 .format = fbo_fmt,
                                 .w = FBO_W,
                                 .h = FBO_H,
                                 .renderable = true,
                                 .storable = !!(fbo_fmt->caps & PL_FMT_CAP_STORABLE),
                                 .host_readable = true,
                                 .blit_dst = true,
                             });
    REQUIRE(fbo);

    pl_tex_clear_ex(gpu, fbo, (union pl_clear_color){0});

    pl_fmt vert_fmt;
    vert_fmt = pl_find_vertex_fmt(gpu, PL_FMT_FLOAT, 3);
    REQUIRE(vert_fmt);

    static const struct vertex
    {
        float pos[2];
        float color[3];
    } vertices[] = {
        {{-1.0, -1.0}, {0, 0, 0}},
        {{1.0, -1.0}, {1, 0, 0}},
        {{-1.0, 1.0}, {0, 1, 0}},
        {{1.0, 1.0}, {1, 1, 0}},
    };

    pl_pass pass;
    pass = pl_pass_create(
        gpu, &(struct pl_pass_params){
                 .type = PL_PASS_RASTER,
                 .target_format = fbo_fmt,
                 .vertex_shader = vert_shader,
                 .glsl_shader = frag_shader,

                 .vertex_type = PL_PRIM_TRIANGLE_STRIP,
                 .vertex_stride = sizeof(struct vertex),
                 .num_vertex_attribs = 2,
                 .vertex_attribs = (struct pl_vertex_attrib[]){{
                                                                   .name = "vertex_pos",
                                                                   .fmt = pl_find_vertex_fmt(gpu, PL_FMT_FLOAT, 2),
                                                                   .location = 0,
                                                                   .offset = offsetof(struct vertex, pos),
                                                               },
                                                               {
                                                                   .name = "vertex_color",
                                                                   .fmt = pl_find_vertex_fmt(gpu, PL_FMT_FLOAT, 3),
                                                                   .location = 1,
                                                                   .offset = offsetof(struct vertex, color),
                                                               }},
             });
    REQUIRE(pass);
    if (pass->params.cached_program || pass->params.cached_program_len)
    {
        // Ensure both are set if either one is set
        REQUIRE(pass->params.cached_program);
        REQUIRE(pass->params.cached_program_len);
    }

    pl_timer timer = pl_timer_create(gpu);
    pl_pass_run(gpu, &(struct pl_pass_run_params){
                         .pass = pass,
                         .target = fbo,
                         .vertex_count = PL_ARRAY_SIZE(vertices),
                         .vertex_data = vertices,
                         .timer = timer,
                     });

    // Wait until this pass is complete and report the timer result
    pl_gpu_finish(gpu);
    printf("timer query result: %" PRIu64 "\n", pl_timer_query(gpu, timer));
    pl_timer_destroy(gpu, &timer);

    static float test_data[FBO_H * FBO_W * 4] = {0};

    // Test against the known pattern of `src`, only useful for roundtrip tests
#define TEST_FBO_PATTERN(eps, fmt, ...)                                \
    do                                                                 \
    {                                                                  \
        printf("- testing pattern of " fmt "\n", __VA_ARGS__);         \
        REQUIRE(pl_tex_download(gpu, &(struct pl_tex_transfer_params){ \
                                         .tex = fbo,                   \
                                         .ptr = test_data,             \
                                     }));                              \
                                                                       \
        for (int y = 0; y < FBO_H; y++)                                \
        {                                                              \
            for (int x = 0; x < FBO_W; x++)                            \
            {                                                          \
                float *color = &test_data[(y * FBO_W + x) * 4];        \
                REQUIRE_FEQ(color[0], (x + 0.5) / FBO_W, eps);         \
                REQUIRE_FEQ(color[1], (y + 0.5) / FBO_H, eps);         \
                REQUIRE_FEQ(color[2], 0.0, eps);                       \
                REQUIRE_FEQ(color[3], 1.0, eps);                       \
            }                                                          \
        }                                                              \
    } while (0)

    TEST_FBO_PATTERN(1e-6, "%s", "initial rendering");

    if (sizeof(vertices) <= gpu->limits.max_vbo_size)
    {
        // Test the use of an explicit vertex buffer
        pl_buf vert = pl_buf_create(gpu, &(struct pl_buf_params){
                                             .size = sizeof(vertices),
                                             .initial_data = vertices,
                                             .drawable = true,
                                         });

        REQUIRE(vert);
        pl_pass_run(gpu, &(struct pl_pass_run_params){
                             .pass = pass,
                             .target = fbo,
                             .vertex_count = sizeof(vertices) / sizeof(struct vertex),
                             .vertex_buf = vert,
                             .buf_offset = 0,
                         });

        pl_buf_destroy(gpu, &vert);
        TEST_FBO_PATTERN(1e-6, "%s", "using vertex buffer");
    }

    // Test the use of index buffers
    static const uint16_t indices[] = {3, 2, 1, 0};
    pl_pass_run(gpu, &(struct pl_pass_run_params){
                         .pass = pass,
                         .target = fbo,
                         .vertex_count = PL_ARRAY_SIZE(indices),
                         .vertex_data = vertices,
                         .index_data = indices,
                     });

    pl_pass_destroy(gpu, &pass);
    TEST_FBO_PATTERN(1e-6, "%s", "using indexed rendering");

    // Test the use of pl_dispatch
    pl_dispatch dp = pl_dispatch_create(gpu->log, gpu);
    pl_shader sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_custom(sh, &(struct pl_custom_shader){
                                     .body = "color = vec4(col, 1.0);",
                                     .input = PL_SHADER_SIG_NONE,
                                     .output = PL_SHADER_SIG_COLOR,
                                 }));

    REQUIRE(pl_dispatch_vertex(
        dp, &(struct pl_dispatch_vertex_params){
                .shader = &sh,
                .target = fbo,
                .vertex_stride = sizeof(struct vertex),
                .vertex_position_idx = 0,
                .num_vertex_attribs = 2,
                .vertex_attribs = (struct pl_vertex_attrib[]){{
                                                                  .name = "pos",
                                                                  .fmt = pl_find_vertex_fmt(gpu, PL_FMT_FLOAT, 2),
                                                                  .offset = offsetof(struct vertex, pos),
                                                              },
                                                              {
                                                                  .name = "col",
                                                                  .fmt = pl_find_vertex_fmt(gpu, PL_FMT_FLOAT, 3),
                                                                  .offset = offsetof(struct vertex, color),
                                                              }},

                .vertex_type = PL_PRIM_TRIANGLE_STRIP,
                .vertex_coords = PL_COORDS_NORMALIZED,
                .vertex_count = PL_ARRAY_SIZE(vertices),
                .vertex_data = vertices,
            }));

    TEST_FBO_PATTERN(1e-6, "%s", "using custom vertices");

    static float src_data[FBO_H * FBO_W * 4] = {0};
    memcpy(src_data, test_data, sizeof(src_data));

    pl_tex src;
    src = pl_tex_create(gpu, &(struct pl_tex_params){
                                 .format = fbo_fmt,
                                 .w = FBO_W,
                                 .h = FBO_H,
                                 .storable = fbo->params.storable,
                                 .sampleable = true,
                                 .initial_data = src_data,
                             });

    if (fbo->params.storable)
    {
        // Test 1x1 blit, to make sure the scaling code runs
        REQUIRE(pl_tex_blit_compute(gpu, &(struct pl_tex_blit_params){
                                             .src = src,
                                             .dst = fbo,
                                             .src_rc = {0, 0, 0, 1, 1, 1},
                                             .dst_rc = {0, 0, 0, FBO_W, FBO_H, 1},
                                             .sample_mode = PL_TEX_SAMPLE_NEAREST,
                                         }));

        // Test non-resizing blit, which uses the efficient imageLoad path
        REQUIRE(pl_tex_blit_compute(gpu, &(struct pl_tex_blit_params){
                                             .src = src,
                                             .dst = fbo,
                                             .src_rc = {0, 0, 0, FBO_W, FBO_H, 1},
                                             .dst_rc = {0, 0, 0, FBO_W, FBO_H, 1},
                                             .sample_mode = PL_TEX_SAMPLE_NEAREST,
                                         }));

        TEST_FBO_PATTERN(1e-6, "%s", "pl_tex_blit_compute");
    }

    // Test encoding/decoding of all gamma functions, color spaces, etc.
    for (enum pl_color_transfer trc = 0; trc < PL_COLOR_TRC_COUNT; ++trc)
    {
        struct pl_color_space test_csp = {
            .transfer = trc,
            .hdr.min_luma = PL_COLOR_HDR_BLACK,
        };
        sh = pl_dispatch_begin(dp);
        pl_shader_sample_nearest(sh, pl_sample_src(.tex = src));
        pl_shader_delinearize(sh, &test_csp);
        pl_shader_linearize(sh, &test_csp);
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));

        float epsilon = pl_color_transfer_is_hdr(trc) ? 1e-4 : 1e-6;
        TEST_FBO_PATTERN(epsilon, "transfer function: %s", pl_color_transfer_name(trc));
    }

    // Test scRGB. Mostly to make sure we output correct scale and out-of-gamut values.
    // BT.2020 LINEAR to scRGB with Display P3 display primaries.
    {
        static const float bt2020_in[][4] = {
            {1.0f, 1.0f, 1.0f, 1.0f}, // white
            {1.0f, 0.0f, 0.0f, 1.0f}, // red
            {0.0f, 1.0f, 0.0f, 1.0f}, // green
            {0.0f, 0.0f, 1.0f, 1.0f}, // blue
            {0.5f, 0.5f, 0.5f, 1.0f}, // grays
            {0.01f, 0.01f, 0.01f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
        };

        static const float clip_ref[][3] = {
            {2.5375f, 2.5375f, 2.5375f},
            {4.2135f, -0.3160f, -0.0461f},
            {-1.4911f, 2.8747f, -0.2552f},
            {-0.1849f, -0.0212f, 2.8388f},
        };

        static const float sat_ref[][3] = {
            {2.5375f, 2.5375f, 2.5375f},
            {3.1083f, -0.1067f, -0.0464f},
            {-0.5708f, 2.6442f, -0.1995f},
            {0.0000f, 0.0000f, 2.7834f},
        };

        const int N = PL_ARRAY_SIZE(bt2020_in);

        pl_tex bt2020_tex = pl_tex_create(gpu, &(struct pl_tex_params){
                                                   .format = fbo_fmt,
                                                   .w = N,
                                                   .h = 1,
                                                   .sampleable = true,
                                                   .initial_data = bt2020_in,
                                               });
        REQUIRE(bt2020_tex);

        pl_tex ref_fbo = pl_tex_create(gpu, &(struct pl_tex_params){
                                                .format = fbo_fmt,
                                                .w = N,
                                                .h = 1,
                                                .renderable = true,
                                                .storable = !!(fbo_fmt->caps & PL_FMT_CAP_STORABLE),
                                                .host_readable = true,
                                            });
        REQUIRE(ref_fbo);

        for (int g = 0; g < pl_num_gamut_map_functions; ++g)
        {
            const float (*ref)[3] = NULL;
            if (pl_gamut_map_functions[g] == &pl_gamut_map_clip)
            {
                ref = clip_ref;
            }
            else
            {
                if (pl_gamut_map_functions[g] == &pl_gamut_map_saturation)
                {
                    ref = sat_ref;
                }
            }

            pl_shader_obj gmap_state = NULL;
            sh = pl_dispatch_begin(dp);
            pl_shader_sample_nearest(sh, pl_sample_src(.tex = bt2020_tex));
            pl_shader_color_map(sh,
                                &(struct pl_color_map_params){
                                    .gamut_mapping = pl_gamut_map_functions[g],
                                },
                                (struct pl_color_space){
                                    .primaries = PL_COLOR_PRIM_BT_2020,
                                    .transfer = PL_COLOR_TRC_LINEAR,
                                },
                                (struct pl_color_space){
                                    .primaries = PL_COLOR_PRIM_BT_709,
                                    .transfer = PL_COLOR_TRC_SCRGB,
                                    .hdr.prim = *pl_raw_primaries_get(PL_COLOR_PRIM_DISPLAY_P3),
                                },
                                &gmap_state, false);
            REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = ref_fbo, )));
            pl_shader_obj_destroy(&gmap_state);

            static float p3_out[PL_ARRAY_SIZE(bt2020_in) * 4];
            REQUIRE(pl_tex_download(gpu, &(struct pl_tex_transfer_params){
                                             .tex = ref_fbo,
                                             .ptr = p3_out,
                                         }));

            for (int i = 0; i < N; ++i)
            {
                const float *c = &p3_out[i * 4], *in = bt2020_in[i];
                if (ref && (i < PL_ARRAY_SIZE(clip_ref)))
                {
                    REQUIRE_FEQ(c[0], ref[i][0], 1e-4f);
                    REQUIRE_FEQ(c[1], ref[i][1], 1e-4f);
                    REQUIRE_FEQ(c[2], ref[i][2], 1e-4f);
                }

                // Grays stay neutral and scale like white in every mapping
                if ((in[0] == in[1]) && (in[1] == in[2]))
                {
                    REQUIRE_FEQ(c[0], c[1], 1e-4f);
                    REQUIRE_FEQ(c[1], c[2], 1e-4f);
                    REQUIRE_FEQ(c[1], in[1] * p3_out[1], 2e-3f);
                }
            }
        }

        pl_tex_destroy(gpu, &bt2020_tex);
        pl_tex_destroy(gpu, &ref_fbo);
    }

    for (enum pl_color_system sys = 0; sys < PL_COLOR_SYSTEM_COUNT; ++sys)
    {
        if (sys == PL_COLOR_SYSTEM_DOLBYVISION)
        {
            continue; // requires metadata
        }
        sh = pl_dispatch_begin(dp);
        pl_shader_sample_nearest(sh, pl_sample_src(.tex = src));
        pl_shader_encode_color(sh, &(struct pl_color_repr){.sys = sys});
        pl_shader_decode_color_ex(sh, pl_color_decode_args(.repr = &(struct pl_color_repr){.sys = sys}, ));
        REQUIRE(pl_dispatch_finish(dp, &(struct pl_dispatch_params){
                                           .shader = &sh,
                                           .target = fbo,
                                       }));

        float epsilon;
        switch (sys)
        {
        case PL_COLOR_SYSTEM_BT_2020_C:
        case PL_COLOR_SYSTEM_XYZ: epsilon = 1e-5; break;

        case PL_COLOR_SYSTEM_BT_2100_HLG:
            // R and B near black come out of the square root segment of HLG,
            // which turns the float rounding of the decode into up to 5e-4
            epsilon = 1e-3;
            break;

        case PL_COLOR_SYSTEM_BT_2100_PQ:
            // Float evaluation of the ST 2084 curves loses up to 0.1 of signal
            // near black, where R and B are small differences of large L, M
            // and S and the curve is steepest
            continue;

        default: epsilon = 1e-6; break;
        }

        TEST_FBO_PATTERN(epsilon, "color system: %s", pl_color_system_name(sys));
    }

    // XYZ roundtrip through explicit (non-default) primaries
    sh = pl_dispatch_begin(dp);
    pl_shader_sample_nearest(sh, pl_sample_src(.tex = src));
    pl_shader_encode_color_ex(sh, pl_color_encode_args(.repr = &(struct pl_color_repr){.sys = PL_COLOR_SYSTEM_XYZ},
                                                       .primaries = PL_COLOR_PRIM_BT_2020, ));
    pl_shader_decode_color_ex(sh, pl_color_decode_args(.repr = &(struct pl_color_repr){.sys = PL_COLOR_SYSTEM_XYZ},
                                                       .primaries = PL_COLOR_PRIM_BT_2020, ));
    REQUIRE(pl_dispatch_finish(dp, &(struct pl_dispatch_params){
                                       .shader = &sh,
                                       .target = fbo,
                                   }));
    TEST_FBO_PATTERN(1e-5, "%s", "color system: XYZ (BT.2020 primaries)");

    // Repeat this a few times to test the caching
    pl_cache cache = pl_cache_create(pl_cache_params(.log = gpu->log));
    pl_gpu_set_cache(gpu, cache);
    for (int i = 0; i < 10; ++i)
    {
        if (i == 5)
        {
            printf("Recreating pl_dispatch to test the caching\n");
            size_t size = pl_dispatch_save(dp, NULL);
            REQUIRE(size);
            uint8_t *cache_data = malloc(size);
            REQUIRE(cache_data);
            REQUIRE_CMP(pl_dispatch_save(dp, cache_data), ==, size, "zu");

            pl_dispatch_destroy(&dp);
            dp = pl_dispatch_create(gpu->log, gpu);
            pl_dispatch_load(dp, cache_data);

            // Test to make sure the pass regenerates the same cache
            uint64_t hash = pl_str_hash((pl_str){cache_data, size});
            REQUIRE_CMP(pl_dispatch_save(dp, NULL), ==, size, "zu");
            REQUIRE_CMP(pl_dispatch_save(dp, cache_data), ==, size, "zu");
            REQUIRE_CMP(pl_str_hash((pl_str){cache_data, size}), ==, hash, PRIu64);
            free(cache_data);
        }

        sh = pl_dispatch_begin(dp);

        // For testing, force the use of CS if possible
        if (gpu->glsl.compute)
        {
            sh->type = SH_COMPUTE;
            sh->group_size[0] = 8;
            sh->group_size[1] = 8;
        }

        pl_shader_deband(sh, pl_sample_src(.tex = src), pl_deband_params(.iterations = 0, .grain = 0.0, ));

        REQUIRE(pl_dispatch_finish(dp, &(struct pl_dispatch_params){
                                           .shader = &sh,
                                           .target = fbo,
                                       }));
        TEST_FBO_PATTERN(1e-6, "deband iter %d", i);
    }

    pl_gpu_set_cache(gpu, NULL);
    pl_cache_destroy(&cache);

    // Test peak detection and readback if possible
    sh = pl_dispatch_begin(dp);
    pl_shader_sample_nearest(sh, pl_sample_src(.tex = src));

    pl_shader_obj peak_state = NULL;
    struct pl_color_space csp_gamma22 = {.transfer = PL_COLOR_TRC_GAMMA22};
    struct pl_peak_detect_params peak_params = {.minimum_peak = 0.01};
    if (pl_shader_detect_peak(sh, csp_gamma22, &peak_state, &peak_params))
    {
        REQUIRE(pl_dispatch_compute(dp, &(struct pl_dispatch_compute_params){
                                            .shader = &sh,
                                            .width = fbo->params.w,
                                            .height = fbo->params.h,
                                        }));

        struct pl_hdr_metadata hdr;
        REQUIRE(pl_get_detected_hdr_metadata(peak_state, &hdr));

        float real_peak = 0, real_avg = 0;
        for (int y = 0; y < FBO_H; ++y)
        {
            for (int x = 0; x < FBO_W; ++x)
            {
                float *color = &src_data[(y * FBO_W + x) * 4];
                float luma = 0.212639f * powf(color[0], 2.2f) + 0.715169f * powf(color[1], 2.2f) +
                             0.072192f * powf(color[2], 2.2f);
                luma = pl_hdr_rescale(PL_HDR_NORM, PL_HDR_PQ, luma);
                real_peak = PL_MAX(real_peak, luma);
                real_avg += luma;
            }
        }
        real_avg = real_avg / (FBO_W * FBO_H);
        REQUIRE_FEQ(hdr.max_pq_y, real_peak, 1e-4);
        REQUIRE_FEQ(hdr.avg_pq_y, real_avg, 1e-3);
    }

    pl_dispatch_abort(dp, &sh);
    pl_shader_obj_destroy(&peak_state);

    // Test film grain synthesis
    pl_shader_obj grain = NULL;
    struct pl_film_grain_params grain_params = {
        .tex = src,
        .components = 3,
        .component_mapping = {0, 1, 2},
        .repr =
            &(struct pl_color_repr){
                .sys = PL_COLOR_SYSTEM_BT_709,
                .levels = PL_COLOR_LEVELS_LIMITED,
                .bits = {.color_depth = 10, .sample_depth = 10},
            },
    };

    for (int i = 0; i < 2; ++i)
    {
        grain_params.data.type = PL_FILM_GRAIN_AV1;
        grain_params.data.params.av1 = av1_grain_data;
        grain_params.data.params.av1.overlap = !!i;
        grain_params.data.seed = rand();

        sh = pl_dispatch_begin(dp);
        pl_shader_film_grain(sh, &grain, &grain_params);
        REQUIRE(pl_dispatch_finish(dp, &(struct pl_dispatch_params){
                                           .shader = &sh,
                                           .target = fbo,
                                       }));
    }

    if (gpu->glsl.compute)
    {
        grain_params.data.type = PL_FILM_GRAIN_H274;
        grain_params.data.params.h274 = h274_grain_data;
        grain_params.data.seed = rand();

        sh = pl_dispatch_begin(dp);
        pl_shader_film_grain(sh, &grain, &grain_params);
        REQUIRE(pl_dispatch_finish(dp, &(struct pl_dispatch_params){
                                           .shader = &sh,
                                           .target = fbo,
                                       }));
    }
    pl_shader_obj_destroy(&grain);

    // Test custom shaders
    struct pl_custom_shader custom = {
        .prelude = "#extension GL_ARB_texture_gather : enable  \n"
                   "#define INVERT invert                      \n",

        .header = "vec3 invert(vec3 color)            \n"
                  "{                                  \n"
                  "    return vec3(1.0) - color;      \n"
                  "}                                  \n",

        .body = "color = vec4(gl_FragCoord.xy, 0.0, 1.0);   \n"
                "color.rgb = INVERT(color.rgb) + offset;    \n",

        .input = PL_SHADER_SIG_NONE,
        .output = PL_SHADER_SIG_COLOR,

        .num_variables = 1,
        .variables =
            &(struct pl_shader_var){
                .var = pl_var_float("offset"),
                .data = &(float){0.1},
            },
    };

    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_custom(sh, &custom));
    REQUIRE(pl_dispatch_finish(dp, &(struct pl_dispatch_params){
                                       .shader = &sh,
                                       .target = fbo,
                                   }));

    // Test dolbyvision
    struct pl_color_repr repr = {
        .sys = PL_COLOR_SYSTEM_DOLBYVISION,
        .dovi = &dovi_meta,
    };

    sh = pl_dispatch_begin(dp);
    pl_shader_sample_direct(sh, pl_sample_src(.tex = src));
    pl_shader_decode_color_ex(sh, pl_color_decode_args(.repr = &repr));
    REQUIRE(pl_dispatch_finish(dp, &(struct pl_dispatch_params){
                                       .shader = &sh,
                                       .target = fbo,
                                   }));

    // Test deinterlacing
    sh = pl_dispatch_begin(dp);
    pl_shader_deinterlace(sh,
                          pl_deinterlace_source(.prev = pl_field_pair(src), .cur = pl_field_pair(src),
                                                .next = pl_field_pair(src), .field = PL_FIELD_EVEN, ),
                          &pl_deinterlace_default_params);
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));

    // Test error diffusion
    if (fbo->params.storable)
    {
        for (int i = 0; i < pl_num_error_diffusion_kernels; ++i)
        {
            const struct pl_error_diffusion_kernel *k = pl_error_diffusion_kernels[i];
            printf("- testing error diffusion kernel '%s'\n", k->name);
            sh = pl_dispatch_begin(dp);
            bool ok = pl_shader_error_diffusion(
                sh, pl_error_diffusion_params(.input_tex = src, .output_tex = fbo, .new_depth = 8, .kernel = k, ));

            if (!ok)
            {
                fprintf(stderr, "kernel '%s' exceeds GPU limits, skipping...\n", k->name);
                continue;
            }

            REQUIRE(pl_dispatch_compute(dp, pl_dispatch_compute_params(.shader = &sh, .dispatch_size = {1, 1, 1}, )));
        }
    }

    pl_dispatch_destroy(&dp);
    pl_tex_destroy(gpu, &src);
    pl_tex_destroy(gpu, &fbo);
}

static void pl_scaler_tests(pl_gpu gpu)
{
    pl_fmt src_fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 1, 16, 32, PL_FMT_CAP_LINEAR);
    pl_fmt fbo_fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 1, 16, 32, PL_FMT_CAP_RENDERABLE);
    if (!src_fmt || !fbo_fmt)
    {
        return;
    }
    printf("pl_scaler_tests:\n");

    float *fbo_data = NULL;
    pl_shader_obj lut = NULL;

    static float data_5x5[5][5] = {
        {0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}, {0, 0, 1, 0, 0}, {0, 0, 0, 0, 0}, {0, 0, 0, 0, 0},
    };

    pl_tex dot5x5 = pl_tex_create(gpu, &(struct pl_tex_params){
                                           .w = 5,
                                           .h = 5,
                                           .format = src_fmt,
                                           .sampleable = true,
                                           .initial_data = &data_5x5[0][0],
                                       });

    struct pl_tex_params fbo_params = {
        .w = 100,
        .h = 100,
        .format = fbo_fmt,
        .renderable = true,
        .storable = fbo_fmt->caps & PL_FMT_CAP_STORABLE,
        .host_readable = fbo_fmt->caps & PL_FMT_CAP_HOST_READABLE,
    };

    pl_tex fbo = pl_tex_create(gpu, &fbo_params);
    pl_dispatch dp = pl_dispatch_create(gpu->log, gpu);
    if (!dot5x5 || !fbo || !dp)
    {
        goto error;
    }

    pl_shader sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_polar(
        sh, pl_sample_src(.tex = dot5x5, .new_w = fbo->params.w, .new_h = fbo->params.h, ),
        pl_sample_filter_params(.filter = pl_filter_ewa_lanczos, .lut = &lut, .no_compute = !fbo->params.storable, )));
    REQUIRE(pl_dispatch_finish(dp, &(struct pl_dispatch_params){
                                       .shader = &sh,
                                       .target = fbo,
                                   }));

    if (fbo->params.host_readable)
    {
        fbo_data = malloc(fbo->params.w * fbo->params.h * sizeof(float));
        REQUIRE(pl_tex_download(gpu, &(struct pl_tex_transfer_params){
                                         .tex = fbo,
                                         .ptr = fbo_data,
                                     }));

#ifdef PRINT_OUTPUT
        int max = 255;
        printf("P2\n%d %d\n%d\n", fbo->params.w, fbo->params.h, max);
        for (int y = 0; y < fbo->params.h; ++y)
        {
            for (int x = 0; x < fbo->params.w; ++x)
            {
                float v = fbo_data[y * fbo->params.h + x];
                printf("%d ", (int)roundf(fminf(fmaxf(v, 0.0f), 1.0f) * max));
            }
            printf("\n");
        }
#endif
    }

error:
    free(fbo_data);
    pl_shader_obj_destroy(&lut);
    pl_dispatch_destroy(&dp);
    pl_tex_destroy(gpu, &dot5x5);
    pl_tex_destroy(gpu, &fbo);
}

static const char *user_shader_tests[] = {
    // Test hooking, saving and loading
    "// Example of a comment at the beginning                               \n"
    "                                                                       \n"
    "//!HOOK NATIVE                                                         \n"
    "//!DESC upscale image                                                  \n"
    "//!BIND HOOKED                                                         \n"
    "//!WIDTH HOOKED.w 10 *                                                 \n"
    "//!HEIGHT HOOKED.h 10 *                                                \n"
    "//!SAVE NATIVEBIG                                                      \n"
    "//!WHEN NATIVE.w 500 <                                                 \n"
    "                                                                       \n"
    "vec4 hook()                                                            \n"
    "{                                                                      \n"
    "    return HOOKED_texOff(0);                                           \n"
    "}                                                                      \n"
    "                                                                       \n"
    "//!HOOK MAIN                                                           \n"
    "//!DESC downscale bigger image                                         \n"
    "//!WHEN NATIVE.w 500 <                                                 \n"
    "//!BIND NATIVEBIG                                                      \n"
    "                                                                       \n"
    "vec4 hook()                                                            \n"
    "{                                                                      \n"
    "    return NATIVEBIG_texOff(0);                                        \n"
    "}                                                                      \n",

    // Test use of textures
    "//!HOOK MAIN                                                           \n"
    "//!DESC turn everything into colorful pixels                           \n"
    "//!BIND HOOKED                                                         \n"
    "//!BIND DISCO                                                          \n"
    "//!COMPONENTS 3                                                        \n"
    "                                                                       \n"
    "vec4 hook()                                                            \n"
    "{                                                                      \n"
    "    return vec4(DISCO_tex(HOOKED_pos * 10.0).rgb, 1);                  \n"
    "}                                                                      \n"
    "                                                                       \n"
    "//!TEXTURE DISCO                                                       \n"
    "//!SIZE 3 3                                                            \n"
    "//!FORMAT rgba8                                                        \n"
    "//!FILTER NEAREST                                                      \n"
    "//!BORDER REPEAT                                                       \n"
    "ff0000ff00ff00ff0000ffff00ffffffff00ffffffff00ff4c4c4cff999999ffffffffff\n"

    // Test custom parameters
    "//!PARAM test                                                          \n"
    "//!DESC test parameter                                                 \n"
    "//!TYPE DYNAMIC float                                                  \n"
    "//!MINIMUM 0.0                                                         \n"
    "//!MAXIMUM 100.0                                                       \n"
    "1.0                                                                    \n"
    "                                                                       \n"
    "//!PARAM testconst                                                     \n"
    "//!TYPE CONSTANT uint                                                  \n"
    "//!MAXIMUM 16                                                          \n"
    "3                                                                      \n"
    "                                                                       \n"
    "//!PARAM testdefine                                                    \n"
    "//!TYPE DEFINE                                                         \n"
    "100                                                                    \n"
    "                                                                       \n"
    "//!PARAM testenum                                                      \n"
    "//!TYPE ENUM DEFINE                                                    \n"
    "FOO                                                                    \n"
    "BAR                                                                    \n"
    "                                                                       \n"
    "//!HOOK MAIN                                                           \n"
    "//!WHEN testconst 30 >                                                 \n"
    "#error should not be run                                               \n"
    "                                                                       \n"
    "//!HOOK MAIN                                                           \n"
    "//!WHEN testenum FOO =                                                 \n"
    "#if testenum == BAR                                                    \n"
    " #error bad                                                            \n"
    "#endif                                                                 \n"
    "vec4 hook() { return vec4(0.0); }                                      \n"};

static const char *compute_shader_tests[] = {
    // Test use of storage/buffer resources
    "//!HOOK MAIN                                                           \n"
    "//!DESC attach some storage objects                                    \n"
    "//!BIND tex_storage                                                    \n"
    "//!BIND buf_uniform                                                    \n"
    "//!BIND buf_storage                                                    \n"
    "//!COMPONENTS 4                                                        \n"
    "                                                                       \n"
    "vec4 hook()                                                            \n"
    "{                                                                      \n"
    "    return vec4(foo, bar, bat);                                        \n"
    "}                                                                      \n"
    "                                                                       \n"
    "//!TEXTURE tex_storage                                                 \n"
    "//!SIZE 100 100                                                        \n"
    "//!FORMAT r32f                                                         \n"
    "//!STORAGE                                                             \n"
    "                                                                       \n"
    "//!BUFFER buf_uniform                                                  \n"
    "//!VAR float foo                                                       \n"
    "//!VAR float bar                                                       \n"
    "0000000000000000                                                       \n"
    "                                                                       \n"
    "//!BUFFER buf_storage                                                  \n"
    "//!VAR vec2 bat                                                        \n"
    "//!VAR int big[32];                                                    \n"
    "//!STORAGE                                                             \n",

};

static const char *test_luts[] = {

    "TITLE \"1D identity\"  \n"
    "LUT_1D_SIZE 2          \n"
    "0.0 0.0 0.0            \n"
    "1.0 1.0 1.0            \n",

    "TITLE \"3D identity\"  \n"
    "LUT_3D_SIZE 2          \n"
    "0.0 0.0 0.0            \n"
    "1.0 0.0 0.0            \n"
    "0.0 1.0 0.0            \n"
    "1.0 1.0 0.0            \n"
    "0.0 0.0 1.0            \n"
    "1.0 0.0 1.0            \n"
    "0.0 1.0 1.0            \n"
    "1.0 1.0 1.0            \n"

};

static bool frame_passthrough(pl_gpu gpu, pl_tex *tex, const struct pl_source_frame *src, struct pl_frame *out_frame)
{
    const struct pl_frame *frame = src->frame_data;
    *out_frame = *frame;
    return true;
}

static enum pl_queue_status get_frame_ptr(struct pl_source_frame *out_frame, const struct pl_queue_params *qparams)
{
    const struct pl_source_frame **pframe = qparams->priv;
    if (!(*pframe)->frame_data)
    {
        return PL_QUEUE_EOF;
    }

    *out_frame = *(*pframe)++;
    return PL_QUEUE_OK;
}

static void render_info_cb(void *priv, const struct pl_render_info *info)
{
    REQUIRE(info->pass);
    REQUIRE(info->pass->shader->description);
}

static void pl_render_tests(pl_gpu gpu)
{
    pl_tex img_tex = NULL, fbo = NULL;
    pl_renderer rr = NULL;
    printf("pl_render_tests:\n");

    enum
    {
        width = 50,
        height = 50
    };
    static float data[width][height];
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            data[y][x] = RANDOM;
        }
    }

    struct pl_plane img_plane = {0};
    struct pl_plane_data plane_data = {
        .type = PL_FMT_FLOAT,
        .width = width,
        .height = height,
        .component_size = {8 * sizeof(float)},
        .component_map = {0},
        .pixel_stride = sizeof(float),
        .pixels = data,
    };

    if (!pl_recreate_plane(gpu, NULL, &fbo, &plane_data))
    {
        return;
    }

    if (!pl_upload_plane(gpu, &img_plane, &img_tex, &plane_data))
    {
        goto error;
    }

    rr = pl_renderer_create(gpu->log, gpu);
    pl_tex_clear_ex(gpu, fbo, (union pl_clear_color){0});

    struct pl_frame image = {
        .num_planes = 1,
        .planes = {img_plane},
        .repr =
            {
                .sys = PL_COLOR_SYSTEM_BT_709,
                .levels = PL_COLOR_LEVELS_FULL,
            },
        .color = pl_color_space_srgb,
    };

    struct pl_frame target = {
        .num_planes = 1,
        .planes = {{
            .texture = fbo,
            .components = 3,
            .component_mapping = {0, 1, 2},
        }},
        .repr =
            {
                .sys = PL_COLOR_SYSTEM_RGB,
                .levels = PL_COLOR_LEVELS_FULL,
                .bits.color_depth = 32,
            },
        .color = pl_color_space_srgb,
    };

    REQUIRE(pl_render_image(rr, &image, &target, NULL));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

    // TODO: embed a reference texture and ensure it matches

    // Test a bunch of different params
#define TEST(SNAME, STYPE, DEFAULT, FIELD, LIMIT)                             \
    do                                                                        \
    {                                                                         \
        for (int i = 0; i <= LIMIT; i++)                                      \
        {                                                                     \
            printf("- testing `" #STYPE "." #FIELD " = %d`\n", i);            \
            struct pl_render_params params = pl_render_default_params;        \
            params.force_dither = true;                                       \
            struct STYPE tmp = DEFAULT;                                       \
            tmp.FIELD = i;                                                    \
            params.SNAME = &tmp;                                              \
            REQUIRE(pl_render_image(rr, &image, &target, &params));           \
            pl_gpu_flush(gpu);                                                \
            REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE); \
        }                                                                     \
    } while (0)

#define TEST_PARAMS(NAME, FIELD, LIMIT) \
    TEST(NAME##_params, pl_##NAME##_params, pl_##NAME##_default_params, FIELD, LIMIT)

    image.crop.x1 = width / 2.0;
    image.crop.y1 = height / 2.0;
    for (int i = 0; i < pl_num_scale_filters; ++i)
    {
        struct pl_render_params params = pl_render_default_params;
        params.upscaler = pl_scale_filters[i].filter;
        printf("- testing `params.upscaler = /* %s */`\n", pl_scale_filters[i].name);
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        pl_gpu_flush(gpu);
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    }
    image.crop.x1 = image.crop.y1 = 0;

    target.crop.x1 = width / 2.0;
    target.crop.y1 = height / 2.0;
    for (int i = 0; i < pl_num_scale_filters; ++i)
    {
        struct pl_render_params params = pl_render_default_params;
        params.downscaler = pl_scale_filters[i].filter;
        printf("- testing `params.downscaler = /* %s */`\n", pl_scale_filters[i].name);
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        pl_gpu_flush(gpu);
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    }
    target.crop.x1 = target.crop.y1 = 0;

    TEST_PARAMS(deband, iterations, 3);
    TEST_PARAMS(sigmoid, center, 1);
    TEST_PARAMS(color_map, intent, PL_INTENT_ABSOLUTE_COLORIMETRIC);
    TEST_PARAMS(dither, method, PL_DITHER_WHITE_NOISE);
    TEST_PARAMS(dither, temporal, true);
    TEST_PARAMS(distort, alpha_mode, PL_ALPHA_INDEPENDENT);
    TEST_PARAMS(distort, constrain, true);
    TEST_PARAMS(distort, bicubic, true);
    TEST(cone_params, pl_cone_params, pl_vision_deuteranomaly, strength, 0);

    // Test gamma-correct dithering
    target.repr.bits.color_depth = 2;
    TEST_PARAMS(dither, transfer, PL_COLOR_TRC_GAMMA22);
    target.repr.bits.color_depth = 32;

    // Test dithering with dynamic constants, which must leave the step count
    // a constant expression
    struct pl_render_params dyn_params = pl_render_default_params;
    dyn_params.force_dither = true;
    dyn_params.dynamic_constants = true;
    REQUIRE(pl_render_image(rr, &image, &target, &dyn_params));
    pl_gpu_flush(gpu);
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

    // Test HDR tone mapping
    image.color = pl_color_space_hdr10;
    TEST_PARAMS(color_map, visualize_lut, true);
    if (gpu->limits.max_ssbo_size)
    {
        TEST_PARAMS(peak_detect, allow_delayed, true);
    }

    // Test inverse tone-mapping and pure BPC
    image.color.hdr.max_luma = 1000;
    target.color.hdr.max_luma = 4000;
    target.color.hdr.min_luma = 0.02;
    TEST_PARAMS(color_map, inverse_tone_mapping, true);

    image.color = pl_color_space_srgb;
    target.color = pl_color_space_srgb;

    // Test some misc stuff
    struct pl_render_params params = pl_render_default_params;
    params.color_adjustment = &(struct pl_color_adjustment){
        .brightness = 0.1,
        .contrast = 0.9,
        .saturation = 1.5,
        .gamma = 0.8,
        .temperature = 0.3,
    };
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    params = pl_render_default_params;

    struct pl_frame inferred_image = image, inferred_target = target;
    pl_frames_infer(rr, &inferred_image, &inferred_target);
    REQUIRE(pl_render_image(rr, &inferred_image, &inferred_target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

    // Test background blending and alpha transparency
    params.blend_against_tiles = true;
    params.corner_rounding = 0.25f;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    params = pl_render_default_params;

    // Test film grain synthesis
    image.film_grain.type = PL_FILM_GRAIN_AV1;
    image.film_grain.params.av1 = av1_grain_data;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

    image.film_grain.type = PL_FILM_GRAIN_H274;
    image.film_grain.params.h274 = h274_grain_data;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    // H.274 film grain synthesis requires compute shaders
    if (gpu->glsl.compute)
    {
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    }
    else
    {
        const struct pl_render_errors rr_err = pl_renderer_get_errors(rr);
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_FILM_GRAIN);
        pl_renderer_reset_errors(rr, &rr_err);
    }
    image.film_grain = (struct pl_film_grain_data){0};

    // Test mpv-style custom shaders
    for (int i = 0; i < PL_ARRAY_SIZE(user_shader_tests); ++i)
    {
        printf("- testing user shader:\n\n%s\n", user_shader_tests[i]);
        const struct pl_hook *hook;
        hook = pl_mpv_user_shader_parse(gpu, user_shader_tests[i], strlen(user_shader_tests[i]));
        REQUIRE(hook);

        params.hooks = &hook;
        params.num_hooks = 1;
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

        pl_mpv_user_shader_destroy(&hook);
    }

    if (gpu->glsl.compute && gpu->limits.max_ssbo_size)
    {
        for (int i = 0; i < PL_ARRAY_SIZE(compute_shader_tests); ++i)
        {
            printf("- testing user shader:\n\n%s\n", compute_shader_tests[i]);
            const struct pl_hook *hook;
            hook = pl_mpv_user_shader_parse(gpu, compute_shader_tests[i], strlen(compute_shader_tests[i]));
            REQUIRE(hook);

            params.hooks = &hook;
            params.num_hooks = 1;
            REQUIRE(pl_render_image(rr, &image, &target, &params));
            REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

            pl_mpv_user_shader_destroy(&hook);
        }
    }
    params = pl_render_default_params;

    // Test custom LUTs
    for (int i = 0; i < PL_ARRAY_SIZE(test_luts); ++i)
    {
        printf("- testing custom lut %d\n", i);
        struct pl_custom_lut *lut;
        lut = pl_lut_parse_cube(gpu->log, test_luts[i], strlen(test_luts[i]));
        REQUIRE(lut);

        bool has_3dlut = gpu->limits.max_tex_3d_dim && (gpu->glsl.version > 100);
        if (lut->size[2] && !has_3dlut)
        {
            pl_lut_free(&lut);
            continue;
        }

        // Test all three at the same time to reduce the number of tests
        image.lut = target.lut = params.lut = lut;

        for (enum pl_lut_type t = PL_LUT_UNKNOWN; t <= PL_LUT_CONVERSION; ++t)
        {
            printf("- testing LUT method %d\n", t);
            image.lut_type = target.lut_type = params.lut_type = t;
            REQUIRE(pl_render_image(rr, &image, &target, &params));
            REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
        }

        image.lut = target.lut = params.lut = NULL;
        pl_lut_free(&lut);
    }

#ifdef PL_HAVE_LCMS

    // It doesn't fit without use of 3D textures on GLES2
    if (gpu->glsl.version > 100)
    {
        // Test ICC profiles
        image.profile = TEST_PROFILE(sRGB_v2_nano_icc);
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
        image.profile = (struct pl_icc_profile){0};

        target.profile = TEST_PROFILE(sRGB_v2_nano_icc);
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
        target.profile = (struct pl_icc_profile){0};

        image.profile = TEST_PROFILE(sRGB_v2_nano_icc);
        target.profile = image.profile;
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
        image.profile = (struct pl_icc_profile){0};
        target.profile = (struct pl_icc_profile){0};
    }

#endif

    // Test overlays
    image.num_overlays = 1;
    image.overlays = &(struct pl_overlay){
        .tex = img_plane.texture,
        .mode = PL_OVERLAY_NORMAL,
        .num_parts = 2,
        .parts = (struct pl_overlay_part[]){{
                                                .src = {0, 0, 2, 2},
                                                .dst = {30, 100, 40, 200},
                                            },
                                            {
                                                .src = {2, 2, 5, 5},
                                                .dst = {1000, -1, 3, 5},
                                            }},
    };
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    params.disable_fbos = true;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    image.num_overlays = 0;
    params = pl_render_default_params;

    target.num_overlays = 1;
    target.overlays = &(struct pl_overlay){
        .tex = img_plane.texture,
        .mode = PL_OVERLAY_MONOCHROME,
        .num_parts = 1,
        .parts =
            &(struct pl_overlay_part){
                .src = {5, 5, 15, 15},
                .dst = {5, 5, 15, 15},
                .color = {1.0, 0.5, 0.0},
            },
    };
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    REQUIRE(pl_render_image(rr, NULL, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    target.num_overlays = 0;

    // Test rotation
    for (pl_rotation rot = 0; rot < PL_ROTATION_360; rot += PL_ROTATION_90)
    {
        image.rotation = rot;
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    }

    // Attempt frame mixing, using the mixer queue helper
    printf("- testing frame mixing\n");
    struct pl_render_params mix_params = {
        .frame_mixer = &pl_filter_mitchell_clamp,
        .info_callback = render_info_cb,
    };

    struct pl_queue_params qparams = {
        .radius = pl_frame_mix_radius(&mix_params),
        .vsync_duration = 1.0 / 60.0,
    };

    // Test large PTS jumps in frame mix
    struct pl_frame_mix mix = (struct pl_frame_mix){
        .num_frames = 2,
        .frames = (const struct pl_frame *[]){&image, &image},
        .signatures = (uint64_t[]){0xFFF1, 0xFFF2},
        .timestamps = (double[]){-100, 100},
        .vsync_duration = 1.6,
    };
    REQUIRE(pl_render_image_mix(rr, &mix, &target, &mix_params));

    // Test inferring frame mix
    inferred_target = target;
    pl_frames_infer_mix(rr, &mix, &inferred_target, &inferred_image);
    REQUIRE(pl_render_image_mix(rr, &mix, &target, &mix_params));

    // Test empty frame mix
    mix = (struct pl_frame_mix){0};
    REQUIRE(pl_render_image_mix(rr, &mix, &target, &mix_params));

    // Test inferring empty frame mix
    inferred_target = target;
    pl_frames_infer_mix(rr, &mix, &inferred_target, &inferred_image);
    REQUIRE(pl_render_image_mix(rr, &mix, &target, &mix_params));

    // Test mixer queue
#define NUM_MIX_FRAMES 20
    const float frame_duration = 1.0 / 24.0;
    struct pl_source_frame srcframes[NUM_MIX_FRAMES + 1];
    srcframes[NUM_MIX_FRAMES] = (struct pl_source_frame){0};
    for (int i = 0; i < NUM_MIX_FRAMES; ++i)
    {
        srcframes[i] = (struct pl_source_frame){
            .pts = i * frame_duration,
            .duration = frame_duration,
            .map = frame_passthrough,
            .frame_data = &image,
        };
    }

    pl_queue queue = pl_queue_create(gpu);
    enum pl_queue_status ret;

    // Test pre-pushing all frames, with delayed EOF.
    for (int i = 0; i < NUM_MIX_FRAMES; ++i)
    {
        const struct pl_source_frame *src = &srcframes[i];
        if (i > 10)
        { // test pushing in reverse order
            src = &srcframes[NUM_MIX_FRAMES + 10 - i];
        }
        if (!pl_queue_push_block(queue, 1, src))
        {                              // mini-sleep
            pl_queue_push(queue, src); // push it anyway, for testing
        }
    }

    while ((ret = pl_queue_update(queue, &mix, &qparams)) != PL_QUEUE_EOF)
    {
        if (ret == PL_QUEUE_MORE)
        {
            REQUIRE_CMP(qparams.pts, >, 0.0f, "f");
            pl_queue_push(queue, NULL); // push delayed EOF
            continue;
        }

        REQUIRE_CMP(ret, ==, PL_QUEUE_OK, "u");
        REQUIRE(pl_render_image_mix(rr, &mix, &target, &mix_params));

        // Simulate advancing vsync
        qparams.pts += qparams.vsync_duration;
    }

    // Test dynamically pulling all frames, with oversample mixer
    const struct pl_source_frame *frame_ptr = &srcframes[0];
    mix_params.frame_mixer = &pl_oversample_frame_mixer;

    qparams = (struct pl_queue_params){
        .radius = pl_frame_mix_radius(&mix_params),
        .vsync_duration = qparams.vsync_duration,
        .get_frame = get_frame_ptr,
        .priv = &frame_ptr,
    };

    pl_queue_reset(queue);
    while ((ret = pl_queue_update(queue, &mix, &qparams)) != PL_QUEUE_EOF)
    {
        REQUIRE_CMP(ret, ==, PL_QUEUE_OK, "u");
        REQUIRE_CMP(mix.num_frames, <=, 2, "d");
        REQUIRE(pl_render_image_mix(rr, &mix, &target, &mix_params));
        qparams.pts += qparams.vsync_duration;
    }

    // Test large PTS jump
    pl_queue_reset(queue);
    REQUIRE(pl_queue_update(queue, &mix, &qparams) == PL_QUEUE_EOF);

    // Test that advancing without a mix still reports missing frames
    const struct pl_filter_config *mixers[] = {
        &pl_oversample_frame_mixer,
        &pl_filter_mitchell_clamp,
    };
    for (int m = 0; m < PL_ARRAY_SIZE(mixers); ++m)
    {
        mix_params.frame_mixer = mixers[m];
        qparams = (struct pl_queue_params){
            .radius = pl_frame_mix_radius(&mix_params),
            .vsync_duration = qparams.vsync_duration,
        };

        pl_queue_reset(queue);
        for (int i = 0; i < 4; ++i)
        {
            pl_queue_push(queue, &srcframes[i]);
        }
        REQUIRE_CMP(pl_queue_update(queue, NULL, &qparams), ==, PL_QUEUE_OK, "u");
        qparams.pts = 3.5 * frame_duration;
        REQUIRE_CMP(pl_queue_update(queue, NULL, &qparams), ==, PL_QUEUE_MORE, "u");
    }

    // Test deinterlacing
    pl_queue_reset(queue);
    printf("- testing deinterlacing\n");
    for (int i = 0; i < NUM_MIX_FRAMES; ++i)
    {
        struct pl_source_frame *src = &srcframes[i];
        if (i > 10)
        {
            src = &srcframes[NUM_MIX_FRAMES + 10 - i];
        }
        src->first_field = PL_FIELD_EVEN;
        pl_queue_push(queue, src);
    }
    pl_queue_push(queue, NULL);

    qparams.pts = 0;
    qparams.get_frame = NULL;
    while ((ret = pl_queue_update(queue, &mix, &qparams)) != PL_QUEUE_EOF)
    {
        REQUIRE_CMP(ret, ==, PL_QUEUE_OK, "u");
        REQUIRE(pl_render_image_mix(rr, &mix, &target, &mix_params));
        qparams.pts += qparams.vsync_duration;
    }

    pl_queue_destroy(&queue);

error:
    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &img_tex);
    pl_tex_destroy(gpu, &fbo);
}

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

static pl_tex create_rgba8(pl_gpu gpu, int w, int h, const void *pixels, bool renderable)
{
    pl_fmt fmt = pl_find_named_fmt(gpu, "rgba8");
    if (!fmt)
    {
        return NULL;
    }

    return pl_tex_create(gpu,
                         pl_tex_params(.w = w, .h = h, .format = fmt, .sampleable = true, .renderable = renderable,
                                       .host_readable = renderable, .host_writable = true, .initial_data = pixels, ));
}

static void require_rgba8_rgb_near(const uint8_t *got, uint8_t expect, int pixels, int tolerance)
{
    for (int i = 0; i < pixels; ++i)
    {
        for (int c = 0; c < 3; ++c)
        {
            const int delta = abs((int)got[4 * i + c] - (int)expect);
            REQUIRE_CMP(delta, <=, tolerance, "d");
        }
        REQUIRE_CMP(got[4 * i + 3], ==, 255, "d");
    }
}

static void pl_render_mix_pixel_tests(pl_gpu gpu)
{
    enum
    {
        W = 16,
        H = 16
    };
    uint8_t black[H][W][4] = {0};
    uint8_t white[H][W][4];
    uint8_t out[H][W][4];
    memset(white, 255, sizeof(white));

    pl_tex tex_a = create_rgba8(gpu, W, H, black, false);
    pl_tex tex_b = create_rgba8(gpu, W, H, white, false);
    pl_tex fbo = create_rgba8(gpu, W, H, NULL, true);
    if (!tex_a || !tex_b || !fbo)
    {
        pl_tex_destroy(gpu, &tex_a);
        pl_tex_destroy(gpu, &tex_b);
        pl_tex_destroy(gpu, &fbo);
        return;
    }

    printf("pl_render_mix_pixel_tests:\n");
    pl_renderer rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);

    struct pl_frame image_a = rgba8_frame(tex_a);
    struct pl_frame image_b = rgba8_frame(tex_b);
    struct pl_frame target = rgba8_frame(fbo);
    const struct pl_frame *frames[2] = {&image_a, &image_b};
    const uint64_t signatures[2] = {1, 2};

    const struct
    {
        double ts[2];
        const struct pl_filter_config *mixer;
        uint8_t expect;
    } cases[] = {
        {{0.0, 1.0}, &pl_oversample_frame_mixer, 0},
        {{-1.0, 0.0}, &pl_oversample_frame_mixer, 255},
        {{-0.5, 0.5}, &pl_filter_bilinear, 128},
    };

    for (int i = 0; i < PL_ARRAY_SIZE(cases); ++i)
    {
        struct pl_frame_mix mix = {
            .num_frames = 2,
            .frames = frames,
            .signatures = signatures,
            .timestamps = cases[i].ts,
            .vsync_duration = 1.0,
        };
        struct pl_render_params params = pl_render_default_params;
        params.frame_mixer = cases[i].mixer;
        params.dither_params = NULL;

        REQUIRE(pl_render_image_mix(rr, &mix, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        require_rgba8_rgb_near(&out[0][0][0], cases[i].expect, W * H, i == 2 ? 3 : 1);
    }

    struct pl_frame_mix single = {
        .num_frames = 1,
        .frames = frames,
        .signatures = signatures,
        .timestamps = (const double[1]){0.0},
        .vsync_duration = 1.0,
    };
    struct pl_render_params mix_flags = pl_render_default_params;
    mix_flags.frame_mixer = &pl_filter_bilinear;
    mix_flags.dither_params = NULL;
    mix_flags.skip_caching_single_frame = true;
    REQUIRE(pl_render_image_mix(rr, &single, &target, &mix_flags));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    require_rgba8_rgb_near(&out[0][0][0], 0, W * H, 1);
    mix_flags.skip_caching_single_frame = false;
    mix_flags.preserve_mixing_cache = true;
    REQUIRE(pl_render_image_mix(rr, &single, &target, &mix_flags));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    require_rgba8_rgb_near(&out[0][0][0], 0, W * H, 1);

    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &tex_a);
    pl_tex_destroy(gpu, &tex_b);
    pl_tex_destroy(gpu, &fbo);
}

static float motion_pattern(float t, int x, int y);

static void pl_render_interp_pixel_tests(pl_gpu gpu)
{
    pl_fmt fmt =
        pl_find_fmt(gpu, PL_FMT_FLOAT, 1, 16, 32, PL_FMT_CAP_LINEAR | PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!gpu->glsl.compute || !fmt)
    {
        return;
    }

    printf("pl_render_interp_pixel_tests:\n");

    enum
    {
        W = 128,
        H = 128
    };
    static float data[H][W];
    static float out[H][W];
    pl_tex frame_tex[2] = {0};
    for (int i = 0; i < 2; ++i)
    {
        for (int y = 0; y < H; ++y)
        {
            for (int x = 0; x < W; ++x)
            {
                data[y][x] = motion_pattern(i * 1.0f, x, y);
            }
        }
        frame_tex[i] = pl_tex_create(
            gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .sampleable = true, .initial_data = data, ));
        REQUIRE(frame_tex[i]);
    }

    pl_tex fbo =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .renderable = true, .host_readable = true, ));
    REQUIRE(fbo);

    struct pl_frame image[2];
    for (int i = 0; i < 2; ++i)
    {
        image[i] = (struct pl_frame){
            .num_planes = 1,
            .planes[0] =
                {
                    .texture = frame_tex[i],
                    .components = 1,
                    .component_mapping = {0},
                },
            .repr = pl_color_repr_rgb,
            .color = linear_csp,
        };
    }
    struct pl_frame target = {
        .num_planes = 1,
        .planes[0] =
            {
                .texture = fbo,
                .components = 1,
                .component_mapping = {0},
            },
        .repr = pl_color_repr_rgb,
        .color = linear_csp,
    };

    const struct pl_frame *frames[2] = {&image[0], &image[1]};
    struct pl_frame_mix mix = {
        .num_frames = 2,
        .frames = frames,
        .signatures = (uint64_t[]){11, 12},
        .timestamps = (double[]){-0.5, 0.5},
        .vsync_duration = 1.0,
    };
    struct pl_frame_interp_params interp = pl_frame_interp_default_params;
    interp.strength = 1.0f;
    struct pl_render_params params = pl_render_default_params;
    params.frame_interp_params = &interp;
    params.dither_params = NULL;

    pl_renderer rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);
    REQUIRE(pl_render_image_mix(rr, &mix, &target, &params));
    REQUIRE((pl_renderer_get_errors(rr).errors & PL_RENDER_ERR_FRAME_INTERPOLATION) == 0);
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));

    for (int y = 8; y < H - 8; ++y)
    {
        for (int x = 8; x < W - 8; ++x)
        {
            REQUIRE_FEQ(out[y][x], motion_pattern(0.5f, x, y), 2e-2);
        }
    }

    interp = pl_frame_interp_fast_params;
    interp.strength = 1.0f;
    REQUIRE(pl_render_image_mix(rr, &mix, &target, &params));
    REQUIRE((pl_renderer_get_errors(rr).errors & PL_RENDER_ERR_FRAME_INTERPOLATION) == 0);
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));

    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &frame_tex[0]);
    pl_tex_destroy(gpu, &frame_tex[1]);
    pl_tex_destroy(gpu, &fbo);
}

static void pl_render_deinterlace_pixel_tests(pl_gpu gpu)
{
    enum
    {
        W = 16,
        H = 16
    };
    uint8_t cur_src[H][W][4];
    uint8_t ref_src[H][W][4];
    uint8_t out[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        // Keep the even field identical across frames. The odd field must
        // change so motion-adaptive BWDIF does not weave the missing lines.
        const uint8_t even = 0;
        for (int x = 0; x < W; ++x)
        {
            const uint8_t cur_v = (y & 1) ? 255 : even;
            const uint8_t ref_v = (y & 1) ? 64 : even;
            cur_src[y][x][0] = cur_src[y][x][1] = cur_src[y][x][2] = cur_v;
            cur_src[y][x][3] = 255;
            ref_src[y][x][0] = ref_src[y][x][1] = ref_src[y][x][2] = ref_v;
            ref_src[y][x][3] = 255;
        }
    }

    pl_tex tex_cur = create_rgba8(gpu, W, H, cur_src, false);
    pl_tex tex_ref = create_rgba8(gpu, W, H, ref_src, false);
    pl_tex fbo = create_rgba8(gpu, W, H, NULL, true);
    if (!tex_cur || !tex_ref || !fbo)
    {
        pl_tex_destroy(gpu, &tex_cur);
        pl_tex_destroy(gpu, &tex_ref);
        pl_tex_destroy(gpu, &fbo);
        return;
    }

    printf("pl_render_deinterlace_pixel_tests:\n");
    pl_renderer rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);

    struct pl_frame image = rgba8_frame(tex_cur);
    struct pl_frame prev = rgba8_frame(tex_ref);
    struct pl_frame next = rgba8_frame(tex_ref);
    image.field = prev.field = next.field = PL_FIELD_EVEN;
    image.first_field = prev.first_field = next.first_field = PL_FIELD_EVEN;
    image.prev = &prev;
    image.next = &next;
    struct pl_frame target = rgba8_frame(fbo);

    static const enum pl_deinterlace_algorithm algos[] = {
        PL_DEINTERLACE_WEAVE,
        PL_DEINTERLACE_BOB,
        PL_DEINTERLACE_YADIF,
        PL_DEINTERLACE_BWDIF,
    };

    for (int i = 0; i < PL_ARRAY_SIZE(algos); ++i)
    {
        struct pl_deinterlace_params deint = pl_deinterlace_default_params;
        deint.algo = algos[i];
        struct pl_render_params params = pl_render_default_params;
        params.deinterlace_params = &deint;
        params.dither_params = NULL;

        REQUIRE(pl_render_image(rr, &image, &target, &params));
        if (pl_renderer_get_errors(rr).errors & PL_RENDER_ERR_DEINTERLACING)
        {
            printf("- deinterlace algo %d skipped\n", (int)algos[i]);
            continue;
        }

        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        for (int y = 0; y < H; ++y)
        {
            for (int x = 0; x < W; ++x)
            {
                if ((y & 1) == 0)
                {
                    REQUIRE_CMP(out[y][x][0], <=, 2, "d");
                }
                else if (algos[i] == PL_DEINTERLACE_WEAVE)
                {
                    REQUIRE_CMP(out[y][x][0], >=, 253, "d");
                }
                else
                {
                    REQUIRE_CMP(out[y][x][0], <=, 32, "d");
                }
            }
        }
    }

    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &tex_cur);
    pl_tex_destroy(gpu, &tex_ref);
    pl_tex_destroy(gpu, &fbo);
}

// Tests for the bit encoding logic, in both directions:
//  - encoding MSB-aligned output (e.g. P010) must produce the same value as
//    the LSB-aligned equivalent (e.g. yuv420p10), with zero padding bits
//  - decoding must survive a mismatch between the sample depth and the color
//    depth, for any way of padding the color samples into the texture
static void pl_render_bits_tests(pl_gpu gpu)
{
    pl_renderer rr = NULL;
    pl_dispatch dp = NULL;
    pl_tex src_tex = NULL, lsb_tex = NULL, msb_tex = NULL, fbo_tex = NULL;
    printf("pl_render_bits_tests:\n");

    // Need a true 16-bit UNORM render target we can read back bit-exactly
    pl_fmt fmt = pl_find_fmt(gpu, PL_FMT_UNORM, 4, 16, 16, PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!fmt || (fmt->component_depth[0] != 16))
    {
        printf("- no suitable 16-bit UNORM format, skipping\n");
        return;
    }

    enum
    {
        width = 64,
        height = 64
    };

    static uint16_t src_data[height][width][4];
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            uint16_t v = (uint16_t)((x + y * width) * 0xFFFFU / (width * height - 1));
            for (int c = 0; c < 4; ++c)
            {
                src_data[y][x][c] = v;
            }
        }
    }

    struct pl_plane src_plane = {0};
    struct pl_plane_data src_pdata = {
        .type = PL_FMT_UNORM,
        .width = width,
        .height = height,
        .component_size = {16, 16, 16, 16},
        .component_map = {0, 1, 2, 3},
        .pixel_stride = 4 * sizeof(uint16_t),
        .pixels = src_data,
    };
    if (!pl_upload_plane(gpu, &src_plane, &src_tex, &src_pdata))
    {
        goto error;
    }

    lsb_tex = pl_tex_create(
        gpu, pl_tex_params(.w = width, .h = height, .format = fmt, .renderable = true, .host_readable = true, ));
    msb_tex = pl_tex_create(
        gpu, pl_tex_params(.w = width, .h = height, .format = fmt, .renderable = true, .host_readable = true, ));
    REQUIRE(lsb_tex);
    REQUIRE(msb_tex);

    rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);

    struct pl_frame image = {
        .num_planes = 1,
        .planes = {src_plane},
        .repr = pl_color_repr_rgb,
        .color = pl_color_space_srgb,
    };

    struct pl_frame target = {
        .num_planes = 1,
        .planes = {{
            .components = 3,
            .component_mapping = {0, 1, 2},
        }},
        .repr =
            {
                .sys = PL_COLOR_SYSTEM_BT_2020_NC,
                .levels = PL_COLOR_LEVELS_LIMITED,
                .bits = {.sample_depth = 16, .color_depth = 10},
            },
        .color = pl_color_space_srgb,
    };

    static uint16_t lsb_out[height][width][4];
    static uint16_t msb_out[height][width][4];

    // Dithering puts both encodings on the same 10-bit grid, so they must match
    // exactly.
    for (int dither = 1; dither >= 0; --dither)
    {
        struct pl_render_params params = pl_render_default_params;
        if (!dither)
        {
            params.dither_params = NULL;
        }

        target.planes[0].texture = lsb_tex;
        target.repr.bits.bit_shift = 0;
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

        target.planes[0].texture = msb_tex;
        target.repr.bits.bit_shift = 6;
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = lsb_tex, .ptr = lsb_out)));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = msb_tex, .ptr = msb_out)));

        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                for (int c = 0; c < 3; ++c)
                {
                    int lsb = lsb_out[y][x][c];
                    int msb = msb_out[y][x][c];
                    REQUIRE_CMP(lsb, <=, 0x3FF, "d");    // fits in 10 bits
                    REQUIRE_CMP(msb & 0x3F, ==, 0, "d"); // padding bits are zero
                    if (dither)
                    {
                        REQUIRE_CMP(msb >> 6, ==, lsb, "d");
                    }
                }
            }
        }
    }

    // Dithering must land a flat gray on its exact code on average, and the
    // chroma on the neutral code, with the codes shifted up in the texture,
    // where their grid is not 2^depth - 1 steps. Error diffusion goes through
    // a 16-bit float FBO, which only holds 8-bit codes exactly enough.
    static const struct
    {
        int depth;
        const struct pl_error_diffusion_kernel *error_diffusion;
        double tolerance;
    } modes[] = {
        {10, NULL, 0.02},
        {8, &pl_error_diffusion_sierra_lite, 0.2},
    };

    const uint16_t gray = 0.6f * 0xFFFF;
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            for (int c = 0; c < 4; ++c)
            {
                src_data[y][x][c] = c < 3 ? gray : 0xFFFF;
            }
        }
    }
    REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = src_tex, .ptr = src_data)));
    target.planes[0].texture = msb_tex;

    for (int m = 0; m < PL_ARRAY_SIZE(modes); ++m)
    {
        const int depth = modes[m].depth, shift = 16 - depth;
        struct pl_render_params params = pl_render_default_params;
        params.error_diffusion = modes[m].error_diffusion;
        target.repr.bits.color_depth = depth;
        target.repr.bits.bit_shift = shift;
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = msb_tex, .ptr = msb_out)));

        // Limited range luma and neutral chroma, at `depth` bits
        const double code[3] = {
            (16 + 219 * (gray / 65535.0)) * (1 << (depth - 8)),
            1 << (depth - 1),
            1 << (depth - 1),
        };
        for (int c = 0; c < 3; ++c)
        {
            double error = 0.0;
            for (int y = 0; y < height; ++y)
            {
                for (int x = 0; x < width; ++x)
                {
                    error += (msb_out[y][x][c] >> shift) - code[c];
                }
            }
            REQUIRE_CMP(fabs(error / (width * height)), <, modes[m].tolerance, "f");
        }
    }

    // The decode path has to survive a mismatch between the sample depth and
    // the color depth: neutral chroma must stay an exact grayscale, and the
    // nominal luma range must keep mapping onto exactly [0, 1], no matter how
    // the color samples are padded into the texture.
    pl_fmt f32 = pl_find_fmt(gpu, PL_FMT_FLOAT, 4, 32, 32, PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!f32 || !(fmt->caps & PL_FMT_CAP_SAMPLEABLE))
    {
        printf("- no suitable f32 fmt, skipping decode tests\n");
        goto error;
    }

    dp = pl_dispatch_create(gpu->log, gpu);
    REQUIRE(dp);

    // Luma test points, as a fraction of the nominal luma range
    static const float points[] = {0.0, 0.25, 0.5, 0.75, 1.0};
    enum
    {
        num_points = PL_ARRAY_SIZE(points)
    };

    pl_tex_destroy(gpu, &src_tex);
    src_tex = pl_tex_create(
        gpu, pl_tex_params(.w = num_points, .h = 1, .format = fmt, .sampleable = true, .host_writable = true, ));

    fbo_tex = pl_tex_create(
        gpu, pl_tex_params(.w = num_points, .h = 1, .format = f32, .renderable = true, .host_readable = true, ));
    if (!fbo_tex)
    {
        goto error;
    }

    static const struct
    {
        int color_depth, bit_shift;
    } encodings[] = {
        {16, 0}, // control: no padding at all
        {12, 0}, // 12-bit LSB-aligned
        {12, 4}, // 12-bit MSB-aligned (e.g. xyz12)
        {10, 0}, // 10-bit LSB-aligned
        {8, 0},  //  8-bit reference
    };

    for (int e = 0; e < PL_ARRAY_SIZE(encodings); ++e)
    {
        const int col = encodings[e].color_depth;
        const int shift = encodings[e].bit_shift;

        for (int l = 0; l < 2; ++l)
        {
            const enum pl_color_levels levels = l ? PL_COLOR_LEVELS_FULL : PL_COLOR_LEVELS_LIMITED;
            const struct pl_color_repr repr0 = {
                .sys = PL_COLOR_SYSTEM_BT_709,
                .levels = levels,
                .bits =
                    {
                        .sample_depth = 16,
                        .color_depth = col,
                        .bit_shift = shift,
                    },
            };
            struct pl_color_repr repr = repr0;

            // Nominal luma range and neutral chroma point, at `col` bits
            const int ylo = levels == PL_COLOR_LEVELS_LIMITED ? 16 << (col - 8) : 0;
            const int yhi = levels == PL_COLOR_LEVELS_LIMITED ? 235 << (col - 8) : (1 << col) - 1;
            const int neutral = 1 << (col - 1);

            uint16_t data[num_points][4];
            float expected[num_points];
            for (int i = 0; i < num_points; ++i)
            {
                // Derive the expectation from the rounded code, not from the
                // fraction, so that the test pins the exact mapping
                const int luma = roundf(ylo + points[i] * (yhi - ylo));
                expected[i] = (float)(luma - ylo) / (yhi - ylo);
                data[i][0] = luma << shift;
                data[i][1] = neutral << shift;
                data[i][2] = neutral << shift;
                data[i][3] = 0xFFFF;
            }

            REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = src_tex, .ptr = data, )));

            pl_shader sh = pl_dispatch_begin(dp);
            pl_shader_sample_direct(sh, pl_sample_src(.tex = src_tex));
            pl_shader_decode_color_ex(sh, pl_color_decode_args(.repr = &repr));
            REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo_tex, )));

            float out[num_points][4];
            REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo_tex, .ptr = out, )));

            printf("- %s range, color_depth=%d bit_shift=%d\n", levels == PL_COLOR_LEVELS_FULL ? "full" : "limited",
                   col, shift);

            for (int i = 0; i < num_points; ++i)
            {
                const float r = out[i][0], g = out[i][1], b = out[i][2];
                REQUIRE_FEQ(g, expected[i], 1e-6);
                REQUIRE_FEQ(r, g, 1e-6);
                REQUIRE_FEQ(r, b, 1e-6);
            }

            // The same through the renderer, which normalizes the planes
            // before the decode, and makes up the neutral chroma of a
            // luma-only image itself
            for (int luma_only = 0; luma_only < 2; ++luma_only)
            {
                struct pl_frame src_frame = {
                    .num_planes = 1,
                    .planes = {{
                        .texture = src_tex,
                        .components = luma_only ? 1 : 3,
                        .component_mapping = {0, 1, 2},
                    }},
                    .repr = repr0,
                    .color = pl_color_space_bt709,
                };
                struct pl_frame dst_frame = {
                    .num_planes = 1,
                    .planes = {{
                        .texture = fbo_tex,
                        .components = 3,
                        .component_mapping = {0, 1, 2},
                    }},
                    .repr = pl_color_repr_rgb,
                    .color = pl_color_space_bt709,
                };
                struct pl_render_params params = pl_render_default_params;
                params.dither_params = NULL;
                REQUIRE(pl_render_image(rr, &src_frame, &dst_frame, &params));
                REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
                REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo_tex, .ptr = out, )));

                for (int i = 0; i < num_points; ++i)
                {
                    const float r = out[i][0], g = out[i][1], b = out[i][2];
                    REQUIRE_FEQ(g, expected[i], 1e-6);
                    REQUIRE_FEQ(r, g, 1e-6);
                    REQUIRE_FEQ(r, b, 1e-6);
                }
            }
        }
    }

error:
    pl_dispatch_destroy(&dp);
    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &src_tex);
    pl_tex_destroy(gpu, &lsb_tex);
    pl_tex_destroy(gpu, &msb_tex);
    pl_tex_destroy(gpu, &fbo_tex);
}

// The deband grain is relative to the reference white of the image. An SDR
// signal peaks at its white, whatever luminance that is tagged with, so the
// grain must not depend on it. An HDR signal gets the grain scaled down by its
// peak relative to the reference white.
static void pl_render_deband_tests(pl_gpu gpu)
{
    pl_renderer rr = NULL;
    pl_tex src_tex = NULL, fbo = NULL;
    printf("pl_render_deband_tests:\n");

    pl_fmt fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 4, 32, 32, PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!fmt)
    {
        printf("- no suitable f32 fmt, skipping\n");
        return;
    }

    enum
    {
        width = 64,
        height = 64
    };
    static const float gray = 0.5f;

    // No alpha, the image is not to be blended against anything
    static float src_data[height][width][4];
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            for (int c = 0; c < 3; ++c)
            {
                src_data[y][x][c] = gray;
            }
        }
    }

    struct pl_plane src_plane = {0};
    struct pl_plane_data src_pdata = {
        .type = PL_FMT_FLOAT,
        .width = width,
        .height = height,
        .component_size = {32, 32, 32},
        .component_map = {0, 1, 2},
        .pixel_stride = 4 * sizeof(float),
        .pixels = src_data,
    };
    if (!pl_upload_plane(gpu, &src_plane, &src_tex, &src_pdata))
    {
        goto error;
    }

    fbo = pl_tex_create(
        gpu, pl_tex_params(.w = width, .h = height, .format = fmt, .renderable = true, .host_readable = true, ));
    if (!fbo)
    {
        goto error;
    }

    rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);

    static const struct
    {
        enum pl_color_transfer trc;
        float image_luma, target_luma; // tagged peak in cd/m^2, 0 if untagged
        float scale;                   // expected grain, 1 is the configured one
    } tests[] = {
        {PL_COLOR_TRC_SRGB, 0, 0, 1.0f},
        {PL_COLOR_TRC_SRGB, 0, 100, 1.0f},
        {PL_COLOR_TRC_SRGB, 80, 0, 1.0f},
        {PL_COLOR_TRC_SRGB, 480, 480, 1.0f},
        {PL_COLOR_TRC_BT_1886, 100, 0, 1.0f},
        {PL_COLOR_TRC_GAMMA22, 300, 300, 1.0f},
        {PL_COLOR_TRC_LINEAR, 80, 0, 1.0f},
        {PL_COLOR_TRC_PQ, 0, 0, PL_COLOR_SDR_WHITE / 10000},
        {PL_COLOR_TRC_PQ, 1000, 1000, PL_COLOR_SDR_WHITE / 1000},
        {PL_COLOR_TRC_HLG, 0, 0, PL_COLOR_SDR_WHITE / PL_COLOR_HLG_PEAK},
        {PL_COLOR_TRC_HLG, 400, 400, PL_COLOR_SDR_WHITE / 400},
    };

    // Peak to peak amplitude of the grain. The grain is configured to come
    // out the same in every test, so that they are equally precise.
    static const float amplitude = 0.2f;

    for (int i = 0; i < PL_ARRAY_SIZE(tests); ++i)
    {
        struct pl_frame image = {
            .num_planes = 1,
            .planes = {src_plane},
            .repr = pl_color_repr_rgb,
            .color =
                {
                    .primaries = PL_COLOR_PRIM_BT_709,
                    .transfer = tests[i].trc,
                    .hdr.max_luma = tests[i].image_luma,
                },
        };

        // Same color space, to get the image out the way it went in
        struct pl_frame target = {
            .num_planes = 1,
            .planes = {{
                .texture = fbo,
                .components = 3,
                .component_mapping = {0, 1, 2},
            }},
            .repr = pl_color_repr_rgb,
            .color = image.color,
        };
        target.color.hdr.max_luma = tests[i].target_luma;

        struct pl_deband_params deband = pl_deband_default_params;
        deband.grain = 1000 * amplitude / tests[i].scale;

        printf("- %s image at %g cd/m^2, target at %g cd/m^2\n", pl_color_transfer_name(tests[i].trc),
               tests[i].image_luma, tests[i].target_luma);

        static float out[height][width][4];
        for (int grain = 0; grain < 2; ++grain)
        {
            struct pl_render_params params = {
                .deband_params = grain ? &deband : NULL,
            };
            REQUIRE(pl_render_image(rr, &image, &target, &params));
            REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
            REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));

            float min = gray, max = gray;
            for (int y = 0; y < height; ++y)
            {
                for (int x = 0; x < width; ++x)
                {
                    for (int c = 0; c < 3; ++c)
                    {
                        REQUIRE(isfinite(out[y][x][c]));
                        min = PL_MIN(min, out[y][x][c]);
                        max = PL_MAX(max, out[y][x][c]);
                    }
                }
            }

            if (grain)
            {
                REQUIRE_FEQ((max - min) / amplitude, 1.0, 1e-2);
            }
            else
            {
                REQUIRE_FEQ(min, gray, 1e-6);
                REQUIRE_FEQ(max, gray, 1e-6);
            }
        }
    }

error:
    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &src_tex);
    pl_tex_destroy(gpu, &fbo);
}

static struct pl_hook_res noop_hook(void *priv, const struct pl_hook_params *params)
{
    return (struct pl_hook_res){0};
}

static void pl_ycbcr_tests(pl_gpu gpu)
{
    const int depth = 16;
    struct pl_plane_data data[3];
    for (int i = 0; i < 3; ++i)
    {
        const int sub = i > 0 ? 1 : 0;
        const int width = (323 + sub) >> sub;
        const int height = (255 + sub) >> sub;

        data[i] = (struct pl_plane_data){
            .type = PL_FMT_UNORM,
            .width = width,
            .height = height,
            .component_size = {depth},
            .component_map = {i},
            .pixel_stride = sizeof(uint16_t),
            .row_stride = PL_ALIGN2(width * sizeof(uint16_t), gpu->limits.align_tex_xfer_pitch),
        };
    }

    pl_fmt fmt = pl_plane_find_fmt(gpu, NULL, &data[0]);
    enum pl_fmt_caps caps = PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE;
    if (!fmt || ((fmt->caps & caps) != caps))
    {
        return;
    }

    printf("pl_ycbcr_tests:\nfmt=%s\n", fmt->name);

    pl_renderer rr = pl_renderer_create(gpu->log, gpu);
    if (!rr)
    {
        return;
    }

    pl_tex src_tex[3] = {0};
    pl_tex dst_tex[3] = {0};
    struct pl_frame img = {
        .num_planes = 3,
        .repr = pl_color_repr_hdtv,
        .color = pl_color_space_bt709,
    };

    struct pl_frame target = {
        .num_planes = 3,
        .repr = pl_color_repr_hdtv,
        .color = pl_color_space_bt709,
    };

    uint8_t *src_buffer[3] = {0};
    uint8_t *dst_buffer = NULL;
    for (int i = 0; i < 3; ++i)
    {
        // Generate some arbitrary data for the buffer
        src_buffer[i] = malloc(data[i].height * data[i].row_stride);
        if (!src_buffer[i])
        {
            goto error;
        }

        data[i].pixels = src_buffer[i];
        for (int y = 0; y < data[i].height; ++y)
        {
            for (int x = 0; x < data[i].width; ++x)
            {
                size_t off = y * data[i].row_stride + x * data[i].pixel_stride;
                uint16_t *pixel = (uint16_t *)&src_buffer[i][off];
                int gx = 200 + 100 * i, gy = 300 + 150 * i;
                *pixel = (gx * x) ^ (gy * y); // whatever
            }
        }

        REQUIRE(pl_upload_plane(gpu, &img.planes[i], &src_tex[i], &data[i]));
    }

    // This co-sites chroma pixels with pixels in the RGB image, meaning we
    // get an exact round-trip when sampling both ways. This makes it useful
    // as a test case, even though it's not common in the real world.
    pl_frame_set_chroma_location(&img, PL_CHROMA_TOP_LEFT);

    for (int i = 0; i < 3; ++i)
    {
        dst_tex[i] = pl_tex_create(gpu, &(struct pl_tex_params){
                                            .format = fmt,
                                            .w = data[i].width,
                                            .h = data[i].height,
                                            .renderable = true,
                                            .host_readable = true,
                                            .storable = fmt->caps & PL_FMT_CAP_STORABLE,
                                            .blit_dst = fmt->caps & PL_FMT_CAP_BLITTABLE,
                                        });

        if (!dst_tex[i])
        {
            goto error;
        }

        target.planes[i] = img.planes[i];
        target.planes[i].texture = dst_tex[i];
    }

    REQUIRE(pl_render_image(rr, &img, &target,
                            &(struct pl_render_params){
                                .num_hooks = 1,
                                .hooks = &(const struct pl_hook *){&(struct pl_hook){
                                    // Forces chroma merging, to test the chroma merging code
                                    .stages = PL_HOOK_CHROMA_INPUT,
                                    .hook = noop_hook,
                                }},
                            }));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

    size_t buf_size = data[0].height * data[0].row_stride;
    dst_buffer = malloc(buf_size);
    if (!dst_buffer)
    {
        goto error;
    }

    for (int i = 0; i < 3; ++i)
    {
        memset(dst_buffer, 0xAA, buf_size);
        REQUIRE(pl_tex_download(gpu, &(struct pl_tex_transfer_params){
                                         .tex = dst_tex[i],
                                         .ptr = dst_buffer,
                                         .row_pitch = data[i].row_stride,
                                     }));

        for (int y = 0; y < data[i].height; ++y)
        {
            for (int x = 0; x < data[i].width; ++x)
            {
                size_t off = y * data[i].row_stride + x * data[i].pixel_stride;
                uint16_t *src_pixel = (uint16_t *)&src_buffer[i][off];
                uint16_t *dst_pixel = (uint16_t *)&dst_buffer[off];
                // Test that the dst_pixel is correctly clamped to the
                // legal signal range
                const uint16_t min_val = 16 << (depth - 8);
                const uint16_t max_val = (i ? 240 : 235) << (depth - 8);
                uint16_t src_clamped = PL_CLAMP(*src_pixel, min_val, max_val);
                int diff = abs((int)src_clamped - (int)*dst_pixel);
                REQUIRE_CMP(diff, <=, 150, "d"); // a little over 0.2%
            }
        }
    }

error:
    pl_renderer_destroy(&rr);
    free(dst_buffer);
    for (int i = 0; i < 3; ++i)
    {
        free(src_buffer[i]);
        pl_tex_destroy(gpu, &src_tex[i]);
        pl_tex_destroy(gpu, &dst_tex[i]);
    }
}

static void pl_test_export_import(pl_gpu gpu, enum pl_handle_type handle_type)
{
    printf("pl_test_export_import:\n");
    // Test texture roundtrip

    if (!(gpu->export_caps.tex & handle_type) || !(gpu->import_caps.tex & handle_type))
    {
        goto skip_tex;
    }

    pl_fmt fmt = pl_find_fmt(gpu, PL_FMT_UNORM, 4, 0, 0, PL_FMT_CAP_BLITTABLE);
    if (!fmt || ((handle_type == PL_HANDLE_DMA_BUF) && !fmt->num_modifiers))
    {
        goto skip_tex;
    }

    printf("- testing texture import/export with fmt %s\n", fmt->name);

    pl_tex export = pl_tex_create(gpu, &(struct pl_tex_params){
                                           .w = 32,
                                           .h = 32,
                                           .format = fmt,
                                           .export_handle = handle_type,
                                       });
    REQUIRE(export);
    REQUIRE_HANDLE(export->shared_mem, handle_type);

    pl_tex import = pl_tex_create(gpu, &(struct pl_tex_params){
                                           .w = export->params.w,
                                           .h = export->params.h,
                                           .format = fmt,
                                           .import_handle = handle_type,
                                           .shared_mem = export->shared_mem,
                                       });
    REQUIRE(import);

    pl_tex_destroy(gpu, &import);
    pl_tex_destroy(gpu, &export);

skip_tex:;

    // Test buffer roundtrip

    if (!(gpu->export_caps.buf & handle_type) || !(gpu->import_caps.buf & handle_type))
    {
        return;
    }

    printf("- testing buffer import/export\n");

    pl_buf exp_buf = pl_buf_create(gpu, &(struct pl_buf_params){
                                            .size = 32,
                                            .export_handle = handle_type,
                                        });
    REQUIRE(exp_buf);
    REQUIRE_HANDLE(exp_buf->shared_mem, handle_type);

    pl_buf imp_buf = pl_buf_create(gpu, &(struct pl_buf_params){
                                            .size = 32,
                                            .import_handle = handle_type,
                                            .shared_mem = exp_buf->shared_mem,
                                        });
    REQUIRE(imp_buf);

    pl_buf_destroy(gpu, &imp_buf);
    pl_buf_destroy(gpu, &exp_buf);
}

static void pl_test_host_ptr(pl_gpu gpu)
{
    if (!(gpu->import_caps.buf & PL_HANDLE_HOST_PTR))
    {
        return;
    }

    printf("pl_test_host_ptr:\n");

#ifdef __unix__

    printf("- testing host ptr\n");
    REQUIRE(gpu->limits.max_mapped_size);

    const size_t size = 2 << 20;
    const size_t offset = 2 << 10;
    const size_t slice = 2 << 16;

    uint8_t *data = aligned_alloc(0x1000, size);
    for (int i = 0; i < size; ++i)
    {
        data[i] = (uint8_t)i;
    }

    pl_buf buf = pl_buf_create(gpu, &(struct pl_buf_params){
                                        .size = slice,
                                        .import_handle = PL_HANDLE_HOST_PTR,
                                        .shared_mem =
                                            {
                                                .handle.ptr = data,
                                                .size = size,
                                                .offset = offset,
                                            },
                                        .host_mapped = true,
                                    });

    REQUIRE(buf);
    REQUIRE_MEMEQ(data + offset, buf->data, slice);

    pl_buf_destroy(gpu, &buf);
    free(data);

#endif // unix
}

// At 1:1 scale, the renderer drops sub-pixel offsets from the source crop,
// so these must round to the nearest pixel. In particular, float error just
// below a whole pixel must not shift the image by an entire pixel.
static void pl_render_offset_tests(pl_gpu gpu)
{
    pl_fmt fmt = pl_find_named_fmt(gpu, "rgba8");
    if (!fmt || !(fmt->caps & PL_FMT_CAP_RENDERABLE) || !(fmt->caps & PL_FMT_CAP_HOST_READABLE))
    {
        return;
    }

    enum
    {
        W = 16,
        N = 8
    };
    uint8_t data[W * 4];
    for (int x = 0; x < W; ++x)
    {
        data[x * 4 + 0] = x * 16;
        data[x * 4 + 1] = 255 - x * 16;
        data[x * 4 + 2] = 0;
        data[x * 4 + 3] = 255;
    }

    pl_tex src =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = 1, .format = fmt, .sampleable = true, .initial_data = data, ));
    pl_tex dst =
        pl_tex_create(gpu, pl_tex_params(.w = N, .h = 1, .format = fmt, .renderable = true, .host_readable = true, ));
    REQUIRE(src && dst);
    pl_renderer rr = pl_renderer_create(gpu->log, gpu);

    static const float offsets[] = {3.99999976f, 4.0f, 3.6f, 4.4f};
    for (int i = 0; i < PL_ARRAY_SIZE(offsets); ++i)
    {
        const float x0 = offsets[i];
        printf("- testing source crop offset %.8f at 1:1 scale\n", x0);
        struct pl_frame image = {
            .num_planes = 1,
            .planes[0] = {.texture = src, .components = 4, .component_mapping = {0, 1, 2, 3}},
            .repr = pl_color_repr_rgb,
            .color = pl_color_space_srgb,
            .crop = {x0, 0, x0 + N, 1},
        };
        struct pl_frame target = image;
        target.planes[0].texture = dst;
        target.crop = (pl_rect2df){0, 0, N, 1};

        REQUIRE(pl_render_image(rr, &image, &target, &pl_render_fast_params));
        uint8_t out[N * 4];
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = dst, .ptr = out)));
        for (int x = 0; x < N; ++x)
        {
            // Expect texel 4 + x, the nearest to every offset tested
            REQUIRE_CMP(abs(out[x * 4 + 0] - data[(4 + x) * 4 + 0]), <=, 1, "d");
            REQUIRE_CMP(abs(out[x * 4 + 1] - data[(4 + x) * 4 + 1]), <=, 1, "d");
        }
    }

    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &src);
    pl_tex_destroy(gpu, &dst);
}

#ifdef PL_HAVE_DOVI

// The composer of ETSI GS CCM 001 V1.1.1 clause 5.4, in its integer arithmetic
struct dovi_ref_curve
{
    int num_pivots;
    int pivots[9];
    int mapping_idc[8]; // 0: polynomial, 1: MMR
    int poly_order[8];
    int64_t poly_coef[8][3];
    int mmr_order[8];
    int64_t mmr_constant[8];
    int64_t mmr_coef[8][3][7];
};

struct dovi_ref
{
    int bl_bit_depth, el_bit_depth, coef_log2_denom;
    struct dovi_ref_curve curve[3];
    struct
    {
        int offset;
        int64_t slope, threshold, hdr_in_max;
    } nlq[3];
};

// 5.4.2.2, taking the last piece for a sample at or above the last pivot
static int dovi_ref_piece(const struct dovi_ref_curve *cv, int s)
{
    for (int i = 0; i < cv->num_pivots - 1; ++i)
    {
        if (s < cv->pivots[i + 1])
        {
            return i;
        }
    }
    return cv->num_pivots - 2;
}

static int64_t dovi_ref_clamp(const struct dovi_ref_curve *cv, int s)
{
    return PL_CLAMP(s, cv->pivots[0], cv->pivots[cv->num_pivots - 1]);
}

// 5.4.2.3.2
static int64_t dovi_ref_poly(const struct dovi_ref *ref, int cmp, int piece, int s)
{
    const struct dovi_ref_curve *cv = &ref->curve[cmp];
    const int64_t sc = dovi_ref_clamp(cv, s);
    int64_t ss = 1, vv = 0;
    int shift = 20;
    for (int i = 0; i <= cv->poly_order[piece]; ++i)
    {
        vv += cv->poly_coef[piece][i] * (ss << shift);
        ss *= sc;
        shift -= ref->bl_bit_depth;
    }
    vv = PL_MAX(vv, 0);
    return PL_MIN(vv >> (4 + ref->coef_log2_denom), 0xffff);
}

// 5.4.2.3.3, with the luma of the sample itself as the down-sampled luma
static int64_t dovi_ref_mmr(const struct dovi_ref *ref, int cmp, int piece, const int sample[3])
{
    const struct dovi_ref_curve *cv = &ref->curve[cmp];
    const int n = ref->bl_bit_depth;
    int64_t s[3];
    for (int c = 0; c < 3; ++c)
    {
        s[c] = dovi_ref_clamp(&ref->curve[c], sample[c]);
    }

    int64_t tt[22];
    tt[0] = 1 << 20;
    tt[1] = s[0] << (20 - n);
    tt[2] = s[1] << (20 - n);
    tt[3] = s[2] << (20 - n);
    tt[4] = (s[0] * s[1]) << (20 - 2 * n);
    tt[5] = (s[0] * s[2]) << (20 - 2 * n);
    tt[6] = (s[1] * s[2]) << (20 - 2 * n);
    tt[7] = (tt[4] * tt[3]) >> 20;
    tt[8] = (s[0] * s[0]) << (20 - 2 * n);
    tt[9] = (s[1] * s[1]) << (20 - 2 * n);
    tt[10] = (s[2] * s[2]) << (20 - 2 * n);
    tt[11] = (tt[4] * tt[4]) >> 20;
    tt[12] = (tt[5] * tt[5]) >> 20;
    tt[13] = (tt[6] * tt[6]) >> 20;
    tt[14] = (tt[7] * tt[7]) >> 20;
    tt[15] = (tt[1] * tt[8]) >> 20;
    tt[16] = (tt[2] * tt[9]) >> 20;
    tt[17] = (tt[3] * tt[10]) >> 20;
    tt[18] = (tt[4] * tt[11]) >> 20;
    tt[19] = (tt[5] * tt[12]) >> 20;
    tt[20] = (tt[6] * tt[13]) >> 20;
    tt[21] = (tt[7] * tt[14]) >> 20;

    int64_t rr = cv->mmr_constant[piece] * tt[0];
    int cnt = 1;
    for (int i = 0; i < cv->mmr_order[piece]; ++i)
    {
        for (int j = 0; j < 7; ++j)
        {
            rr += cv->mmr_coef[piece][i][j] * tt[cnt++];
        }
    }
    rr = PL_MAX(rr, 0);
    return PL_MIN(rr >> (4 + ref->coef_log2_denom), 0xffff);
}

// 5.4.3.2
static int64_t dovi_ref_nlq(const struct dovi_ref *ref, int cmp, int e)
{
    const int64_t T = ref->nlq[cmp].threshold, S = ref->nlq[cmp].slope, R = ref->nlq[cmp].hdr_in_max;
    const int eld = ref->el_bit_depth;
    int64_t rr = e - ref->nlq[cmp].offset;
    if (rr == 0)
    {
        return 0;
    }

    const int64_t sign = rr < 0 ? -1 : 1;
    rr = (2 * rr - sign) * ((int64_t)1 << (10 - eld));
    int64_t dq = rr * S + (T << (10 - eld + 1)) * sign;
    const int64_t RR = R << (10 - eld + 1);
    dq = PL_CLAMP(dq, -RR, RR);

    // arithmetic shift, rounding towards minus infinity
    const int64_t div = (int64_t)1 << (ref->coef_log2_denom - 5 - eld);
    int64_t r = dq / div;
    if (dq % div && (dq < 0))
    {
        --r;
    }
    return r;
}

// The composed signal h of 5.4.3.3 of component `cmp`, before its rounding to
// hdr_bit_depth, as a fraction of 2^16. At an interior pivot the float
// rounding of the sample may select either piece, so both are returned.
static int dovi_ref_compose(const struct dovi_ref *ref, int cmp, const int bl[3], int el, double out[2], bool *mmr)
{
    const struct dovi_ref_curve *cv = &ref->curve[cmp];
    const int piece = dovi_ref_piece(cv, bl[cmp]);
    const int64_t r = dovi_ref_nlq(ref, cmp, el);
    int num = 0;
    *mmr = false;
    for (int p = piece; p >= PL_MAX(piece - 1, 0); --p)
    {
        if ((p < piece) && (bl[cmp] != cv->pivots[piece]))
        {
            break;
        }
        int64_t v = cv->mapping_idc[p] ? dovi_ref_mmr(ref, cmp, p, bl) : dovi_ref_poly(ref, cmp, p, bl[cmp]);
        *mmr |= cv->mapping_idc[p] == 1;
        out[num++] = PL_CLAMP((v + r) / 65536.0, 0.0, 1.0);
    }
    return num;
}

// SMPTE ST 2084, relative to 10000 cd/m^2
static double dovi_pq_eotf(double x)
{
    const double m1 = 2610.0 / 16384, m2 = 2523.0 / 32, c1 = 3424.0 / 4096, c2 = 2413.0 / 128, c3 = 2392.0 / 128;
    const double y = pow(PL_CLAMP(x, 0.0, 1.0), 1.0 / m2);
    return pow(fmax(y - c1, 0.0) / (c2 - c3 * y), 1.0 / m1);
}

static double dovi_pq_oetf(double lin)
{
    const double m1 = 2610.0 / 16384, m2 = 2523.0 / 32, c1 = 3424.0 / 4096, c2 = 2413.0 / 128, c3 = 2392.0 / 128;
    const double y = pow(fmax(lin, 0.0), m1);
    return pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
}

// The decoding of the composed signal by pl_shader_decode_color: the PQ EOTF,
// the matrix `mat` and the PQ OETF
static void dovi_ref_decode(const pl_matrix3x3 *mat, const double h[3], double out[3])
{
    double lin[3];
    for (int c = 0; c < 3; ++c)
    {
        lin[c] = dovi_pq_eotf(h[c]);
    }
    for (int c = 0; c < 3; ++c)
    {
        double sum = 0.0;
        for (int k = 0; k < 3; ++k)
        {
            sum += mat->m[c][k] * lin[k];
        }
        out[c] = dovi_pq_oetf(sum);
    }
}

#define Q23(x) ((int64_t)llround((x) * (double)(1 << 23)))

// Mappings of all kinds, with pivots inside the code range and a residual
// bound that bites often (luma), at the largest codes only (Cr) or never (Cb),
// given for 10-bit codes and shifted down for 8-bit ones
static void dovi_test_ref(int depth, struct dovi_ref *ref)
{
    const int sh = 10 - depth;
    *ref = (struct dovi_ref){
        .bl_bit_depth = depth,
        .el_bit_depth = depth,
        .coef_log2_denom = 23,
        .curve =
            {
                {
                    .num_pivots = 5,
                    .pivots = {64 >> sh, 128 >> sh, 300 >> sh, 700 >> sh, 940 >> sh},
                    .mapping_idc = {0, 0, 0, 0},
                    .poly_order = {1, 2, 2, 1},
                    .poly_coef =
                        {
                            {Q23(0.02), Q23(0.9), 0},
                            {Q23(-0.05), Q23(1.6), Q23(-1.2)},
                            {Q23(0.157), Q23(0.636), Q23(-0.113)},
                            {Q23(-0.3), Q23(1.5), 0},
                        },
                },
                {
                    .num_pivots = 3,
                    .pivots = {0, 512 >> sh, 1023 >> sh},
                    .mapping_idc = {1, 1},
                    .mmr_order = {2, 3},
                    .mmr_constant = {Q23(0.3), Q23(0.2)},
                    .mmr_coef =
                        {
                            {
                                {Q23(0.35), Q23(0.6), Q23(0.08), Q23(-0.45), Q23(-0.2), Q23(-0.3), Q23(0.25)},
                                {Q23(-0.12), Q23(-0.4), Q23(-0.05), Q23(0.3), Q23(0.2), Q23(0.15), Q23(-0.3)},
                            },
                            {
                                {Q23(0.3), Q23(0.5), Q23(0.2), Q23(-0.3), Q23(-0.25), Q23(0.1), Q23(0.15)},
                                {Q23(-0.1), Q23(-0.2), Q23(-0.15), Q23(0.25), Q23(0.2), Q23(-0.05), Q23(-0.1)},
                                {Q23(0.12), Q23(0.08), Q23(0.1), Q23(-0.15), Q23(-0.1), Q23(0.05), Q23(0.2)},
                            },
                        },
                },
                {
                    .num_pivots = 3,
                    .pivots = {0, 400 >> sh, 1023 >> sh},
                    .mapping_idc = {0, 1},
                    .poly_order = {2},
                    .poly_coef = {{Q23(0.5), Q23(0.3), Q23(-0.2)}},
                    .mmr_order = {0, 1},
                    .mmr_constant = {0, Q23(0.1)},
                    .mmr_coef =
                        {
                            {{0}},
                            {{Q23(0.2), Q23(0.45), Q23(0.35), Q23(-0.15), Q23(0.1), Q23(-0.3), Q23(0.5)}},
                        },
                },
            },
        .nlq =
            {
                {.offset = 512 >> sh, .slope = 1 << 15, .threshold = 1 << 13, .hdr_in_max = 1 << 17},
                {.offset = 512 >> sh, .slope = 3 << 13, .threshold = 1 << 12, .hdr_in_max = 1 << 19},
                {.offset = 512 >> sh, .slope = 5 << 12, .threshold = 0, .hdr_in_max = 1 << 16},
            },
    };
}

// The same metadata as pl_map_dovi_metadata() makes of an RPU, with the
// inverse of the LMS to RGB matrix of pl_shader_decode_color as the RGB to
// LMS matrix, so that the decoding returns the composed signal up to the
// float rounding of their product, which is returned in `mat`
static void dovi_test_metadata(const struct dovi_ref *ref, struct pl_dovi_metadata *out, pl_matrix3x3 *mat)
{
    const double coef = ldexp(1.0, -ref->coef_log2_denom);
    const double pivot = ldexp(1.0, -ref->bl_bit_depth);

    const pl_matrix3x3 lms2rgb = {{
        {3.064396767855625, -2.165961226711146, 0.1015574148869036},
        {-0.65613130540261551, 1.7855694129834121, -0.12943951030147041},
        {0.017360633500538487, -0.047244531564539943, 1.0298894699757705},
    }};
    pl_matrix3x3 rgb2lms = lms2rgb;
    pl_matrix3x3_invert(&rgb2lms);
    *mat = lms2rgb;
    pl_matrix3x3_mul(mat, &rgb2lms);

    *out = (struct pl_dovi_metadata){
        .nonlinear = pl_matrix3x3_identity,
        .linear = rgb2lms,
        .nlq_active = true,
    };

    for (int c = 0; c < 3; ++c)
    {
        const struct dovi_ref_curve *cv = &ref->curve[c];
        struct pl_reshape_data *comp = &out->comp[c];
        comp->num_pivots = cv->num_pivots;
        for (int i = 0; i < cv->num_pivots; ++i)
        {
            comp->pivots[i] = pivot * cv->pivots[i];
        }
        for (int i = 0; i < cv->num_pivots - 1; ++i)
        {
            comp->method[i] = cv->mapping_idc[i];
            if (cv->mapping_idc[i] == 0)
            {
                for (int k = 0; k <= cv->poly_order[i]; ++k)
                {
                    comp->poly_coeffs[i][k] = coef * cv->poly_coef[i][k];
                }
            }
            else
            {
                comp->mmr_order[i] = cv->mmr_order[i];
                comp->mmr_constant[i] = coef * cv->mmr_constant[i];
                for (int j = 0; j < cv->mmr_order[i]; ++j)
                {
                    for (int k = 0; k < 7; ++k)
                    {
                        comp->mmr_coeffs[i][j][k] = coef * cv->mmr_coef[i][j][k];
                    }
                }
            }
        }

        out->nlq[c].offset = ref->nlq[c].offset;
        out->nlq[c].deadzone_slope = coef * ref->nlq[c].slope;
        out->nlq[c].deadzone_threshold = coef * ref->nlq[c].threshold;
        out->nlq[c].hdr_in_max = coef * ref->nlq[c].hdr_in_max;
    }
}

// Every luma code, with chroma and enhancement layer codes that differ per
// sample, the latter on both sides of the offset and at it
static void dovi_test_codes(int x, int y, int depth, int offset, int bl[3], int el[3])
{
    const int max = (1 << depth) - 1;
    bl[0] = x;
    bl[1] = (x * 7 + y * 131) & max;
    bl[2] = (x * 13 + y * 257 + 100) & max;
    el[0] = PL_CLAMP(offset + (x + y) % 61 - 30, 0, max);
    el[1] = PL_CLAMP(offset + (x * 3 + y) % 23 - 11, 0, max);
    el[2] = PL_CLAMP(offset + (x * 5 + y * 7) % 9 - 4, 0, max);
}

static void pl_dovi_tests(pl_gpu gpu)
{
    pl_fmt fbo_fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 4, 32, 32, PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!fbo_fmt)
    {
        return;
    }
    pl_fmt f32_fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 4, 32, 32, PL_FMT_CAP_SAMPLEABLE);
    printf("pl_dovi_tests:\n");

    pl_dispatch dp = pl_dispatch_create(gpu->log, gpu);
    REQUIRE(dp);

    static const struct
    {
        int depth, tex_bits, shift;
        enum pl_color_levels levels;
        bool normalized; // by the renderer, into a float texture
    } variants[] = {
        {10, 16, 0, PL_COLOR_LEVELS_FULL},       {10, 16, 0, PL_COLOR_LEVELS_LIMITED},
        {10, 16, 6, PL_COLOR_LEVELS_LIMITED},    {8, 8, 0, PL_COLOR_LEVELS_FULL},
        {8, 16, 0, PL_COLOR_LEVELS_LIMITED},     {8, 16, 8, PL_COLOR_LEVELS_FULL},
        {10, 16, 0, PL_COLOR_LEVELS_FULL, true}, {10, 16, 6, PL_COLOR_LEVELS_LIMITED, true},
        {8, 16, 8, PL_COLOR_LEVELS_FULL, true},
    };

    for (int i = 0; i < PL_ARRAY_SIZE(variants); ++i)
    {
        const int depth = variants[i].depth, tex_bits = variants[i].tex_bits, shift = variants[i].shift;
        const bool normalized = variants[i].normalized;
        pl_fmt tex_fmt = pl_find_fmt(gpu, PL_FMT_UNORM, 4, tex_bits, tex_bits, PL_FMT_CAP_SAMPLEABLE);
        if (!tex_fmt || (normalized && !f32_fmt))
        {
            printf("- no %d-bit texture format, skipping\n", tex_fmt ? 32 : tex_bits);
            continue;
        }

        struct dovi_ref ref;
        dovi_test_ref(depth, &ref);
        struct pl_dovi_metadata meta;
        pl_matrix3x3 mat;
        dovi_test_metadata(&ref, &meta, &mat);

        struct pl_color_repr repr = {
            .sys = PL_COLOR_SYSTEM_DOLBYVISION,
            .levels = variants[i].levels,
            .dovi = &meta,
            .bits =
                {
                    .sample_depth = tex_bits,
                    .color_depth = depth,
                    .bit_shift = shift,
                },
        };

        // The renderer normalizes every plane before the decode
        const float norm = normalized ? pl_color_repr_normalize(&repr) : 1.0f;
        if (normalized)
        {
            REQUIRE_CMP(repr.bits.sample_depth, ==, depth, "d");
        }

        const int W = 1 << depth, H = 8;
        uint16_t *bl_data = malloc(W * H * 4 * sizeof(uint16_t));
        uint16_t *el_data = malloc(W * H * 4 * sizeof(uint16_t));
        float *bl_float = malloc(W * H * 4 * sizeof(float));
        uint8_t *bl_data8 = (uint8_t *)bl_data, *el_data8 = (uint8_t *)el_data;
        REQUIRE(bl_data && el_data && bl_float);
        for (int y = 0; y < H; ++y)
        {
            for (int x = 0; x < W; ++x)
            {
                int bl[3], el[3];
                dovi_test_codes(x, y, depth, ref.nlq[0].offset, bl, el);
                for (int c = 0; c < 4; ++c)
                {
                    const int bv = c < 3 ? bl[c] << shift : 0, ev = c < 3 ? el[c] << shift : 0;
                    if (tex_bits == 16)
                    {
                        bl_data[(y * W + x) * 4 + c] = bv;
                        el_data[(y * W + x) * 4 + c] = ev;
                    }
                    else
                    {
                        bl_data8[(y * W + x) * 4 + c] = bv;
                        el_data8[(y * W + x) * 4 + c] = ev;
                    }
                    bl_float[(y * W + x) * 4 + c] = norm * bv / (float)((1 << tex_bits) - 1);
                }
            }
        }

        pl_tex bl_tex = pl_tex_create(
            gpu, pl_tex_params(.format = normalized ? f32_fmt : tex_fmt, .w = W, .h = H, .sampleable = true,
                               .initial_data = normalized ? (void *)bl_float : (void *)bl_data, ));
        pl_tex el_tex = pl_tex_create(
            gpu, pl_tex_params(.format = tex_fmt, .w = W, .h = H, .sampleable = true, .initial_data = el_data, ));
        pl_tex fbo = pl_tex_create(
            gpu, pl_tex_params(.format = fbo_fmt, .w = W, .h = H, .renderable = true, .host_readable = true, ));
        REQUIRE(bl_tex && el_tex && fbo);

        // The enhancement layer sub-shader returns the EL codes
        pl_shader el_sh = pl_dispatch_begin_ex(dp, true);
        pl_shader_sample_nearest(el_sh, pl_sample_src(.tex = el_tex, .scale = ldexpf((1 << tex_bits) - 1, -shift), ));

        pl_shader sh = pl_dispatch_begin_ex(dp, true);
        pl_shader_sample_nearest(sh, pl_sample_src(.tex = bl_tex));
        pl_shader_decode_color_ex(sh, pl_color_decode_args(.repr = &repr, .enhancement_layer = el_sh, ));
        pl_dispatch_abort(dp, &el_sh);
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));

        float *out = malloc(W * H * 4 * sizeof(float));
        REQUIRE(out);
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));

        // The specification truncates the mapped signal and the residual to
        // integers of 2^16 and the MMR terms to 2^20, the shader does not
        int bad = 0;
        double max_err = 0.0;
        for (int y = 0; y < H; ++y)
        {
            for (int x = 0; x < W; ++x)
            {
                int bl[3], el[3], num[3];
                double h[3][2];
                bool mmr[3];
                dovi_test_codes(x, y, depth, ref.nlq[0].offset, bl, el);
                for (int c = 0; c < 3; ++c)
                {
                    num[c] = dovi_ref_compose(&ref, c, bl, el[c], h[c], &mmr[c]);
                }

                // The closest of the decodings of all candidate signals
                double err[3] = {INFINITY, INFINITY, INFINITY};
                for (int k = 0; k < num[0] * num[1] * num[2]; ++k)
                {
                    const double hk[3] = {
                        h[0][k % num[0]],
                        h[1][k / num[0] % num[1]],
                        h[2][k / num[0] / num[1]],
                    };
                    double expect[3];
                    dovi_ref_decode(&mat, hk, expect);
                    for (int c = 0; c < 3; ++c)
                    {
                        const float got = out[(y * W + x) * 4 + c];
                        err[c] = fmin(err[c], fabs(got - expect[c]));
                    }
                }

                for (int c = 0; c < 3; ++c)
                {
                    const double tol = mmr[c] ? 1e-4 : 5e-5;
                    if (!(err[c] <= tol))
                    {
                        if (bad < 5)
                        {
                            printf("  sample (%d, %d) component %d: codes %d %d %d, "
                                   "EL %d: got %f, expected %f\n",
                                   x, y, c, bl[0], bl[1], bl[2], el[c], out[(y * W + x) * 4 + c], h[c][0]);
                        }
                        ++bad;
                    }
                    max_err = fmax(max_err, err[c]);
                }
            }
        }

        printf("- %d-bit codes in %d-bit textures, shift %d, %s range%s: "
               "max error %.2g\n",
               depth, tex_bits, shift, variants[i].levels == PL_COLOR_LEVELS_FULL ? "full" : "limited",
               normalized ? ", normalized" : "", max_err);
        REQUIRE_CMP(bad, ==, 0, "d");

        free(out);
        free(bl_data);
        free(el_data);
        free(bl_float);
        pl_tex_destroy(gpu, &bl_tex);
        pl_tex_destroy(gpu, &el_tex);
        pl_tex_destroy(gpu, &fbo);
    }

    pl_dispatch_destroy(&dp);
}

#endif // PL_HAVE_DOVI

enum
{
    MOTION_DX = 4,
    MOTION_DY = -2
};

// Content moving by (MOTION_DX, MOTION_DY) from t=0 to t=1
static float motion_pattern(float t, int x, int y)
{
    static const struct
    {
        float lambda, angle, amp;
    } waves[] = {
        {160, 75, 0.08}, {97, 20, 0.06},  {61, 115, 0.05},  {37, 160, 0.04},
        {23, 50, 0.035}, {13, 95, 0.025}, {8.5, 140, 0.02},
    };

    const float px = x - t * MOTION_DX, py = y - t * MOTION_DY;
    float v = 0.5f;
    for (int i = 0; i < PL_ARRAY_SIZE(waves); ++i)
    {
        const float k = 2 * M_PI / waves[i].lambda;
        const float a = waves[i].angle * M_PI / 180;
        v += waves[i].amp * sinf(k * (cosf(a) * px + sinf(a) * py) + i);
    }
    return v;
}

static void pl_motion_tests(pl_gpu gpu)
{
    pl_fmt fmt =
        pl_find_fmt(gpu, PL_FMT_FLOAT, 1, 16, 32, PL_FMT_CAP_LINEAR | PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    pl_fmt flow_fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 4, 16, 32, PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!gpu->glsl.compute || !fmt || !flow_fmt)
    {
        return;
    }
    printf("pl_motion_tests:\n");

    enum
    {
        W = 128,
        H = 128,
        DX = MOTION_DX,
        DY = MOTION_DY
    };
    static float data[H][W], flow[H][W][4];
    struct pl_motion_estimate_frame frame[2];
    for (int i = 0; i < 2; ++i)
    {
        for (int y = 0; y < H; ++y)
        {
            for (int x = 0; x < W; ++x)
            {
                data[y][x] = motion_pattern(i * 1.0f, x, y);
            }
        }

        frame[i] = (struct pl_motion_estimate_frame){
            .tex = pl_tex_create(
                gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .sampleable = true, .initial_data = data, )),
            .sig = i + 1,
            .repr = pl_color_repr_rgb,
            .color = pl_color_space_srgb,
        };
        REQUIRE(frame[i].tex);
    }

    pl_tex fbo =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .renderable = true, .host_readable = true, ));

    pl_tex flow_fbo = pl_tex_create(
        gpu, pl_tex_params(.w = W, .h = H, .format = flow_fmt, .renderable = true, .host_readable = true, ));

    pl_dispatch dp = pl_dispatch_create(gpu->log, gpu);
    pl_shader_obj state = NULL;
    REQUIRE(fbo && flow_fbo && dp);

    for (float scale = 1.0f; scale >= 0.5f; scale /= 2)
    {
        printf("- test pl_motion_estimate (scale %.1f)\n", scale);
        REQUIRE(pl_motion_estimate(pl_motion_estimate_input(.gpu = gpu, .dispatch = dp, .a = frame[0], .b = frame[1],
                                                            .direction = PL_MOTION_BOTH, .state = &state, ),
                                   scale == 1.0f ? &pl_motion_estimate_default_params
                                                 : pl_motion_estimate_params(.scale = scale)));

        float fs_x, fs_y;
        REQUIRE(pl_motion_scale(state, W, H, &fs_x, &fs_y));

        for (int i = 0; i < 2; ++i)
        {
            enum pl_motion_direction dir = i ? PL_MOTION_BACKWARD : PL_MOTION_FORWARD;
            const int dx = i ? -DX : DX, dy = i ? -DY : DY;

            pl_tex flow_tex = pl_motion_get_flow(state, dir);
            REQUIRE(flow_tex);
            const int fw = flow_tex->params.w, fh = flow_tex->params.h;

            pl_shader sh = pl_dispatch_begin(dp);
            pl_shader_sample_direct(sh, pl_sample_src(.tex = flow_tex));
            REQUIRE(pl_dispatch_finish(
                dp, pl_dispatch_params(.shader = &sh, .target = flow_fbo, .rect = {0, 0, fw, fh}, )));
            REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = flow_fbo, .ptr = flow, )));

            for (int y = 0; y < fh; ++y)
            {
                for (int x = 0; x < fw; ++x)
                {
                    REQUIRE_FEQ(flow[y][x][0] * fs_x - dx, 0.0, 0.1 * fs_x);
                    REQUIRE_FEQ(flow[y][x][1] * fs_y - dy, 0.0, 0.1 * fs_y);
                }
            }
        }
    }

    for (enum pl_frame_interp_algo algo = 0; algo < PL_FRAME_INTERP_ALGO_COUNT; ++algo)
    {
        if (algo == PL_FRAME_INTERP_VISUALIZE)
        {
            continue; // not a real interpolation mode
        }

        printf("- test pl_shader_frame_interp algo %d\n", (int)algo);
        pl_shader sh = pl_dispatch_begin(dp);
        REQUIRE(
            pl_shader_frame_interp(sh,
                                   pl_frame_interp_input(.gpu = gpu, .dispatch = dp, .state = &state, .a = frame[0],
                                                         .b = frame[1], .t = 0.5f, .out_color = pl_color_space_srgb, ),
                                   pl_frame_interp_params(.algo = algo)));
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = data, )));

        // The vectors near the edges come from content that leaves the
        // frame, so they are not exact
        for (int y = 2 * abs(DX); y < H - 2 * abs(DX); ++y)
        {
            for (int x = 2 * abs(DX); x < W - 2 * abs(DX); ++x)
            {
                REQUIRE_FEQ(data[y][x], motion_pattern(0.5f, x, y), 1e-3);
            }
        }
    }

    for (enum pl_motion_visualize_mode mode = 0; mode < PL_MOTION_VISUALIZE_MODE_COUNT; ++mode)
    {
        printf("- test pl_shader_frame_interp visualize mode %d\n", (int)mode);
        pl_shader sh = pl_dispatch_begin(dp);
        REQUIRE(
            pl_shader_frame_interp(sh,
                                   pl_frame_interp_input(.gpu = gpu, .dispatch = dp, .state = &state, .a = frame[0],
                                                         .b = frame[1], .t = 0.5f, .out_color = pl_color_space_srgb, ),
                                   pl_frame_interp_params(.algo = PL_FRAME_INTERP_VISUALIZE, .visualize = mode, )));
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    }

    pl_motion_reset(state);
    pl_shader_obj_destroy(&state);
    pl_dispatch_destroy(&dp);
    pl_tex_destroy(gpu, &frame[0].tex);
    pl_tex_destroy(gpu, &frame[1].tex);
    pl_tex_destroy(gpu, &fbo);
    pl_tex_destroy(gpu, &flow_fbo);
}

static void dispatch_count_cb(void *priv, const struct pl_dispatch_info *info)
{
    int *count = priv;
    REQUIRE(info);
    (*count)++;
}

static void pl_shader_helper_tests(pl_gpu gpu)
{
    pl_fmt src_fmt = pl_find_named_fmt(gpu, "rgba8");
    pl_fmt fbo_fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 4, 16, 32,
                                 PL_FMT_CAP_SAMPLEABLE | PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!src_fmt || !fbo_fmt || !(src_fmt->caps & PL_FMT_CAP_SAMPLEABLE))
    {
        return;
    }

    printf("pl_shader_helper_tests:\n");
    enum
    {
        W = 8,
        H = 8
    };
    uint8_t src_px[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            src_px[y][x][0] = (uint8_t)(x * 32);
            src_px[y][x][1] = (uint8_t)(y * 32);
            src_px[y][x][2] = 64;
            src_px[y][x][3] = 255;
        }
    }

    pl_tex src = pl_tex_create(
        gpu, pl_tex_params(.w = W, .h = H, .format = src_fmt, .sampleable = true, .initial_data = src_px, ));
    pl_tex fbo = pl_tex_create(
        gpu, pl_tex_params(.w = W, .h = H, .format = fbo_fmt, .renderable = true, .host_readable = true, ));
    pl_dispatch dp = pl_dispatch_create(gpu->log, gpu);
    REQUIRE(src && fbo && dp);

    float out[H][W][4];
    pl_shader sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = src)));
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    float nearest[H][W][4];
    memcpy(nearest, out, sizeof(out));

    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_oversample(sh, pl_sample_src(.tex = src, .new_w = W, .new_h = H, ), 0.5f));
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            REQUIRE_FEQ(out[y][x][0], nearest[y][x][0], 2e-2);
            REQUIRE_FEQ(out[y][x][1], nearest[y][x][1], 2e-2);
        }
    }

    sh = pl_dispatch_begin(dp);
    pl_shader_distort(sh, src, W, H, pl_distort_params());
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_FEQ(out[H / 2][W / 2][0], nearest[H / 2][W / 2][0], 5e-2);

    float solid[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            solid[y][x][0] = 0.25f;
            solid[y][x][1] = 0.50f;
            solid[y][x][2] = 0.75f;
            solid[y][x][3] = 1.0f;
        }
    }
    pl_tex solid_tex =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = H, .format = fbo_fmt, .sampleable = true, .renderable = true,
                                         .host_readable = true, .initial_data = solid, ));
    REQUIRE(solid_tex);

    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = solid_tex)));
    pl_shader_sigmoidize(sh, NULL);
    pl_shader_unsigmoidize(sh, NULL);
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_FEQ(out[0][0][0], 0.25f, 2e-2);
    REQUIRE_FEQ(out[0][0][1], 0.50f, 2e-2);
    REQUIRE_FEQ(out[0][0][2], 0.75f, 2e-2);

    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = solid_tex)));
    pl_shader_cone_distort(sh, pl_color_space_srgb, &pl_vision_normal);
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_FEQ(out[0][0][0], 0.25f, 3e-2);

    float red[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            red[y][x][0] = 1.0f;
            red[y][x][1] = 0.0f;
            red[y][x][2] = 0.0f;
            red[y][x][3] = 1.0f;
        }
    }
    pl_tex_destroy(gpu, &solid_tex);
    solid_tex =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = H, .format = fbo_fmt, .sampleable = true, .initial_data = red, ));
    REQUIRE(solid_tex);
    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = solid_tex)));
    pl_shader_cone_distort(sh, pl_color_space_srgb, &pl_vision_protanopia);
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE(fabsf(out[0][0][0] - 1.0f) > 1e-2f || fabsf(out[0][0][1]) > 1e-2f);

    pl_fmt linear_fmt = pl_find_fmt(gpu, PL_FMT_UNORM, 4, 8, 0, PL_FMT_CAP_SAMPLEABLE | PL_FMT_CAP_LINEAR);
    if (linear_fmt)
    {
        pl_tex linear_tex = pl_tex_create(
            gpu, pl_tex_params(.w = W, .h = H, .format = linear_fmt, .sampleable = true, .initial_data = src_px, ));
        REQUIRE(linear_tex);
        sh = pl_dispatch_begin(dp);
        REQUIRE(pl_shader_sample_bilinear(sh, pl_sample_src(.tex = linear_tex)));
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        REQUIRE_FEQ(out[H / 2][W / 2][0], nearest[H / 2][W / 2][0], 8e-2);

        sh = pl_dispatch_begin(dp);
        REQUIRE(pl_shader_sample_bicubic(sh, pl_sample_src(.tex = linear_tex)));
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        REQUIRE_FEQ(out[H / 2][W / 2][0], nearest[H / 2][W / 2][0], 1.2e-1);

        sh = pl_dispatch_begin(dp);
        REQUIRE(pl_shader_sample_hermite(sh, pl_sample_src(.tex = linear_tex)));
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        REQUIRE_FEQ(out[H / 2][W / 2][0], nearest[H / 2][W / 2][0], 1.2e-1);

        sh = pl_dispatch_begin(dp);
        REQUIRE(pl_shader_sample_gaussian(sh, pl_sample_src(.tex = linear_tex)));
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        REQUIRE_FEQ(out[H / 2][W / 2][0], nearest[H / 2][W / 2][0], 1.5e-1);

        pl_tex wide = pl_tex_create(
            gpu, pl_tex_params(.w = W * 2, .h = H, .format = fbo_fmt, .renderable = true, .host_readable = true, ));
        REQUIRE(wide);
        float wide_out[H][W * 2][4];
        pl_shader_obj ortho_lut = NULL;
        sh = pl_dispatch_begin(dp);
        REQUIRE(pl_shader_sample_ortho2(sh, pl_sample_src(.tex = linear_tex, .new_w = W * 2, .new_h = H, ),
                                        pl_sample_filter_params(.filter = pl_filter_bilinear, .lut = &ortho_lut, )));
        REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = wide, )));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = wide, .ptr = wide_out, )));
        REQUIRE(isfinite(wide_out[H / 2][W][0]));
        pl_shader_obj_destroy(&ortho_lut);
        pl_tex_destroy(gpu, &wide);
        pl_tex_destroy(gpu, &linear_tex);
    }

    float premul[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            premul[y][x][0] = 0.25f;
            premul[y][x][1] = 0.25f;
            premul[y][x][2] = 0.25f;
            premul[y][x][3] = 0.50f;
        }
    }
    pl_tex premul_tex = pl_tex_create(
        gpu, pl_tex_params(.w = W, .h = H, .format = fbo_fmt, .sampleable = true, .initial_data = premul, ));
    REQUIRE(premul_tex);
    struct pl_color_repr alpha_repr = pl_color_repr_rgb;
    alpha_repr.alpha = PL_ALPHA_PREMULTIPLIED;
    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = premul_tex)));
    pl_shader_set_alpha(sh, &alpha_repr, PL_ALPHA_INDEPENDENT);
    REQUIRE_CMP(alpha_repr.alpha, ==, PL_ALPHA_INDEPENDENT, "d");
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_FEQ(out[0][0][0], 0.50f, 3e-2);
    REQUIRE_FEQ(out[0][0][3], 0.50f, 3e-2);

    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = premul_tex)));
    pl_shader_extract_features(sh, pl_color_space_srgb);
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE(isfinite(out[0][0][0]));

#ifdef PL_HAVE_DOVI
    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = premul_tex)));
    pl_shader_dovi_reshape(sh, &dovi_meta);
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE(isfinite(out[0][0][0]) && isfinite(out[0][0][1]) && isfinite(out[0][0][2]));
#endif

    static const char *identity_lut = "LUT_1D_SIZE 2\n"
                                      "0.0 0.0 0.0\n"
                                      "1.0 1.0 1.0\n";
    struct pl_custom_lut *lut = pl_lut_parse_cube(gpu->log, identity_lut, strlen(identity_lut));
    REQUIRE(lut);
    pl_shader_obj lut_state = NULL;
    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = premul_tex)));
    pl_shader_custom_lut(sh, lut, &lut_state);
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_FEQ(out[0][0][0], 0.25f, 3e-2);
    pl_shader_obj_destroy(&lut_state);
    pl_lut_free(&lut);

    sh = pl_dispatch_begin(dp);
    REQUIRE(!pl_shader_is_failed(sh));
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = premul_tex, .new_w = W, .new_h = H, )));
    int out_w = 0, out_h = 0;
    REQUIRE(!pl_shader_output_size(sh, &out_w, &out_h));
    const struct pl_shader_res *info_res = pl_shader_finalize(sh);
    REQUIRE(info_res && info_res->info);
    pl_shader_info info = pl_shader_info_ref(info_res->info);
    REQUIRE(info);
    REQUIRE_CMP(info->num_steps, >=, 0, "d");
    pl_shader_info_deref(&info);
    REQUIRE(!info);
    pl_dispatch_abort(dp, &sh);

    sh = pl_dispatch_begin(dp);
    pl_shader_deband(sh, pl_sample_src(.tex = premul_tex, ), NULL);
    REQUIRE(pl_shader_output_size(sh, &out_w, &out_h));
    REQUIRE_CMP(out_w, ==, W, "d");
    REQUIRE_CMP(out_h, ==, H, "d");
    pl_dispatch_abort(dp, &sh);

    sh = pl_shader_alloc(gpu->log, pl_shader_params(.gpu = gpu));
    pl_shader_custom_lut(sh, &(struct pl_custom_lut){.size = {2, 2, 0}}, &lut_state);
    REQUIRE(pl_shader_is_failed(sh));
    pl_shader_free(&sh);

    if (gpu->glsl.compute)
    {
        sh = pl_dispatch_begin(dp);
        pl_shader_obj peak_state = NULL;
        REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = premul_tex)));
        if (pl_shader_detect_peak(sh, pl_color_space_srgb, &peak_state, NULL))
        {
            REQUIRE(pl_shader_is_compute(sh));
            REQUIRE(pl_dispatch_compute(dp, pl_dispatch_compute_params(.shader = &sh, .width = W, .height = H, )));
            struct pl_hdr_metadata hdr = {0};
            REQUIRE(pl_get_detected_hdr_metadata(peak_state, &hdr));
            pl_reset_detected_peak(peak_state);
            REQUIRE(!pl_get_detected_hdr_metadata(peak_state, &hdr));
        }
        else
        {
            pl_dispatch_abort(dp, &sh);
        }
        pl_shader_obj_destroy(&peak_state);
    }

    int dispatched = 0;
    pl_dispatch_callback(dp, &dispatched, dispatch_count_cb);
    sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = premul_tex)));
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));
    REQUIRE_CMP(dispatched, ==, 1, "d");
    pl_dispatch_reset_frame(dp);
    pl_dispatch_callback(dp, NULL, NULL);

    pl_tex_destroy(gpu, &premul_tex);
    pl_tex_destroy(gpu, &solid_tex);
    pl_dispatch_destroy(&dp);
    pl_tex_destroy(gpu, &fbo);
    pl_tex_destroy(gpu, &src);
}

static void pl_frame_helper_tests(pl_gpu gpu)
{
    pl_fmt fmt = pl_find_named_fmt(gpu, "rgba8");
    if (!fmt || !(fmt->caps & PL_FMT_CAP_RENDERABLE) || !(fmt->caps & PL_FMT_CAP_HOST_READABLE))
    {
        return;
    }

    printf("pl_frame_helper_tests:\n");
    enum
    {
        W = 16,
        H = 16
    };
    pl_tex tex = create_rgba8(gpu, W, H, NULL, true);
    REQUIRE(tex);
    struct pl_frame frame = rgba8_frame(tex);
    int w, h;
    pl_frame_size(&frame, &w, &h);
    REQUIRE_CMP(w, ==, W, "d");
    REQUIRE_CMP(h, ==, H, "d");
    REQUIRE(!pl_frame_is_cropped(&frame));
    frame.crop = (pl_rect2df){2, 2, 10, 10};
    REQUIRE(pl_frame_is_cropped(&frame));
    frame.crop = (pl_rect2df){0, 0, W, H};

    pl_frame_clear_rgba(gpu, &frame, (float[4]){1.0f, 0.0f, 0.0f, 1.0f});
    uint8_t out[H][W][4];
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = tex, .ptr = out, )));
    REQUIRE_CMP(out[0][0][0], >=, 250, "d");
    REQUIRE_CMP(out[0][0][1], <=, 5, "d");

    const float tiles[2][3] = {{1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
    pl_frame_clear_tiles(gpu, &frame, tiles, 8);
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = tex, .ptr = out, )));
    REQUIRE_CMP(out[0][0][0], >=, 250, "d");
    REQUIRE_CMP(out[0][4][0], <=, 5, "d");

    pl_tex_destroy(gpu, &tex);
}

#ifdef PL_HAVE_LCMS
static void pl_icc_gpu_tests(pl_gpu gpu)
{
    pl_fmt fmt = pl_find_fmt(gpu, PL_FMT_FLOAT, 4, 16, 32,
                             PL_FMT_CAP_SAMPLEABLE | PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!fmt)
    {
        return;
    }

    printf("pl_icc_gpu_tests:\n");
    pl_log log = gpu->log;
    pl_icc_object icc = pl_icc_open(log, &TEST_PROFILE(sRGB_v2_nano_icc), NULL);
    REQUIRE(icc);

    enum
    {
        W = 8,
        H = 8
    };
    float src_px[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            src_px[y][x][0] = 0.2f + 0.05f * x;
            src_px[y][x][1] = 0.3f;
            src_px[y][x][2] = 0.4f;
            src_px[y][x][3] = 1.0f;
        }
    }

    pl_tex src =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .sampleable = true, .initial_data = src_px, ));
    pl_tex fbo =
        pl_tex_create(gpu, pl_tex_params(.w = W, .h = H, .format = fmt, .renderable = true, .host_readable = true, ));
    pl_dispatch dp = pl_dispatch_create(log, gpu);
    REQUIRE(src && fbo && dp);

    pl_shader_obj lut = NULL;
    struct pl_color_space csp;
    pl_shader sh = pl_dispatch_begin(dp);
    REQUIRE(pl_shader_sample_nearest(sh, pl_sample_src(.tex = src)));
    pl_icc_decode(sh, icc, &lut, &csp);
    pl_icc_encode(sh, icc, &lut);
    REQUIRE(pl_dispatch_finish(dp, pl_dispatch_params(.shader = &sh, .target = fbo, )));

    float out[H][W][4];
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_FEQ(out[2][2][0], src_px[2][2][0], 5e-2);
    REQUIRE_FEQ(out[2][2][1], src_px[2][2][1], 5e-2);
    REQUIRE_FEQ(out[2][2][2], src_px[2][2][2], 5e-2);

    pl_shader_obj_destroy(&lut);
    pl_dispatch_destroy(&dp);
    pl_tex_destroy(gpu, &fbo);
    pl_tex_destroy(gpu, &src);
    pl_icc_close(&icc);
}
#endif

static void pl_render_feature_pixel_tests(pl_gpu gpu)
{
    pl_fmt fmt = pl_find_named_fmt(gpu, "rgba8");
    if (!fmt || !(fmt->caps & PL_FMT_CAP_RENDERABLE) || !(fmt->caps & PL_FMT_CAP_HOST_READABLE))
    {
        return;
    }

    printf("pl_render_feature_pixel_tests:\n");
    enum
    {
        W = 16,
        H = 16
    };

    uint8_t gray[H][W][4];
    uint8_t black[H][W][4] = {0};
    uint8_t white[H][W][4];
    uint8_t out[H][W][4];
    uint8_t out_b[H][W][4];
    memset(white, 255, sizeof(white));
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            gray[y][x][0] = gray[y][x][1] = gray[y][x][2] = 180;
            gray[y][x][3] = 255;
            black[y][x][3] = 255;
        }
    }

    pl_tex tex_gray = create_rgba8(gpu, W, H, gray, false);
    pl_tex tex_black = create_rgba8(gpu, W, H, black, false);
    pl_tex tex_white = create_rgba8(gpu, W, H, white, false);
    pl_tex fbo = create_rgba8(gpu, W, H, NULL, true);
    if (!tex_gray || !tex_black || !tex_white || !fbo)
    {
        pl_tex_destroy(gpu, &tex_gray);
        pl_tex_destroy(gpu, &tex_black);
        pl_tex_destroy(gpu, &tex_white);
        pl_tex_destroy(gpu, &fbo);
        return;
    }

    pl_renderer rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);
    struct pl_render_params params = pl_render_default_params;
    params.dither_params = NULL;

    struct pl_frame image = rgba8_frame(tex_gray);
    struct pl_frame target = rgba8_frame(fbo);
    image.color = pl_color_space_srgb;
    target.color = pl_color_space_srgb;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));

    image.color = pl_color_space_hdr10;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out_b, )));
    int hdr_delta = 0;
    for (int i = 0; i < W * H * 4; i += 4)
    {
        hdr_delta = PL_MAX(hdr_delta, abs((int)*(&out[0][0][0] + i) - (int)*(&out_b[0][0][0] + i)));
    }
    REQUIRE_CMP(hdr_delta, >=, 8, "d");

    if (gpu->glsl.compute)
    {
        struct pl_hdr_metadata hdr;
        bool got = false;
        for (int i = 0; i < 8 && !got; ++i)
        {
            REQUIRE(pl_render_image(rr, &image, &target, &params));
            got = pl_renderer_get_hdr_metadata(rr, &hdr);
        }
        REQUIRE(got);
        REQUIRE(hdr.max_pq_y > 0.0f);
    }

    pl_renderer_flush_cache(rr);
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    pl_renderer_reset(rr);
    REQUIRE(pl_render_image(rr, &image, &target, &params));

    image = rgba8_frame(tex_gray);
    image.color = linear_csp;
    target.color = linear_csp;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));

    image.film_grain.type = PL_FILM_GRAIN_AV1;
    image.film_grain.params.av1 = av1_grain_data;
    image.film_grain.seed = 1;
    REQUIRE(pl_needs_film_grain(pl_film_grain_params(.data = image.film_grain, .repr = &image.repr, .components = 3,
                                                     .component_mapping = {0, 1, 2}, )));
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out_b, )));
    int grain_changed = 0;
    int grain_sum = 0;
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            grain_sum += out_b[y][x][0];
            if (out_b[y][x][0] != out[y][x][0])
            {
                grain_changed++;
            }
        }
    }
    REQUIRE_CMP(grain_changed, >, 0, "d");
    REQUIRE_CMP(abs(grain_sum / (W * H) - 180), <=, 24, "d");

    image = rgba8_frame(tex_black);
    image.color = linear_csp;
    struct pl_overlay_part part = {
        .src = {0, 0, W, H},
        .dst = {4, 4, 8, 8},
    };
    struct pl_overlay overlay = {
        .tex = tex_white,
        .mode = PL_OVERLAY_NORMAL,
        .coords = PL_OVERLAY_COORDS_DST_FRAME,
        .repr = pl_color_repr_rgb,
        .color = linear_csp,
        .parts = &part,
        .num_parts = 1,
    };
    target.overlays = &overlay;
    target.num_overlays = 1;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[0][0][0], <=, 2, "d");
    REQUIRE_CMP(out[5][5][0], >=, 250, "d");
    target.overlays = NULL;
    target.num_overlays = 0;

    uint8_t wide[8][16][4];
    for (int y = 0; y < 8; ++y)
    {
        for (int x = 0; x < 16; ++x)
        {
            wide[y][x][0] = x < 8 ? 255 : 0;
            wide[y][x][1] = 0;
            wide[y][x][2] = x < 8 ? 0 : 255;
            wide[y][x][3] = 255;
        }
    }
    pl_tex tex_wide = create_rgba8(gpu, 16, 8, wide, false);
    pl_tex fbo_rot = create_rgba8(gpu, 8, 16, NULL, true);
    REQUIRE(tex_wide && fbo_rot);
    image = rgba8_frame(tex_wide);
    image.color = linear_csp;
    image.rotation = PL_ROTATION_90;
    target = rgba8_frame(fbo_rot);
    target.color = linear_csp;
    REQUIRE(pl_render_image(rr, &image, &target, &pl_render_fast_params));
    uint8_t rot[16][8][4];
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo_rot, .ptr = rot, )));
    REQUIRE(rot[0][0][0] != rot[0][0][2] || rot[15][0][0] != rot[15][0][2]);
    REQUIRE((rot[0][0][0] > 200 && rot[0][0][2] < 50) || (rot[0][0][2] > 200 && rot[0][0][0] < 50) ||
            (rot[15][0][0] > 200 && rot[15][0][2] < 50) || (rot[15][0][2] > 200 && rot[15][0][0] < 50));

    image = rgba8_frame(tex_white);
    image.color = linear_csp;
    target = rgba8_frame(fbo);
    target.color = linear_csp;
    params = pl_render_default_params;
    params.dither_params = NULL;
    params.corner_rounding = 1.0f;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[H / 2][W / 2][0], >=, 250, "d");
    REQUIRE_CMP(out[0][0][0], <, out[H / 2][W / 2][0], "d");

    image = rgba8_frame(tex_gray);
    image.color = linear_csp;
    target = rgba8_frame(fbo);
    target.color = linear_csp;
    params = pl_render_default_params;
    params.dither_params = NULL;
    static const char *identity_lut = "LUT_1D_SIZE 2\n"
                                      "0.0 0.0 0.0\n"
                                      "1.0 1.0 1.0\n";
    struct pl_custom_lut *lut = pl_lut_parse_cube(gpu->log, identity_lut, strlen(identity_lut));
    REQUIRE(lut);
    params.lut = lut;
    params.lut_type = PL_LUT_NATIVE;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(abs((int)out[H / 2][W / 2][0] - 180), <=, 3, "d");
    pl_lut_free(&lut);

    uint8_t gray_half[8][8][4];
    for (int y = 0; y < 8; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            gray_half[y][x][0] = gray_half[y][x][1] = gray_half[y][x][2] = 180;
            gray_half[y][x][3] = 255;
        }
    }
    pl_tex tex_half = create_rgba8(gpu, 8, 8, gray_half, false);
    REQUIRE(tex_half);
    image = rgba8_frame(tex_half);
    image.color = linear_csp;
    params = pl_render_fast_params;
    params.upscaler = &pl_filter_bilinear;
    params.downscaler = &pl_filter_bilinear;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(abs((int)out[H / 2][W / 2][0] - 180), <=, 3, "d");
    params.upscaler = &pl_filter_bicubic;
    params.downscaler = &pl_filter_bicubic;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(abs((int)out[H / 2][W / 2][0] - 180), <=, 6, "d");
    pl_tex_destroy(gpu, &tex_half);

    image = rgba8_frame(tex_white);
    image.color = linear_csp;
    params = pl_render_default_params;
    params.dither_params = NULL;
    params.transparency = 1.0f;
    params.background = PL_CLEAR_COLOR;
    params.background_color[0] = params.background_color[1] = params.background_color[2] = 0.0f;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[H / 2][W / 2][0], <=, 2, "d");

    uint8_t magenta[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            magenta[y][x][0] = 255;
            magenta[y][x][1] = 0;
            magenta[y][x][2] = 255;
            magenta[y][x][3] = 255;
        }
    }
    REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = magenta, )));
    image = rgba8_frame(tex_black);
    image.color = linear_csp;
    target = rgba8_frame(fbo);
    target.color = linear_csp;
    target.crop = (pl_rect2df){4, 4, 12, 12};
    params = pl_render_default_params;
    params.dither_params = NULL;
    params.border = PL_CLEAR_SKIP;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[0][0][0], >=, 250, "d");
    REQUIRE_CMP(out[0][0][2], >=, 250, "d");
    REQUIRE_CMP(out[8][8][0], <=, 2, "d");

    REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = magenta, )));
    params.border = PL_CLEAR_COLOR;
    params.background_color[0] = 1.0f;
    params.background_color[1] = 0.0f;
    params.background_color[2] = 0.0f;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[0][0][0], >=, 250, "d");
    REQUIRE_CMP(out[0][0][1], <=, 2, "d");

    REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = magenta, )));
    params.border = PL_CLEAR_TILES;
    params.tile_size = 8;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE(out[0][0][0] != out[0][4][0] || out[0][0][1] != out[0][4][1]);
    REQUIRE(out[0][0][0] != 255 || out[0][0][2] != 255);

    REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = magenta, )));
    params.border = PL_CLEAR_BLUR;
    params.blur_radius = 4.0f;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[8][8][0], <=, 2, "d");
    REQUIRE(out[0][0][0] < 250 || out[0][0][2] < 250);

    target.crop = (pl_rect2df){0, 0, W, H};
    uint8_t red[H][W][4];
    uint8_t blue[H][W][4];
    for (int y = 0; y < H; ++y)
    {
        for (int x = 0; x < W; ++x)
        {
            red[y][x][0] = 255;
            red[y][x][1] = 0;
            red[y][x][2] = 0;
            red[y][x][3] = 255;
            blue[y][x][0] = 0;
            blue[y][x][1] = 0;
            blue[y][x][2] = 255;
            blue[y][x][3] = 128;
        }
    }
    pl_tex tex_red = create_rgba8(gpu, W, H, red, false);
    pl_tex tex_blue = create_rgba8(gpu, W, H, blue, false);
    REQUIRE(tex_red && tex_blue);
    REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = red, )));
    image = rgba8_frame(tex_blue);
    image.color = linear_csp;
    image.repr.alpha = PL_ALPHA_INDEPENDENT;
    target = rgba8_frame(fbo);
    target.color = linear_csp;
    target.repr.alpha = PL_ALPHA_INDEPENDENT;
    params = pl_render_default_params;
    params.dither_params = NULL;
    params.border = PL_CLEAR_SKIP;
    params.background = PL_CLEAR_SKIP;
    params.blend_params = &pl_alpha_overlay;
    if (fbo->params.format->caps & PL_FMT_CAP_BLENDABLE)
    {
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        REQUIRE_CMP(out[H / 2][W / 2][0], >, 40, "d");
        REQUIRE_CMP(out[H / 2][W / 2][2], >, 40, "d");
    }

    image = rgba8_frame(tex_black);
    image.color = linear_csp;
    struct pl_overlay_part mono_part = {
        .src = {0, 0, W, H},
        .dst = {0, 0, W, H},
        .color = {1.0f, 0.0f, 0.0f, 1.0f},
    };
    struct pl_overlay mono = {
        .tex = tex_white,
        .mode = PL_OVERLAY_MONOCHROME,
        .coords = PL_OVERLAY_COORDS_DST_FRAME,
        .repr = pl_color_repr_rgb,
        .color = linear_csp,
        .parts = &mono_part,
        .num_parts = 1,
    };
    target.overlays = &mono;
    target.num_overlays = 1;
    params = pl_render_default_params;
    params.dither_params = NULL;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[H / 2][W / 2][0], >=, 250, "d");
    REQUIRE_CMP(out[H / 2][W / 2][1], <=, 2, "d");
    target.overlays = NULL;
    target.num_overlays = 0;

    image = rgba8_frame(tex_gray);
    image.color = linear_csp;
    target = rgba8_frame(fbo);
    target.color = linear_csp;
    params = pl_render_default_params;
    params.dither_params = NULL;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    static const struct pl_color_adjustment bright = {
        .brightness = 0.2f,
        .contrast = 1.0f,
        .saturation = 1.0f,
        .gamma = 1.0f,
    };
    params.color_adjustment = &bright;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out_b, )));
    REQUIRE_CMP(out_b[H / 2][W / 2][0], >, out[H / 2][W / 2][0], "d");

    params = pl_render_default_params;
    params.dither_params = NULL;
    params.cone_params = &pl_vision_protanopia;
    image = rgba8_frame(tex_red);
    image.color = linear_csp;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE(out[H / 2][W / 2][0] < 250 || out[H / 2][W / 2][1] > 5);

    image = rgba8_frame(tex_white);
    image.color = linear_csp;
    params = pl_render_default_params;
    params.dither_params = NULL;
    params.edge_feather = 8.0f;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[H / 2][W / 2][0], >=, 250, "d");
    REQUIRE_CMP(out[0][0][0], <, out[H / 2][W / 2][0], "d");

    image = rgba8_frame(tex_white);
    image.color = linear_csp;
    params = pl_render_default_params;
    params.dither_params = NULL;
    params.background_transparency = 1.0f;
    params.background = PL_CLEAR_COLOR;
    params.background_color[0] = params.background_color[1] = params.background_color[2] = 0.0f;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(out[H / 2][W / 2][0], >=, 250, "d");

    image = rgba8_frame(tex_gray);
    image.color = linear_csp;
    params = pl_render_high_quality_params;
    params.dither_params = NULL;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(abs((int)out[H / 2][W / 2][0] - 180), <=, 8, "d");

    params = pl_render_default_params;
    params.dither_params = NULL;
    params.skip_anti_aliasing = true;
    params.disable_linear_scaling = true;
    params.disable_builtin_scalers = true;
    params.correct_subpixel_offsets = true;
    params.disable_dither_gamma_correction = true;
    params.force_low_bit_depth_fbos = true;
    params.antiringing_strength = 0.5f;
    params.plane_upscaler = &pl_filter_bilinear;
    params.plane_downscaler = &pl_filter_bilinear;
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);

    params = pl_render_default_params;
    params.dither_params = NULL;
    params.sigmoid_params = &pl_sigmoid_default_params;
    params.deband_params = &pl_deband_default_params;
    params.color_map_params = &pl_color_map_high_quality_params;
    params.distort_params = &pl_distort_default_params;
    if (gpu->limits.max_ssbo_size)
    {
        params.peak_detect_params = &pl_peak_detect_default_params;
    }
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
    REQUIRE_CMP(abs((int)out[H / 2][W / 2][0] - 180), <=, 16, "d");

    pl_cache rr_cache = pl_cache_create(&pl_cache_default_params);
    REQUIRE(rr_cache);
    pl_gpu_set_cache(gpu, rr_cache);
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    size_t cache_size = pl_renderer_save(rr, NULL);
    REQUIRE(cache_size);
    uint8_t *cache_data = malloc(cache_size);
    REQUIRE(cache_data);
    REQUIRE_CMP(pl_renderer_save(rr, cache_data), ==, cache_size, "zu");
    pl_renderer_load(rr, cache_data);
    free(cache_data);
    REQUIRE(pl_render_image(rr, &image, &target, &params));
    pl_gpu_set_cache(gpu, NULL);
    pl_cache_destroy(&rr_cache);

    if (gpu->glsl.compute)
    {
        image = rgba8_frame(tex_gray);
        image.color = linear_csp;
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out, )));
        image.film_grain.type = PL_FILM_GRAIN_H274;
        image.film_grain.params.h274 = h274_grain_data;
        image.film_grain.seed = 1;
        REQUIRE(pl_render_image(rr, &image, &target, &params));
        REQUIRE(pl_renderer_get_errors(rr).errors == PL_RENDER_ERR_NONE);
        REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = fbo, .ptr = out_b, )));
        int h274_changed = 0;
        for (int i = 0; i < W * H * 4; i += 4)
        {
            if (*(&out[0][0][0] + i) != *(&out_b[0][0][0] + i))
            {
                h274_changed++;
            }
        }
        REQUIRE_CMP(h274_changed, >, 0, "d");
    }

    pl_tex_destroy(gpu, &tex_blue);
    pl_tex_destroy(gpu, &tex_red);
    pl_tex_destroy(gpu, &fbo_rot);
    pl_tex_destroy(gpu, &tex_wide);
    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &fbo);
    pl_tex_destroy(gpu, &tex_white);
    pl_tex_destroy(gpu, &tex_black);
    pl_tex_destroy(gpu, &tex_gray);
}

void gpu_shader_tests(pl_gpu gpu)
{
    pl_buffer_tests(gpu);
    pl_texture_tests(gpu);
    pl_planar_tests(gpu);
    pl_shader_tests(gpu);
#ifdef PL_HAVE_DOVI
    pl_dovi_tests(gpu);
#endif
    pl_scaler_tests(gpu);
    pl_motion_tests(gpu);
    pl_shader_helper_tests(gpu);
    pl_frame_helper_tests(gpu);
#ifdef PL_HAVE_LCMS
    pl_icc_gpu_tests(gpu);
#endif
    pl_render_tests(gpu);
    pl_render_mix_pixel_tests(gpu);
    pl_render_interp_pixel_tests(gpu);
    pl_render_deinterlace_pixel_tests(gpu);
    pl_render_feature_pixel_tests(gpu);
    pl_render_offset_tests(gpu);
    pl_render_bits_tests(gpu);
    pl_render_deband_tests(gpu);
    pl_ycbcr_tests(gpu);

    REQUIRE(!pl_gpu_is_failed(gpu));
}

void gpu_interop_tests(pl_gpu gpu)
{
    pl_test_export_import(gpu, PL_HANDLE_DMA_BUF);
    pl_test_host_ptr(gpu);

    REQUIRE(!pl_gpu_is_failed(gpu));
}
