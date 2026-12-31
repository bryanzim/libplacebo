
#include <vulkan/vulkan.h>

#include "vulkan/command.h"

#include "gpu_tests.h"
#include "vulkan/gpu.h"

#include <libplacebo/renderer.h>
#include <libplacebo/vulkan.h>

#include <string.h>

static void vulkan_interop_tests(pl_vulkan pl_vk, enum pl_handle_type handle_type)
{
    pl_gpu gpu = pl_vk->gpu;
    printf("testing vulkan interop for handle type 0x%x\n", handle_type);

    if (gpu->export_caps.buf & handle_type)
    {
        pl_buf buf = pl_buf_create(gpu, pl_buf_params(.size = 1024, .export_handle = handle_type, ));

        REQUIRE(buf);
        REQUIRE_HANDLE(buf->shared_mem, handle_type);
        REQUIRE_CMP(buf->shared_mem.size, >=, buf->params.size, "zu");
        REQUIRE(pl_buf_export(gpu, buf));
        pl_buf_destroy(gpu, &buf);
    }

    pl_fmt fmt = pl_find_fmt(gpu, PL_FMT_UNORM, 1, 0, 0, PL_FMT_CAP_BLITTABLE);
    if (!fmt)
    {
        return;
    }

    if ((handle_type == PL_HANDLE_DMA_BUF) && !fmt->num_modifiers)
    {
        return;
    }

    // Test interop API
    if (gpu->export_caps.tex & handle_type)
    {
        VkSemaphore sem =
            pl_vulkan_sem_create(gpu, pl_vulkan_sem_params(.type = VK_SEMAPHORE_TYPE_TIMELINE, .initial_value = 0, ));

        pl_tex tex = pl_tex_create(
            gpu, pl_tex_params(.w = 32, .h = 32, .format = fmt, .blit_dst = true, .export_handle = handle_type, ));

        REQUIRE(sem);
        REQUIRE(tex);

        REQUIRE(pl_vulkan_hold_ex(gpu, pl_vulkan_hold_params(.tex = tex, .layout = VK_IMAGE_LAYOUT_GENERAL,
                                                             .qf = VK_QUEUE_FAMILY_EXTERNAL, .semaphore = {sem, 1}, )));

        pl_vulkan_release_ex(gpu, pl_vulkan_release_params(.tex = tex, .layout = VK_IMAGE_LAYOUT_GENERAL,
                                                           .qf = VK_QUEUE_FAMILY_EXTERNAL, .semaphore = {sem, 1}, ));

        pl_tex_clear(gpu, tex, (float[4]){0});
        pl_gpu_finish(gpu);
        REQUIRE(!pl_tex_poll(gpu, tex, 0));

        pl_vulkan_sem_destroy(gpu, &sem);
        pl_tex_destroy(gpu, &tex);
    }
}

static void vulkan_wrap_tests(pl_vulkan vk)
{
    pl_gpu gpu = vk->gpu;
    printf("testing vulkan wrap/unwrap\n");
    REQUIRE(pl_vulkan_get(gpu) == vk);

    pl_fmt fmt = pl_find_fmt(gpu, PL_FMT_UNORM, 4, 8, 8, PL_FMT_CAP_SAMPLEABLE | PL_FMT_CAP_RENDERABLE);
    if (!fmt)
    {
        return;
    }

    pl_tex tex =
        pl_tex_create(gpu, pl_tex_params(.w = 16, .h = 16, .format = fmt, .sampleable = true, .renderable = true, ));
    REQUIRE(tex);
    VkFormat vk_fmt = VK_FORMAT_UNDEFINED;
    VkImageUsageFlags usage = 0;
    VkImage image = pl_vulkan_unwrap(gpu, tex, &vk_fmt, &usage);
    REQUIRE(image);
    REQUIRE(vk_fmt != VK_FORMAT_UNDEFINED);
    REQUIRE(usage);
    pl_tex_destroy(gpu, &tex);
}

