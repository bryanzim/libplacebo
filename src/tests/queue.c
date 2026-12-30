#include "utils.h"

#include <libplacebo/dummy.h>
#include <libplacebo/renderer.h>
#include <libplacebo/utils/frame_queue.h>

#include <stdint.h>

static bool map_frame(pl_gpu gpu, pl_tex *tex, const struct pl_source_frame *src, struct pl_frame *out_frame)
{
    pl_fmt fmt = pl_find_named_fmt(gpu, "rgba8");
    REQUIRE(fmt);
    if (!*tex)
    {
        *tex = pl_tex_create(gpu, pl_tex_params(.w = 4, .h = 4, .format = fmt, .sampleable = true, ));
    }
    REQUIRE(*tex);

    *out_frame = (struct pl_frame){
        .num_planes = 1,
        .planes[0] =
            {
                .texture = *tex,
                .components = 4,
                .component_mapping = {0, 1, 2, 3},
            },
        .repr = pl_color_repr_rgb,
        .color = pl_color_space_srgb,
        .crop = {0, 0, 4, 4},
        .user_data = src->frame_data,
    };
    return true;
}

int main()
{
    pl_log log = pl_test_logger();
    pl_gpu gpu = pl_gpu_dummy_create(log, NULL);
    REQUIRE(gpu);

    pl_queue queue = pl_queue_create(gpu);
    REQUIRE(queue);
    REQUIRE_CMP(pl_queue_get_status(queue), ==, PL_QUEUE_OK, "u");
    REQUIRE_CMP(pl_queue_num_frames(queue), ==, 0, "d");
    REQUIRE_FEQ((float)pl_queue_estimate_fps(queue), 0.0f, 1e-6);
    REQUIRE_FEQ((float)pl_queue_estimate_vps(queue), 0.0f, 1e-6);
    REQUIRE_FEQ((float)pl_queue_pts_offset(queue), 0.0f, 1e-6);

    const double duration = 1.0 / 24.0;
    struct pl_source_frame frames[4];
    for (int i = 0; i < 4; ++i)
    {
        frames[i] = (struct pl_source_frame){
            .pts = i * duration,
            .duration = duration,
            .map = map_frame,
            .frame_data = (void *)(intptr_t)(i + 1),
        };
        pl_queue_push(queue, &frames[i]);
    }
    REQUIRE_CMP(pl_queue_num_frames(queue), ==, 4, "d");

    struct pl_source_frame peeked;
    REQUIRE(pl_queue_peek(queue, 0, &peeked));
    REQUIRE_FEQ((float)peeked.pts, 0.0f, 1e-6);
    REQUIRE(!pl_queue_peek(queue, 4, &peeked));

    REQUIRE_FEQ((float)pl_queue_estimate_fps(queue), 24.0f, 1e-3);

    struct pl_frame_mix mix;
    struct pl_queue_params params = {
        .pts = 0.0,
        .radius = 0.0,
        .vsync_duration = duration,
    };
    REQUIRE_CMP(pl_queue_update(queue, &mix, &params), ==, PL_QUEUE_OK, "u");
    REQUIRE_CMP(mix.num_frames, >=, 1, "d");
    REQUIRE(pl_frame_mix_current(&mix));
    REQUIRE(pl_frame_mix_nearest(&mix));
    REQUIRE_FEQ((float)pl_queue_estimate_vps(queue), 24.0f, 1e-3);

    params.pts = duration;
    REQUIRE_CMP(pl_queue_update(queue, &mix, &params), ==, PL_QUEUE_OK, "u");

    pl_queue_push(queue, NULL);
    REQUIRE_CMP(pl_queue_get_status(queue), ==, PL_QUEUE_EOF, "u");

    pl_queue_reset(queue);
    REQUIRE_CMP(pl_queue_get_status(queue), ==, PL_QUEUE_OK, "u");
    REQUIRE_CMP(pl_queue_num_frames(queue), ==, 0, "d");

    pl_queue_set_status(queue, PL_QUEUE_MORE);
    REQUIRE_CMP(pl_queue_get_status(queue), ==, PL_QUEUE_MORE, "u");
    pl_queue_set_status(queue, PL_QUEUE_OK);
    REQUIRE_CMP(pl_queue_get_status(queue), ==, PL_QUEUE_OK, "u");
    pl_queue_set_status(queue, PL_QUEUE_ERR);
    REQUIRE_CMP(pl_queue_get_status(queue), ==, PL_QUEUE_ERR, "u");
    pl_queue_reset(queue);
    pl_queue_set_status(queue, PL_QUEUE_EOF);
    REQUIRE_CMP(pl_queue_get_status(queue), ==, PL_QUEUE_EOF, "u");
    pl_queue_reset(queue);

    REQUIRE(pl_queue_push_block(queue, 0, &frames[0]));
    REQUIRE_CMP(pl_queue_num_frames(queue), ==, 1, "d");

    struct pl_frame mix_frames[2] = {
        {.user_data = (void *)1},
        {.user_data = (void *)2},
    };
    const struct pl_frame *mix_ptrs[2] = {&mix_frames[0], &mix_frames[1]};
    const double mix_ts[2] = {-0.25, 0.75};
    struct pl_frame_mix mix_sel = {
        .num_frames = 2,
        .frames = mix_ptrs,
        .timestamps = mix_ts,
        .vsync_duration = 1.0,
    };
    REQUIRE(pl_frame_mix_current(&mix_sel) == &mix_frames[0]);
    REQUIRE(pl_frame_mix_nearest(&mix_sel) == &mix_frames[0]);
    mix_sel.timestamps = (const double[2]){-0.8, -0.1};
    REQUIRE(pl_frame_mix_current(&mix_sel) == &mix_frames[1]);
    REQUIRE(pl_frame_mix_nearest(&mix_sel) == &mix_frames[1]);
    mix_sel.num_frames = 0;
    REQUIRE(!pl_frame_mix_current(&mix_sel));
    REQUIRE(!pl_frame_mix_nearest(&mix_sel));

    pl_queue_destroy(&queue);
    pl_gpu_dummy_destroy(&gpu);
    pl_log_destroy(&log);
    return 0;
}
