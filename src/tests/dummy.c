
#include "gpu_tests.h"

#include <libplacebo/dummy.h>
#include <libplacebo/renderer.h>
#ifdef PL_HAVE_D3D11
#include <libplacebo/d3d11.h>
#endif

int main()
{
    pl_log log = pl_test_logger();
    pl_gpu gpu = pl_gpu_dummy_create(log, NULL);
    REQUIRE(gpu);
    REQUIRE_CMP(pl_gpu_dummy_default_params.glsl.version, ==, 450, "d");
    REQUIRE(pl_gpu_dummy_default_params.glsl.compute);
    REQUIRE(pl_gpu_dummy_default_params.limits.buf_transfer);
    REQUIRE_CMP(gpu->glsl.version, ==, pl_gpu_dummy_default_params.glsl.version, "d");
    pl_gpu dummy_custom = pl_gpu_dummy_create(log, pl_gpu_dummy_params());
    REQUIRE(dummy_custom);
    REQUIRE(pl_find_named_fmt(dummy_custom, "rgba8"));
    pl_gpu_dummy_destroy(&dummy_custom);
    pl_buffer_tests(gpu);
    pl_texture_tests(gpu);

    pl_fmt dummy_fmt = pl_find_named_fmt(gpu, "rgba8");
    REQUIRE(dummy_fmt);
    pl_tex dummy_tex = pl_tex_create(gpu, pl_tex_params(.w = 4, .h = 4, .format = dummy_fmt, .host_writable = true, ));
    REQUIRE(dummy_tex);
    REQUIRE(pl_tex_dummy_data(dummy_tex));
    pl_tex_destroy(gpu, &dummy_tex);
    pl_buf dummy_buf = pl_buf_create(gpu, pl_buf_params(.size = 16, .host_writable = true, .host_readable = true, ));
    REQUIRE(dummy_buf);
    REQUIRE(pl_buf_dummy_data(dummy_buf));

    uint8_t src_px[4 * 4 * 4];
    uint8_t dst_px[4 * 4 * 4];
    memset(src_px, 0x3C, sizeof(src_px));
    pl_tex xfer_tex = pl_tex_create(
        gpu, pl_tex_params(.w = 4, .h = 4, .format = dummy_fmt, .host_writable = true, .host_readable = true, ));
    REQUIRE(xfer_tex);
    pl_buf_write(gpu, dummy_buf, 0, src_px, sizeof(src_px) > 16 ? 16 : sizeof(src_px));
    REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = xfer_tex, .ptr = src_px, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = xfer_tex, .ptr = dst_px, )));
    REQUIRE_MEMEQ(src_px, dst_px, sizeof(src_px));
    uint8_t sub[2 * 2 * 4];
    memset(sub, 0xA5, sizeof(sub));
    REQUIRE(pl_tex_upload(gpu, pl_tex_transfer_params(.tex = xfer_tex, .ptr = sub, .rc = {1, 1, 0, 3, 3, 1}, )));
    REQUIRE(pl_tex_download(gpu, pl_tex_transfer_params(.tex = xfer_tex, .ptr = dst_px, )));
    REQUIRE_MEMEQ(dst_px + ((1 * 4 + 1) * 4), sub, 4);
    pl_tex_destroy(gpu, &xfer_tex);
    pl_buf_destroy(gpu, &dummy_buf);

    REQUIRE(!pl_pass_create(gpu, &(struct pl_pass_params){
                                     .type = PL_PASS_RASTER,
                                 }));
#ifdef PL_HAVE_D3D11
    REQUIRE(!pl_d3d11_get(gpu));
#endif

    // Attempt creating a shader and accessing the resulting LUT
    pl_tex dummy =
        pl_tex_dummy_create(gpu, pl_tex_dummy_params(.w = 100, .h = 100, .format = pl_find_named_fmt(gpu, "rgba8"), ));
    REQUIRE(!pl_tex_dummy_data(dummy));
    REQUIRE(!pl_tex_upload(gpu, pl_tex_transfer_params(.tex = dummy, .ptr = src_px, )));

    struct pl_var from_fmt = pl_var_from_fmt(dummy_fmt, "fmt");
    REQUIRE_CMP(from_fmt.type, ==, PL_VAR_FLOAT, "d");
    REQUIRE_CMP(from_fmt.dim_v, ==, 4, "d");
    REQUIRE_CMP(pl_desc_namespace(gpu, PL_DESC_SAMPLED_TEX), >=, 0, "d");
    REQUIRE_CMP(pl_desc_namespace(gpu, PL_DESC_SAMPLED_TEX), <, PL_DESC_TYPE_COUNT, "d");

    if (gpu->limits.buf_transfer)
    {
        uint8_t buf_px[4 * 4 * 4];
        uint8_t buf_out[4 * 4 * 4];
        memset(buf_px, 0x5E, sizeof(buf_px));
        pl_buf xfer_buf = pl_buf_create(gpu, pl_buf_params(.size = sizeof(buf_px), .host_writable = true,
                                                           .host_readable = true, .initial_data = buf_px, ));
        pl_tex buf_tex = pl_tex_create(
            gpu, pl_tex_params(.w = 4, .h = 4, .format = dummy_fmt, .host_writable = true, .host_readable = true, ));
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

    struct pl_sample_src src = {
        .tex = dummy,
        .new_w = 1000,
        .new_h = 1000,
    };

    pl_shader_obj lut = NULL;
    struct pl_sample_filter_params filter_params = {
        .filter = pl_filter_ewa_lanczos,
        .lut = &lut,
    };

    pl_shader sh = pl_shader_alloc(log, pl_shader_params(.gpu = gpu));
    REQUIRE(pl_shader_sample_polar(sh, &src, &filter_params));
    const struct pl_shader_res *res = pl_shader_finalize(sh);
    REQUIRE(res);

    for (int n = 0; n < res->num_descriptors; ++n)
    {
        const struct pl_shader_desc *sd = &res->descriptors[n];
        if (sd->desc.type != PL_DESC_SAMPLED_TEX)
        {
            continue;
        }

        pl_tex tex = sd->binding.object;
        const float *data = (float *)pl_tex_dummy_data(tex);
        if (!data)
        {
            continue; // means this was the `dummy` texture
        }

#ifdef PRINT_LUTS
        for (int i = 0; i < tex->params.w; ++i)
        {
            printf("lut[%d] = %f\n", i, data[i]);
        }
#endif
    }

    // Try out generation of the sampler2D interface
    src.tex = NULL;
    src.tex_w = 100;
    src.tex_h = 100;
    src.format = PL_FMT_UNORM;
    src.sampler = PL_SAMPLER_NORMAL;
    src.mode = PL_TEX_SAMPLE_LINEAR;

    pl_shader_reset(sh, pl_shader_params(.gpu = gpu));
    REQUIRE(pl_shader_sample_polar(sh, &src, &filter_params));
    REQUIRE((res = pl_shader_finalize(sh)));
    REQUIRE_CMP(res->input, ==, PL_SHADER_SIG_SAMPLER, "u");

    pl_shader_free(&sh);
    pl_shader_obj_destroy(&lut);
    pl_tex_destroy(gpu, &dummy);
    pl_gpu_dummy_destroy(&gpu);
    pl_log_destroy(&log);
}