static void vulkan_swapchain_tests(pl_vulkan vk, VkSurfaceKHR surf)
{
    if (!surf)
    {
        return;
    }

    printf("testing vulkan swapchain\n");
    pl_gpu gpu = vk->gpu;
    pl_swapchain sw;
    sw = pl_vulkan_create_swapchain(vk, pl_vulkan_swapchain_params(.surface = surf, ));
    REQUIRE(sw);

    // Attempt actually initializing the swapchain
    int w = 640, h = 480;
    REQUIRE(pl_swapchain_resize(sw, &w, &h));
    REQUIRE_CMP(pl_swapchain_latency(sw), >=, 0, "d");
    pl_swapchain_colorspace_hint(sw, &pl_color_space_srgb);

    enum
    {
        IW = 16,
        IH = 16
    };
    uint8_t src[IH][IW][4];
    memset(src, 0x5A, sizeof(src));
    for (int y = 0; y < IH; ++y)
    {
        for (int x = 0; x < IW; ++x)
        {
            src[y][x][3] = 255;
        }
    }
    pl_fmt img_fmt = pl_find_named_fmt(gpu, "rgba8");
    pl_tex img = NULL;
    pl_renderer rr = pl_renderer_create(gpu->log, gpu);
    REQUIRE(rr);
    if (img_fmt)
    {
        img = pl_tex_create(
            gpu, pl_tex_params(.w = IW, .h = IH, .format = img_fmt, .sampleable = true, .initial_data = src, ));
    }

    for (int i = 0; i < 10; ++i)
    {
        struct pl_swapchain_frame frame;
        REQUIRE(pl_swapchain_start_frame(sw, &frame));
        struct pl_frame target;
        pl_frame_from_swapchain(&target, &frame);
        if (img)
        {
            struct pl_frame image = {
                .num_planes = 1,
                .planes[0] =
                    {
                        .texture = img,
                        .components = 4,
                        .component_mapping = {0, 1, 2, 3},
                    },
                .repr = pl_color_repr_rgb,
                .color = pl_color_space_srgb,
                .crop = {0, 0, IW, IH},
            };
            REQUIRE(pl_render_image(rr, &image, &target, NULL));
        }
        else if (frame.fbo->params.blit_dst)
        {
            pl_tex_clear(gpu, frame.fbo, (float[4]){0});
        }

        REQUIRE(pl_swapchain_submit_frame(sw));
        pl_swapchain_swap_buffers(sw);

        // Try resizing the swapchain in the middle of rendering
        if (i == 5)
        {
            w = 320;
            h = 240;
            REQUIRE(pl_swapchain_resize(sw, &w, &h));
        }
    }

    pl_renderer_destroy(&rr);
    pl_tex_destroy(gpu, &img);
    pl_swapchain_destroy(&sw);
}

static void vulkan_ext_features_tests(void)
{
    const VkPhysicalDeviceFeatures2 none = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
    };

    // A feature can be in the struct of its extension or in the one of the
    // version that the extension was promoted to
    const char *ext = VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME;
    REQUIRE(!vk_ext_features_enabled(ext, &none));
    REQUIRE(
        vk_ext_features_enabled(ext, &(VkPhysicalDeviceFeatures2){
                                         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                                         .pNext =
                                             &(VkPhysicalDeviceSynchronization2Features){
                                                 .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES,
                                                 .synchronization2 = true,
                                             },
                                     }));
    REQUIRE(vk_ext_features_enabled(ext, &(VkPhysicalDeviceFeatures2){
                                             .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                                             .pNext =
                                                 &(VkPhysicalDeviceVulkan13Features){
                                                     .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
                                                     .synchronization2 = true,
                                                 },
                                         }));
    REQUIRE(!vk_ext_features_enabled(ext, &(VkPhysicalDeviceFeatures2){
                                              .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                                              .pNext =
                                                  &(VkPhysicalDeviceVulkan13Features){
                                                      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
                                                      .maintenance4 = true,
                                                  },
                                          }));

    // One of several features is enough for this extension
    ext = VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME;
    REQUIRE(!vk_ext_features_enabled(ext, &none));
    REQUIRE(vk_ext_features_enabled(ext, &(VkPhysicalDeviceFeatures2){
                                             .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                                             .pNext =
                                                 &(VkPhysicalDeviceVulkan12Features){
                                                     .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                                     .shaderInt8 = true,
                                                 },
                                         }));

    // No features, and features that only come with other extensions
    REQUIRE(vk_ext_features_enabled(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME, &none));
    REQUIRE(vk_ext_features_enabled(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME, &none));
}

