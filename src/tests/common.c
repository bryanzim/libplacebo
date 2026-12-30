
#include "utils.h"

#include <libplacebo/gpu.h>
#include <libplacebo/log.h>
#include <libplacebo/shaders/custom.h>
#include <libplacebo/shaders/deinterlacing.h>
#ifdef PL_HAVE_OPENGL
#include <libplacebo/opengl.h>
#endif

static int irand()
{
    return rand() - RAND_MAX / 2;
}

int main()
{
    pl_log log = pl_test_logger();
    REQUIRE_CMP(pl_log_default_params.log_level, ==, PL_LOG_NONE, "d");
    REQUIRE(!pl_log_default_params.log_cb);
#ifdef PL_HAVE_OPENGL
    REQUIRE(!pl_opengl_default_params.debug);
#endif
    pl_log_update(log, NULL);
    REQUIRE_CMP(pl_log_level_update(log, PL_LOG_WARN), >=, PL_LOG_NONE, "d");
    pl_log_simple(stdout, PL_LOG_INFO, "common log helper");
    pl_log_color(stdout, PL_LOG_WARN, "common color log helper");
    pl_log_destroy(&log);

    REQUIRE(pl_hook_stage_resizable(PL_HOOK_RGB));
    REQUIRE(!pl_hook_stage_resizable(PL_HOOK_OUTPUT));
    REQUIRE_CMP(pl_field_other(PL_FIELD_EVEN), ==, PL_FIELD_ODD, "d");
    REQUIRE_CMP(pl_field_other(PL_FIELD_ODD), ==, PL_FIELD_EVEN, "d");
    REQUIRE(!pl_deinterlace_needs_refs(PL_DEINTERLACE_BOB));
    REQUIRE(pl_deinterlace_needs_refs(PL_DEINTERLACE_YADIF));
    REQUIRE_CMP(pl_tex_params_dimension((struct pl_tex_params){.w = 4}), ==, 1, "d");
    REQUIRE_CMP(pl_tex_params_dimension((struct pl_tex_params){.w = 4, .h = 4}), ==, 2, "d");
    REQUIRE_CMP(pl_tex_params_dimension((struct pl_tex_params){.w = 4, .h = 4, .d = 4}), ==, 3, "d");

    // Test some misc helper functions
    pl_rect2d rc2 = {
        irand(),
        irand(),
        irand(),
        irand(),
    };

    pl_rect3d rc3 = {
        irand(), irand(), irand(), irand(), irand(), irand(),
    };

    pl_rect2d_normalize(&rc2);
    REQUIRE_CMP(rc2.x1, >=, rc2.x0, "d");
    REQUIRE_CMP(rc2.y1, >=, rc2.y0, "d");

    pl_rect3d_normalize(&rc3);
    REQUIRE_CMP(rc3.x1, >=, rc3.x0, "d");
    REQUIRE_CMP(rc3.y1, >=, rc3.y0, "d");
    REQUIRE_CMP(rc3.z1, >=, rc3.z0, "d");

    pl_rect2df rc2f = {
        RANDOM,
        RANDOM,
        RANDOM,
        RANDOM,
    };

    pl_rect3df rc3f = {
        RANDOM, RANDOM, RANDOM, RANDOM, RANDOM, RANDOM,
    };

    pl_rect2df_normalize(&rc2f);
    REQUIRE_CMP(rc2f.x1, >=, rc2f.x0, "f");
    REQUIRE_CMP(rc2f.y1, >=, rc2f.y0, "f");

    pl_rect3df_normalize(&rc3f);
    REQUIRE_CMP(rc3f.x1, >=, rc3f.x0, "f");
    REQUIRE_CMP(rc3f.y1, >=, rc3f.y0, "f");
    REQUIRE_CMP(rc3f.z1, >=, rc3f.z0, "f");

    pl_rect2d rc2r = pl_rect2df_round(&rc2f);
    pl_rect3d rc3r = pl_rect3df_round(&rc3f);

    REQUIRE_CMP(fabsf(rc2r.x0 - rc2f.x0), <=, 0.5, "f");
    REQUIRE_CMP(fabsf(rc2r.x1 - rc2f.x1), <=, 0.5, "f");
    REQUIRE_CMP(fabsf(rc2r.y0 - rc2f.y0), <=, 0.5, "f");
    REQUIRE_CMP(fabsf(rc2r.y1 - rc2f.y1), <=, 0.5, "f");

    REQUIRE_CMP(fabsf(rc3r.x0 - rc3f.x0), <=, 0.5, "f");
    REQUIRE_CMP(fabsf(rc3r.x1 - rc3f.x1), <=, 0.5, "f");
    REQUIRE_CMP(fabsf(rc3r.y0 - rc3f.y0), <=, 0.5, "f");
    REQUIRE_CMP(fabsf(rc3r.y1 - rc3f.y1), <=, 0.5, "f");
    REQUIRE_CMP(fabsf(rc3r.z0 - rc3f.z0), <=, 0.5, "f");
    REQUIRE_CMP(fabsf(rc3r.z1 - rc3f.z1), <=, 0.5, "f");

    pl_transform3x3 tr = {
        .mat = {{
            {RANDOM, RANDOM, RANDOM},
            {RANDOM, RANDOM, RANDOM},
            {RANDOM, RANDOM, RANDOM},
        }},
        .c = {RANDOM, RANDOM, RANDOM},
    };

    pl_transform3x3 tr2 = tr;
    float scale = 1.0 + RANDOM;
    pl_transform3x3_scale(&tr2, scale);
    pl_transform3x3_invert(&tr2);
    pl_transform3x3_invert(&tr2);
    pl_transform3x3_scale(&tr2, 1.0 / scale);

    for (int i = 0; i < 3; ++i)
    {
        for (int j = 0; j < 3; ++j)
        {
            printf("%f %f\n", tr.mat.m[i][j], tr2.mat.m[i][j]);
            REQUIRE_FEQ(tr.mat.m[i][j], tr2.mat.m[i][j], 1e-4);
        }
        REQUIRE_FEQ(tr.c[i], tr2.c[i], 1e-4);
    }

    // Test aspect ratio code
    const pl_rect2df rc1080p = {0, 0, 1920, 1080};
    const pl_rect2df rc43 = {0, 0, 1024, 768};
    pl_rect2df rc;

    REQUIRE_FEQ(pl_rect2df_aspect(&rc1080p), 16.0 / 9.0, 1e-8);
    REQUIRE_FEQ(pl_rect2df_aspect(&rc43), 4.0 / 3.0, 1e-8);

#define pl_rect2df_midx(rc) (((rc).x0 + (rc).x1) / 2.0)
#define pl_rect2df_midy(rc) (((rc).y0 + (rc).y1) / 2.0)

    for (float aspect = 0.2; aspect < 3.0; aspect += 0.4)
    {
        for (float scan = 0.0; scan <= 1.0; scan += 0.5)
        {
            rc = rc1080p;
            pl_rect2df_aspect_set(&rc, aspect, scan);
            printf("aspect %.2f, panscan %.1f: {%f %f} -> {%f %f}\n", aspect, scan, rc.x0, rc.y0, rc.x1, rc.y1);
            REQUIRE_FEQ(pl_rect2df_aspect(&rc), aspect, 1e-6);
            REQUIRE_FEQ(pl_rect2df_midx(rc), pl_rect2df_midx(rc1080p), 1e-6);
            REQUIRE_FEQ(pl_rect2df_midy(rc), pl_rect2df_midy(rc1080p), 1e-6);
        }
    }

    rc = rc1080p;
    pl_rect2df_aspect_fit(&rc, &rc43, 0.0);
    REQUIRE_FEQ(pl_rect2df_aspect(&rc), pl_rect2df_aspect(&rc43), 1e-6);
    REQUIRE_FEQ(pl_rect2df_midx(rc), pl_rect2df_midx(rc1080p), 1e-6);
    REQUIRE_FEQ(pl_rect2df_midy(rc), pl_rect2df_midy(rc1080p), 1e-6);
    REQUIRE_FEQ(pl_rect_w(rc), pl_rect_w(rc43), 1e-6);
    REQUIRE_FEQ(pl_rect_h(rc), pl_rect_h(rc43), 1e-6);

    rc = rc43;
    pl_rect2df_aspect_fit(&rc, &rc1080p, 0.0);
    REQUIRE_FEQ(pl_rect2df_aspect(&rc), pl_rect2df_aspect(&rc1080p), 1e-6);
    REQUIRE_FEQ(pl_rect2df_midx(rc), pl_rect2df_midx(rc43), 1e-6);
    REQUIRE_FEQ(pl_rect2df_midy(rc), pl_rect2df_midy(rc43), 1e-6);
    REQUIRE_FEQ(pl_rect_w(rc), pl_rect_w(rc43), 1e-6);

    rc = (pl_rect2df){1920, 1080, 0, 0};
    pl_rect2df_offset(&rc, 50, 100);
    REQUIRE_FEQ(rc.x0, 1870, 1e-6);
    REQUIRE_FEQ(rc.x1, -50, 1e-6);
    REQUIRE_FEQ(rc.y0, 980, 1e-6);
    REQUIRE_FEQ(rc.y1, -100, 1e-6);

    // 2x2 matrices, transforms, stretch, and rotation
    float vec[2] = {1.0f, 0.0f};
    pl_matrix2x2 rot90 = pl_matrix2x2_rotation(acosf(-1.0f) / 2.0f);
    pl_matrix2x2_apply(&rot90, vec);
    REQUIRE_FEQ(vec[0], 0.0f, 1e-5);
    REQUIRE_FEQ(vec[1], 1.0f, 1e-5);

    pl_vec2df v = {1.0f, 0.0f};
    pl_matrix2x2_apply_v(&pl_matrix2x2_identity, &v);
    REQUIRE_FEQ(v.x, 1.0f, 1e-6);
    REQUIRE_FEQ(v.y, 0.0f, 1e-6);

    pl_matrix2x2 scaled = pl_matrix2x2_identity;
    pl_matrix2x2_scale(&scaled, 2.0f);
    vec[0] = 3.0f;
    vec[1] = -4.0f;
    pl_matrix2x2_apply(&scaled, vec);
    REQUIRE_FEQ(vec[0], 6.0f, 1e-6);
    REQUIRE_FEQ(vec[1], -8.0f, 1e-6);
    pl_matrix2x2_invert(&scaled);
    pl_matrix2x2_apply(&scaled, vec);
    REQUIRE_FEQ(vec[0], 3.0f, 1e-5);
    REQUIRE_FEQ(vec[1], -4.0f, 1e-5);

    pl_matrix2x2 mul = rot90;
    pl_matrix2x2 inv90 = rot90;
    pl_matrix2x2_invert(&inv90);
    pl_matrix2x2_mul(&mul, &inv90);
    REQUIRE_FEQ(mul.m[0][0], 1.0f, 1e-5);
    REQUIRE_FEQ(mul.m[0][1], 0.0f, 1e-5);
    REQUIRE_FEQ(mul.m[1][0], 0.0f, 1e-5);
    REQUIRE_FEQ(mul.m[1][1], 1.0f, 1e-5);

    pl_matrix2x2 rmul = inv90;
    pl_matrix2x2_rmul(&rot90, &rmul);
    REQUIRE_FEQ(rmul.m[0][0], 1.0f, 1e-5);
    REQUIRE_FEQ(rmul.m[1][1], 1.0f, 1e-5);

    pl_rect2df rc_mat = {0.0f, 0.0f, 2.0f, 4.0f};
    pl_matrix2x2_apply_rc(&pl_matrix2x2_identity, &rc_mat);
    REQUIRE_FEQ(rc_mat.x1, 2.0f, 1e-6);
    REQUIRE_FEQ(rc_mat.y1, 4.0f, 1e-6);

    pl_transform2x2 xf = pl_transform2x2_identity;
    xf.c[0] = 5.0f;
    xf.c[1] = -2.0f;
    vec[0] = 1.0f;
    vec[1] = 2.0f;
    pl_transform2x2_apply(&xf, vec);
    REQUIRE_FEQ(vec[0], 6.0f, 1e-6);
    REQUIRE_FEQ(vec[1], 0.0f, 1e-6);
    v = (pl_vec2df){1.0f, 2.0f};
    pl_transform2x2_apply_v(&xf, &v);
    REQUIRE_FEQ(v.x, 6.0f, 1e-6);
    REQUIRE_FEQ(v.y, 0.0f, 1e-6);

    pl_transform2x2 xf2 = xf;
    pl_transform2x2_scale(&xf2, 2.0f);
    REQUIRE_FEQ(xf2.c[0], 10.0f, 1e-6);
    pl_transform2x2_invert(&xf2);
    pl_transform2x2_invert(&xf2);
    REQUIRE_FEQ(xf2.c[0], 10.0f, 1e-4);
    REQUIRE_FEQ(xf2.c[1], -4.0f, 1e-4);

    pl_transform2x2 ident = pl_transform2x2_identity;
    pl_transform2x2_mul(&ident, &xf);
    REQUIRE_FEQ(ident.c[0], 5.0f, 1e-6);
    ident = xf;
    pl_transform2x2_rmul(&pl_transform2x2_identity, &ident);
    REQUIRE_FEQ(ident.c[1], -2.0f, 1e-6);

    rc_mat = (pl_rect2df){0.0f, 0.0f, 1.0f, 1.0f};
    pl_transform2x2_apply_rc(&xf, &rc_mat);
    REQUIRE_FEQ(rc_mat.x0, 5.0f, 1e-6);
    REQUIRE_FEQ(rc_mat.y0, -2.0f, 1e-6);

    pl_rect2df bounds_rc = {0.0f, 0.0f, 1.0f, 2.0f};
    pl_rect2df bounds = pl_transform2x2_bounds(&xf, &bounds_rc);
    REQUIRE_FEQ(bounds.x0, 5.0f, 1e-6);
    REQUIRE_FEQ(bounds.x1, 6.0f, 1e-6);
    REQUIRE_FEQ(bounds.y0, -2.0f, 1e-6);
    REQUIRE_FEQ(bounds.y1, 0.0f, 1e-6);

    rc = (pl_rect2df){0.0f, 0.0f, 10.0f, 20.0f};
    pl_rect2df_stretch(&rc, 2.0f, 0.5f);
    REQUIRE_FEQ(pl_rect2df_midx(rc), 5.0f, 1e-6);
    REQUIRE_FEQ(pl_rect2df_midy(rc), 10.0f, 1e-6);
    REQUIRE_FEQ(pl_rect_w(rc), 20.0f, 1e-6);
    REQUIRE_FEQ(pl_rect_h(rc), 10.0f, 1e-6);
    pl_rect2df_zoom(&rc, 0.5f);
    REQUIRE_FEQ(pl_rect_w(rc), 10.0f, 1e-6);
    REQUIRE_FEQ(pl_rect_h(rc), 5.0f, 1e-6);

    rc = (pl_rect2df){1.0f, 2.0f, 5.0f, 8.0f};
    pl_rect2df_rotate(&rc, PL_ROTATION_90);
    REQUIRE_FEQ(rc.x0, 8.0f, 1e-6);
    REQUIRE_FEQ(rc.y0, 1.0f, 1e-6);
    REQUIRE_FEQ(rc.x1, 2.0f, 1e-6);
    REQUIRE_FEQ(rc.y1, 5.0f, 1e-6);
    pl_rect2df_rotate(&rc, PL_ROTATION_270);
    REQUIRE_FEQ(rc.x0, 1.0f, 1e-6);
    REQUIRE_FEQ(rc.y0, 2.0f, 1e-6);
    REQUIRE_FEQ(rc.x1, 5.0f, 1e-6);
    REQUIRE_FEQ(rc.y1, 8.0f, 1e-6);
    REQUIRE_CMP(pl_rotation_normalize(-1), ==, PL_ROTATION_270, "d");
    REQUIRE_FEQ(pl_aspect_rotate(16.0f / 9.0f, PL_ROTATION_90), 9.0f / 16.0f, 1e-6);

    float vec3[3] = {1.0f, 2.0f, 3.0f};
    pl_matrix3x3_apply(&pl_matrix3x3_identity, vec3);
    REQUIRE_FEQ(vec3[0], 1.0f, 1e-6);
    REQUIRE_FEQ(vec3[2], 3.0f, 1e-6);
    pl_transform3x3_apply(&pl_transform3x3_identity, vec3);
    REQUIRE_FEQ(vec3[1], 2.0f, 1e-6);
    REQUIRE_CMP(pl_rotation_normalize(PL_ROTATION_360), ==, PL_ROTATION_0, "d");
    pl_vec3df v3 = {1.0f, 2.0f, 3.0f};
    pl_matrix3x3_apply_v(&pl_matrix3x3_identity, &v3);
    REQUIRE_FEQ(v3.x, 1.0f, 1e-6);
    REQUIRE_FEQ(v3.z, 3.0f, 1e-6);

    pl_rect3df rc3_apply = {0.0f, 0.0f, 0.0f, 1.0f, 2.0f, 3.0f};
    pl_matrix3x3_apply_rc(&pl_matrix3x3_identity, &rc3_apply);
    REQUIRE_FEQ(rc3_apply.x1, 1.0f, 1e-6);
    REQUIRE_FEQ(rc3_apply.z1, 3.0f, 1e-6);

    pl_matrix3x3 scale2 = pl_matrix3x3_identity;
    pl_matrix3x3_scale(&scale2, 2.0f);
    pl_matrix3x3 rmul3 = pl_matrix3x3_identity;
    pl_matrix3x3_rmul(&scale2, &rmul3);
    REQUIRE_FEQ(rmul3.m[0][0], 2.0f, 1e-6);

    pl_transform3x3 xf3 = pl_transform3x3_identity;
    xf3.c[0] = 4.0f;
    xf3.c[1] = -1.0f;
    xf3.c[2] = 2.0f;
    v3 = (pl_vec3df){1.0f, 1.0f, 1.0f};
    pl_transform3x3_apply_v(&xf3, &v3);
    REQUIRE_FEQ(v3.x, 5.0f, 1e-6);
    REQUIRE_FEQ(v3.y, 0.0f, 1e-6);
    REQUIRE_FEQ(v3.z, 3.0f, 1e-6);
    rc3_apply = (pl_rect3df){0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
    pl_transform3x3_apply_rc(&xf3, &rc3_apply);
    REQUIRE_FEQ(rc3_apply.x0, 4.0f, 1e-6);
    REQUIRE_FEQ(rc3_apply.y0, -1.0f, 1e-6);
    REQUIRE_FEQ(rc3_apply.z0, 2.0f, 1e-6);
}
