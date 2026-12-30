
#include "utils.h"

#include <libplacebo/dither.h>
#include <libplacebo/shaders/dithering.h>

#define SHIFT 4
#define SIZE (1 << SHIFT)
float data[SIZE][SIZE];

static void require_unit_unique_matrix(const float *matrix, int size)
{
    const int n = size * size;
    bool seen[SIZE * SIZE] = {0};
    for (int i = 0; i < n; ++i)
    {
        REQUIRE(matrix[i] >= 0.0f);
        REQUIRE(matrix[i] < 1.0f);
        int bin = (int)(matrix[i] * n + 0.5f);
        if (bin == n)
        {
            bin = n - 1;
        }
        REQUIRE_CMP(bin, >=, 0, "d");
        REQUIRE_CMP(bin, <, n, "d");
        REQUIRE(!seen[bin]);
        seen[bin] = true;
    }
    for (int i = 0; i < n; ++i)
    {
        REQUIRE(seen[i]);
    }
}

int main()
{
    printf("Ordered dither matrix:\n");
    pl_generate_bayer_matrix(&data[0][0], SIZE);
    for (int y = 0; y < SIZE; ++y)
    {
        for (int x = 0; x < SIZE; ++x)
        {
            printf(" %3d,", (int)(data[y][x] * SIZE * SIZE));
        }
        printf("\n");
    }
    REQUIRE_FEQ(data[0][0], 0.0f, 1e-6);
    require_unit_unique_matrix(&data[0][0], SIZE);

    printf("Blue noise dither matrix:\n");
    pl_generate_blue_noise(&data[0][0], SIZE);
    for (int y = 0; y < SIZE; ++y)
    {
        for (int x = 0; x < SIZE; ++x)
        {
            printf(" %3d,", (int)(data[y][x] * SIZE * SIZE));
        }
        printf("\n");
    }
    require_unit_unique_matrix(&data[0][0], SIZE);

    // Generate an example of a dither shader
    pl_log log = pl_test_logger();
    pl_shader sh = pl_shader_alloc(log, NULL);
    pl_shader_obj obj = NULL;

    pl_shader_dither(sh, 8, &obj, &pl_dither_default_params);
    REQUIRE_CMP(pl_dither_default_params.method, ==, PL_DITHER_BLUE_NOISE, "d");
    REQUIRE_CMP(pl_dither_default_params.lut_size, ==, 6, "d");
    const struct pl_shader_res *res = pl_shader_finalize(sh);
    REQUIRE(res);
    printf("Generated dither shader:\n%s\n", res->glsl);

    for (int i = 0; i < pl_num_error_diffusion_kernels; ++i)
    {
        const struct pl_error_diffusion_kernel *kernel = pl_error_diffusion_kernels[i];
        REQUIRE(pl_find_error_diffusion_kernel(kernel->name) == kernel);
        REQUIRE_CMP(kernel->divisor, >, 0, "d");
        REQUIRE_CMP(pl_error_diffusion_shmem_req(kernel, 16), >, 0, "zu");
    }
    REQUIRE(!pl_find_error_diffusion_kernel("not-a-kernel"));

    pl_shader_obj_destroy(&obj);
    pl_shader_free(&sh);
    pl_log_destroy(&log);
}