int main()
{
    vulkan_ext_features_tests();

    pl_log log = pl_test_logger();
    pl_vk_inst inst = pl_vk_inst_create(log, pl_vk_inst_params(.debug = true, .debug_extra = true,
                                                               .get_proc_addr = vkGetInstanceProcAddr,
                                                               .opt_extensions =
                                                                   (const char *[]){
                                                                       VK_KHR_SURFACE_EXTENSION_NAME,
                                                                       VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME,
                                                                   },
                                                               .num_opt_extensions = 2, ));

    if (!inst)
    {
        return SKIP;
    }

    PL_VK_LOAD_FUN(inst->instance, EnumeratePhysicalDevices, inst->get_proc_addr);
    PL_VK_LOAD_FUN(inst->instance, GetPhysicalDeviceProperties, inst->get_proc_addr);

    uint32_t num = 0;
    EnumeratePhysicalDevices(inst->instance, &num, NULL);
    if (!num)
    {
        return SKIP;
    }

    VkPhysicalDevice *devices = calloc(num, sizeof(*devices));
    if (!devices)
    {
        return 1;
    }
    EnumeratePhysicalDevices(inst->instance, &num, devices);

    VkSurfaceKHR surf = VK_NULL_HANDLE;

    PL_VK_LOAD_FUN(inst->instance, CreateHeadlessSurfaceEXT, inst->get_proc_addr);
    if (CreateHeadlessSurfaceEXT)
    {
        VkHeadlessSurfaceCreateInfoEXT info = {
            .sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT,
        };

        VkResult res = CreateHeadlessSurfaceEXT(inst->instance, &info, NULL, &surf);
        REQUIRE_CMP(res, ==, VK_SUCCESS, "u");
    }

    // Make sure choosing any device works
    VkPhysicalDevice dev;
    dev = pl_vulkan_choose_device(log, pl_vulkan_device_params(.instance = inst->instance,
                                                               .get_proc_addr = inst->get_proc_addr,
                                                               .allow_software = true, .surface = surf, ));
    if (!dev)
    {
        return SKIP;
    }

    // Test all attached devices
    for (int i = 0; i < num; ++i)
    {
        VkPhysicalDeviceProperties props = {0};
        GetPhysicalDeviceProperties(devices[i], &props);
#ifndef CI_ALLOW_SW
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
        {
            printf("Skipping device %d: %s\n", i, props.deviceName);
            continue;
        }
#endif
        printf("Testing device %d: %s\n", i, props.deviceName);

        // Make sure we can choose this device by name
        dev = pl_vulkan_choose_device(log, pl_vulkan_device_params(.instance = inst->instance,
                                                                   .get_proc_addr = inst->get_proc_addr,
                                                                   .device_name = props.deviceName, ));
        REQUIRE_CMP(dev, ==, devices[i], "p");

        struct pl_vulkan_params params =
            *pl_vulkan_params(.instance = inst->instance, .get_proc_addr = inst->get_proc_addr, .device = devices[i],
                              .queue_count = 8, // test inter-queue stuff
                              .surface = surf, );

        pl_vulkan vk = pl_vulkan_create(log, &params);
        if (!vk)
        {
            continue;
        }

        gpu_shader_tests(vk->gpu);
        vulkan_wrap_tests(vk);
        vulkan_swapchain_tests(vk, surf);

        // Print heap statistics
        pl_vk_print_heap(vk->gpu, PL_LOG_DEBUG);

        // Test importing this context via the vulkan interop API
        pl_vulkan vk2 = pl_vulkan_import(
            log, pl_vulkan_import_params(.instance = vk->instance, .get_proc_addr = inst->get_proc_addr,
                                         .phys_device = vk->phys_device, .device = vk->device,

                                         .extensions = vk->extensions, .num_extensions = vk->num_extensions,
                                         .features = vk->features, .queue_graphics = vk->queue_graphics,
                                         .queue_compute = vk->queue_compute, .queue_transfer = vk->queue_transfer, ));
        REQUIRE(vk2);
        REQUIRE_CMP(vk2->num_extensions, ==, vk->num_extensions, "d");
        pl_vulkan_destroy(&vk2);

        // Run these tests last because they disable some validation layers
#ifdef PL_HAVE_UNIX
        vulkan_interop_tests(vk, PL_HANDLE_FD);
        vulkan_interop_tests(vk, PL_HANDLE_DMA_BUF);
#endif
#ifdef PL_HAVE_WIN32
        vulkan_interop_tests(vk, PL_HANDLE_WIN32);
        vulkan_interop_tests(vk, PL_HANDLE_WIN32_KMT);
#endif
        gpu_interop_tests(vk->gpu);
        pl_vulkan_destroy(&vk);

        // Re-run the same export/import tests with async queues disabled
        params.async_compute = false;
        params.async_transfer = false;
        vk = pl_vulkan_create(log, &params);
        REQUIRE(vk); // it succeeded the first time

#ifdef PL_HAVE_UNIX
        vulkan_interop_tests(vk, PL_HANDLE_FD);
        vulkan_interop_tests(vk, PL_HANDLE_DMA_BUF);
#endif
#ifdef PL_HAVE_WIN32
        vulkan_interop_tests(vk, PL_HANDLE_WIN32);
        vulkan_interop_tests(vk, PL_HANDLE_WIN32_KMT);
#endif
        gpu_interop_tests(vk->gpu);
        pl_vulkan_destroy(&vk);

        // Reduce log spam after first tested device
        pl_log_level_update(log, PL_LOG_INFO);
    }

    if (surf)
    {
        vkDestroySurfaceKHR(inst->instance, surf, NULL);
    }
    pl_vk_inst_destroy(&inst);
    pl_log_destroy(&log);
    free(devices);
}
