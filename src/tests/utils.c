
#include "utils.h"

#include "gpu.h"

#include <libplacebo/gpu.h>
#include <libplacebo/utils/upload.h>

int main()
{
    struct pl_bit_encoding bits = {0};
    struct pl_plane_data data = {0};

    static const struct pl_bit_encoding bits0 = {0};
    static const struct pl_bit_encoding bits8 = {
        .sample_depth = 8,
        .color_depth = 8,
    };

    static const struct pl_bit_encoding bits16 = {
        .sample_depth = 16,
        .color_depth = 16,
    };

    static const struct pl_bit_encoding bits10_16 = {
        .sample_depth = 16,
        .color_depth = 10,
    };

    static const struct pl_bit_encoding bits10_16_6 = {
        .sample_depth = 16,
        .color_depth = 10,
        .bit_shift = 6,
    };

#define TEST_ALIGN(ref, ref_align, ref_bits, ...)                   \
    do                                                              \
    {                                                               \
        pl_plane_data_from_mask(&data, (uint64_t[4]){__VA_ARGS__}); \
        REQUIRE_MEMEQ(&data, &ref, sizeof(ref));                    \
        pl_plane_data_align(&data, &bits);                          \
        REQUIRE_MEMEQ(&data, &ref_align, sizeof(ref_align));        \
        REQUIRE_MEMEQ(&bits, &ref_bits, sizeof(bits));              \
    } while (0)

#define TEST(ref, bits, ...) TEST_ALIGN(ref, ref, bits, __VA_ARGS__)

    static const struct pl_plane_data rgb8 = {
        .component_size = {8, 8, 8},
        .component_map = {0, 1, 2},
    };

    TEST(rgb8, bits8, 0xFF, 0xFF00, 0xFF0000);

    static const struct pl_plane_data bgra8 = {
        .component_size = {8, 8, 8, 8},
        .component_map = {2, 1, 0, 3},
    };

    TEST(bgra8, bits8, 0xFF0000, 0xFF00, 0xFF, 0xFF000000);

    static const struct pl_plane_data gr16 = {
        .component_size = {16, 16},
        .component_map = {1, 0},
    };

    TEST(gr16, bits16, 0xFFFF0000, 0xFFFF);

    static const struct pl_plane_data r10x6g10 = {
        .component_size = {10, 10},
        .component_map = {1, 0}, // LSB -> MSB ordering
        .component_pad = {0, 6},
    };

    TEST_ALIGN(r10x6g10, gr16, bits10_16, 0x03FF0000, 0x03FF);

    static const struct pl_plane_data rgb565 = {
        .component_size = {5, 6, 5},
        .component_map = {2, 1, 0}, // LSB -> MSB ordering
    };

    TEST(rgb565, bits0, 0xF800, 0x07E0, 0x001F);

    static const struct pl_plane_data rgba16 = {
        .component_size = {16, 16, 16, 16},
        .component_map = {0, 1, 2, 3},
    };

    TEST(rgba16, bits16, 0xFFFFLLU, 0xFFFF0000LLU, 0xFFFF00000000LLU, 0xFFFF000000000000LLU);

    static const struct pl_plane_data p010 = {
        .component_size = {10, 10, 10},
        .component_map = {0, 1, 2},
        .component_pad = {6, 6, 6},
    };

    static const struct pl_plane_data rgb16 = {
        .component_size = {16, 16, 16},
        .component_map = {0, 1, 2},
    };

    TEST_ALIGN(p010, rgb16, bits10_16_6, 0xFFC0LLU, 0xFFC00000LLU, 0xFFC000000000LLU);

    // Test GLSL structure packing
    struct pl_var vec1 = pl_var_float(""), vec2 = pl_var_vec2(""), vec3 = pl_var_vec3(""), mat2 = pl_var_mat2(""),
                  mat3 = pl_var_mat3("");

    struct pl_var_layout layout;
    layout = pl_std140_layout(0, &vec2);
    REQUIRE_CMP(layout.offset, ==, 0 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, 2 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 2 * sizeof(float), "zu");

    layout = pl_std140_layout(3 * sizeof(float), &vec3);
    REQUIRE_CMP(layout.offset, ==, 4 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, 3 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 3 * sizeof(float), "zu");

    layout = pl_std140_layout(2 * sizeof(float), &mat3);
    REQUIRE_CMP(layout.offset, ==, 4 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, 4 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 3 * 4 * sizeof(float), "zu");

    layout = pl_std430_layout(2 * sizeof(float), &mat3);
    REQUIRE_CMP(layout.offset, ==, 4 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, 4 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 4 * 3 * sizeof(float), "zu");

    layout = pl_std140_layout(3 * sizeof(float), &vec1);
    REQUIRE_CMP(layout.offset, ==, 3 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, sizeof(float), "zu");

    struct pl_var vec2a = vec2;
    vec2a.dim_a = 50;

    layout = pl_std140_layout(sizeof(float), &vec2a);
    REQUIRE_CMP(layout.offset, ==, 4 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, 4 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 50 * 4 * sizeof(float), "zu");

    layout = pl_std430_layout(sizeof(float), &vec2a);
    REQUIRE_CMP(layout.offset, ==, 2 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, 2 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 50 * 2 * sizeof(float), "zu");

    struct pl_var mat2a = mat2;
    mat2a.dim_a = 20;

    layout = pl_std140_layout(5 * sizeof(float), &mat2a);
    REQUIRE_CMP(layout.offset, ==, 8 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, 4 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 20 * 2 * 4 * sizeof(float), "zu");

    layout = pl_std430_layout(5 * sizeof(float), &mat2a);
    REQUIRE_CMP(layout.offset, ==, 6 * sizeof(float), "zu");
    REQUIRE_CMP(layout.stride, ==, 2 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 20 * 2 * 2 * sizeof(float), "zu");

    for (const struct pl_named_var *nvar = pl_var_glsl_types; nvar->glsl_name; ++nvar)
    {
        struct pl_var var = nvar->var;
        REQUIRE_STREQ(nvar->glsl_name, pl_var_glsl_type_name(var));
        var.dim_a = 100;
        REQUIRE_STREQ(nvar->glsl_name, pl_var_glsl_type_name(var));
    }

    struct pl_color_repr grain_repr = pl_color_repr_rgb;
    struct pl_film_grain_params grain = {
        .repr = &grain_repr,
        .components = 3,
        .component_mapping = {0, 1, 2},
    };
    REQUIRE(!pl_needs_film_grain(&grain));
    grain.data.type = PL_FILM_GRAIN_AV1;
    REQUIRE(!pl_needs_film_grain(&grain));
    grain.data.params.av1 = av1_grain_data;
    REQUIRE(pl_needs_film_grain(&grain));
    grain.data.type = PL_FILM_GRAIN_H274;
    grain.data.params.h274 = (struct pl_h274_grain_data){0};
    REQUIRE(!pl_needs_film_grain(&grain));
    grain.data.params.h274 = h274_grain_data;
    REQUIRE(pl_needs_film_grain(&grain));

    REQUIRE_CMP(pl_var_type_size(PL_VAR_FLOAT), ==, sizeof(float), "zu");
    REQUIRE_CMP(pl_var_type_size(PL_VAR_SINT), ==, sizeof(int), "zu");
    REQUIRE_CMP(pl_var_type_size(PL_VAR_UINT), ==, sizeof(unsigned int), "zu");
    struct pl_var vec4 = pl_var_vec4("v");
    REQUIRE_CMP(vec4.dim_v, ==, 4, "d");
    REQUIRE_CMP(pl_var_mat4("m").dim_m, ==, 4, "d");
    REQUIRE_CMP(pl_var_ivec3("i").type, ==, PL_VAR_SINT, "d");
    REQUIRE_CMP(pl_var_uvec2("u").type, ==, PL_VAR_UINT, "d");
    REQUIRE_CMP(pl_var_int("i").type, ==, PL_VAR_SINT, "d");
    REQUIRE_CMP(pl_var_ivec2("i2").dim_v, ==, 2, "d");
    REQUIRE_CMP(pl_var_ivec4("i4").dim_v, ==, 4, "d");
    REQUIRE_CMP(pl_var_uint("u").type, ==, PL_VAR_UINT, "d");
    REQUIRE_CMP(pl_var_uvec3("u3").dim_v, ==, 3, "d");
    REQUIRE_CMP(pl_var_uvec4("u4").dim_v, ==, 4, "d");
    REQUIRE_CMP(pl_var_mat2x3("m23").dim_v, ==, 3, "d");
    REQUIRE_CMP(pl_var_mat2x3("m23").dim_m, ==, 2, "d");
    REQUIRE_CMP(pl_var_mat2x4("m24").dim_v, ==, 4, "d");
    REQUIRE_CMP(pl_var_mat3x4("m34").dim_m, ==, 3, "d");
    REQUIRE_CMP(pl_var_mat4x2("m42").dim_v, ==, 2, "d");
    REQUIRE_CMP(pl_var_mat4x3("m43").dim_v, ==, 3, "d");
    REQUIRE_STREQ(pl_desc_access_glsl_name(PL_DESC_ACCESS_READONLY), "readonly");
    REQUIRE_STREQ(pl_desc_access_glsl_name(PL_DESC_ACCESS_WRITEONLY), "writeonly");
    REQUIRE_STREQ(pl_desc_access_glsl_name(PL_DESC_ACCESS_READWRITE), "");

    struct pl_plane_data from_comps = {0};
    pl_plane_data_from_comps(&from_comps, (int[4]){8, 8, 8, 8}, (int[4]){0, 8, 16, 24});
    REQUIRE_CMP(from_comps.component_size[0], ==, 8, "d");
    REQUIRE_CMP(from_comps.component_map[0], ==, 0, "d");
    REQUIRE_CMP(from_comps.component_map[3], ==, 3, "d");
    REQUIRE_CMP(from_comps.component_pad[1], ==, 0, "d");

    layout = pl_var_host_layout(4, &vec3);
    REQUIRE_CMP(layout.offset, ==, 4, "zu");
    REQUIRE_CMP(layout.stride, ==, 3 * sizeof(float), "zu");
    REQUIRE_CMP(layout.size, ==, 3 * sizeof(float), "zu");

    float src_vec[3] = {1.0f, 2.0f, 3.0f};
    float dst_vec[4] = {0};
    struct pl_var_layout host = pl_var_host_layout(0, &vec3);
    struct pl_var_layout packed = pl_std140_layout(0, &vec3);
    memcpy_layout(dst_vec, packed, src_vec, host);
    REQUIRE_FEQ(dst_vec[0], 1.0f, 1e-6);
    REQUIRE_FEQ(dst_vec[1], 2.0f, 1e-6);
    REQUIRE_FEQ(dst_vec[2], 3.0f, 1e-6);
    float roundtrip[3] = {0};
    memcpy_layout(roundtrip, host, dst_vec, packed);
    REQUIRE_FEQ(roundtrip[0], 1.0f, 1e-6);
    REQUIRE_FEQ(roundtrip[2], 3.0f, 1e-6);
}
