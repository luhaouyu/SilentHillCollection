// Reusable Native Vulkan 1.1 PS2 GS SDK — Mobile TBDR Vulkan Backend Implementation
// Zero PCSX2 dependency. Zero runtime glslang. Precompiled SPIR-V 1.0 + standard Vulkan 1.0 descriptors (Mali-G57 safe).

#define VK_NO_PROTOTYPES 1
#ifdef __ANDROID__
#define VK_USE_PLATFORM_ANDROID_KHR 1
#include <android/native_window.h>
#endif

#include <vulkan/vulkan.h>

#include "vk_gs_backend.hpp"
#include "vk_gs_gif.hpp"
#include "vk_gs_shaders.hpp"
#include "vk_gs_vram.hpp"

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace ps2::gs::vk_native {

namespace {

// ============================================================================
// Dynamic Vulkan 1.0/1.1 Function Loader (no -lvulkan clash with pcsx2-gs)
// ============================================================================

struct VkApi {
    void* lib = nullptr;
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
    PFN_vkCreateInstance vkCreateInstance = nullptr;
    PFN_vkDestroyInstance vkDestroyInstance = nullptr;
    PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices = nullptr;
    PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetPhysicalDeviceFormatProperties vkGetPhysicalDeviceFormatProperties = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR vkGetPhysicalDeviceSurfaceSupportKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR vkGetPhysicalDeviceSurfaceCapabilitiesKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR vkGetPhysicalDeviceSurfaceFormatsKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR vkGetPhysicalDeviceSurfacePresentModesKHR = nullptr;
    PFN_vkCreateDevice vkCreateDevice = nullptr;
    PFN_vkDestroyDevice vkDestroyDevice = nullptr;
    PFN_vkGetDeviceQueue vkGetDeviceQueue = nullptr;
    PFN_vkDeviceWaitIdle vkDeviceWaitIdle = nullptr;
    PFN_vkDestroySurfaceKHR vkDestroySurfaceKHR = nullptr;
#ifdef __ANDROID__
    PFN_vkCreateAndroidSurfaceKHR vkCreateAndroidSurfaceKHR = nullptr;
#endif
    PFN_vkCreateSwapchainKHR vkCreateSwapchainKHR = nullptr;
    PFN_vkDestroySwapchainKHR vkDestroySwapchainKHR = nullptr;
    PFN_vkGetSwapchainImagesKHR vkGetSwapchainImagesKHR = nullptr;
    PFN_vkAcquireNextImageKHR vkAcquireNextImageKHR = nullptr;
    PFN_vkQueuePresentKHR vkQueuePresentKHR = nullptr;
    PFN_vkCreateCommandPool vkCreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool vkDestroyCommandPool = nullptr;
    PFN_vkResetCommandPool vkResetCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers = nullptr;
    PFN_vkBeginCommandBuffer vkBeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer vkEndCommandBuffer = nullptr;
    PFN_vkQueueSubmit vkQueueSubmit = nullptr;
    PFN_vkCreateFence vkCreateFence = nullptr;
    PFN_vkDestroyFence vkDestroyFence = nullptr;
    PFN_vkWaitForFences vkWaitForFences = nullptr;
    PFN_vkResetFences vkResetFences = nullptr;
    PFN_vkCreateSemaphore vkCreateSemaphore = nullptr;
    PFN_vkDestroySemaphore vkDestroySemaphore = nullptr;
    PFN_vkCreateImage vkCreateImage = nullptr;
    PFN_vkDestroyImage vkDestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements = nullptr;
    PFN_vkBindImageMemory vkBindImageMemory = nullptr;
    PFN_vkCreateImageView vkCreateImageView = nullptr;
    PFN_vkDestroyImageView vkDestroyImageView = nullptr;
    PFN_vkCreateSampler vkCreateSampler = nullptr;
    PFN_vkDestroySampler vkDestroySampler = nullptr;
    PFN_vkCreateBuffer vkCreateBuffer = nullptr;
    PFN_vkDestroyBuffer vkDestroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements = nullptr;
    PFN_vkBindBufferMemory vkBindBufferMemory = nullptr;
    PFN_vkAllocateMemory vkAllocateMemory = nullptr;
    PFN_vkFreeMemory vkFreeMemory = nullptr;
    PFN_vkMapMemory vkMapMemory = nullptr;
    PFN_vkUnmapMemory vkUnmapMemory = nullptr;
    PFN_vkCreateRenderPass vkCreateRenderPass = nullptr;
    PFN_vkDestroyRenderPass vkDestroyRenderPass = nullptr;
    PFN_vkCreateFramebuffer vkCreateFramebuffer = nullptr;
    PFN_vkDestroyFramebuffer vkDestroyFramebuffer = nullptr;
    PFN_vkCreateShaderModule vkCreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule vkDestroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout = nullptr;
    PFN_vkCreateDescriptorPool vkCreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool = nullptr;
    PFN_vkResetDescriptorPool vkResetDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets = nullptr;
    PFN_vkCreatePipelineLayout vkCreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout = nullptr;
    PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines = nullptr;
    PFN_vkDestroyPipeline vkDestroyPipeline = nullptr;
    PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier = nullptr;
    PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage = nullptr;
    PFN_vkCmdCopyImage vkCmdCopyImage = nullptr;
    PFN_vkCmdBeginRenderPass vkCmdBeginRenderPass = nullptr;
    PFN_vkCmdEndRenderPass vkCmdEndRenderPass = nullptr;
    PFN_vkCmdBindPipeline vkCmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets = nullptr;
    PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers = nullptr;
    PFN_vkCmdSetViewport vkCmdSetViewport = nullptr;
    PFN_vkCmdSetScissor vkCmdSetScissor = nullptr;
    PFN_vkCmdSetBlendConstants vkCmdSetBlendConstants = nullptr;
    PFN_vkCmdPushConstants vkCmdPushConstants = nullptr;
    PFN_vkCmdDraw vkCmdDraw = nullptr;

    bool load_global() {
        if (!lib) {
            lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
            if (!lib) lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
        }
        if (!lib) return false;
        vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
        if (!vkGetInstanceProcAddr) return false;
        vkCreateInstance = reinterpret_cast<PFN_vkCreateInstance>(vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance"));
        return vkCreateInstance != nullptr;
    }

    template <typename Fn>
    void load_inst(VkInstance inst, Fn& fn, const char* name) {
        fn = reinterpret_cast<Fn>(vkGetInstanceProcAddr(inst, name));
    }

    bool load_instance_fns(VkInstance inst) {
#define L(f) load_inst(inst, f, #f)
        L(vkDestroyInstance);
        L(vkEnumeratePhysicalDevices);
        L(vkGetPhysicalDeviceProperties);
        L(vkGetPhysicalDeviceMemoryProperties);
        L(vkGetPhysicalDeviceFormatProperties);
        L(vkGetPhysicalDeviceQueueFamilyProperties);
        L(vkGetPhysicalDeviceSurfaceSupportKHR);
        L(vkGetPhysicalDeviceSurfaceCapabilitiesKHR);
        L(vkGetPhysicalDeviceSurfaceFormatsKHR);
        L(vkGetPhysicalDeviceSurfacePresentModesKHR);
        L(vkCreateDevice);
        L(vkDestroyDevice);
        L(vkGetDeviceQueue);
        L(vkDeviceWaitIdle);
        L(vkDestroySurfaceKHR);
#ifdef __ANDROID__
        L(vkCreateAndroidSurfaceKHR);
#endif
        L(vkCreateSwapchainKHR);
        L(vkDestroySwapchainKHR);
        L(vkGetSwapchainImagesKHR);
        L(vkAcquireNextImageKHR);
        L(vkQueuePresentKHR);
        L(vkCreateCommandPool);
        L(vkDestroyCommandPool);
        L(vkResetCommandPool);
        L(vkAllocateCommandBuffers);
        L(vkBeginCommandBuffer);
        L(vkEndCommandBuffer);
        L(vkQueueSubmit);
        L(vkCreateFence);
        L(vkDestroyFence);
        L(vkWaitForFences);
        L(vkResetFences);
        L(vkCreateSemaphore);
        L(vkDestroySemaphore);
        L(vkCreateImage);
        L(vkDestroyImage);
        L(vkGetImageMemoryRequirements);
        L(vkBindImageMemory);
        L(vkCreateImageView);
        L(vkDestroyImageView);
        L(vkCreateSampler);
        L(vkDestroySampler);
        L(vkCreateBuffer);
        L(vkDestroyBuffer);
        L(vkGetBufferMemoryRequirements);
        L(vkBindBufferMemory);
        L(vkAllocateMemory);
        L(vkFreeMemory);
        L(vkMapMemory);
        L(vkUnmapMemory);
        L(vkCreateRenderPass);
        L(vkDestroyRenderPass);
        L(vkCreateFramebuffer);
        L(vkDestroyFramebuffer);
        L(vkCreateShaderModule);
        L(vkDestroyShaderModule);
        L(vkCreateDescriptorSetLayout);
        L(vkDestroyDescriptorSetLayout);
        L(vkCreateDescriptorPool);
        L(vkDestroyDescriptorPool);
        L(vkResetDescriptorPool);
        L(vkAllocateDescriptorSets);
        L(vkUpdateDescriptorSets);
        L(vkCreatePipelineLayout);
        L(vkDestroyPipelineLayout);
        L(vkCreateGraphicsPipelines);
        L(vkDestroyPipeline);
        L(vkCmdPipelineBarrier);
        L(vkCmdCopyBufferToImage);
        L(vkCmdCopyImage);
        L(vkCmdBeginRenderPass);
        L(vkCmdEndRenderPass);
        L(vkCmdBindPipeline);
        L(vkCmdBindDescriptorSets);
        L(vkCmdBindVertexBuffers);
        L(vkCmdSetViewport);
        L(vkCmdSetScissor);
        L(vkCmdSetBlendConstants);
        L(vkCmdPushConstants);
        L(vkCmdDraw);
#undef L
        return vkEnumeratePhysicalDevices && vkCreateDevice && vkCreateGraphicsPipelines;
    }
};

// ============================================================================
// GPU Resource Types
// ============================================================================

struct GsPushConstants {
    float fog_r, fog_g, fog_b, fog_en;
    std::uint32_t flags0, flags1, flags2, flags3;
};

struct PresentPushConstants {
    float u0, v0, u1, v1;
    float x0, y0, x1, y1;
};

struct PipelineKey {
    std::uint8_t topo = 0;       // 0=tri, 1=line, 2=point
    std::uint8_t ztest = 1;      // 0=never, 1=always, 2=gequal, 3=greater
    std::uint8_t zwrite = 1;     // 0/1
    std::uint8_t blend_en = 0;   // 0/1
    std::uint8_t blend_op = 0;   // 0=add, 1=sub, 2=revsub
    std::uint8_t src_rgb = 1;    // VkBlendFactor
    std::uint8_t dst_rgb = 0;    // VkBlendFactor
    std::uint8_t color_mask = 0xF;

    bool operator==(const PipelineKey&) const = default;
};

struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& k) const noexcept {
        std::uint64_t v = 0;
        std::memcpy(&v, &k, sizeof(k));
        v ^= v >> 33;
        v *= 0xFF51AFD7ED558CCDull;
        v ^= v >> 33;
        return static_cast<std::size_t>(v);
    }
};

struct TexCacheKey {
    std::uint32_t tbp = 0;
    std::uint32_t tbw = 0;
    std::uint32_t psm = 0;
    std::uint32_t tw = 0;
    std::uint32_t th = 0;
    std::uint64_t clut_hash = 0;

    bool operator==(const TexCacheKey&) const = default;
};

struct TexCacheKeyHash {
    std::size_t operator()(const TexCacheKey& k) const noexcept {
        std::uint64_t h = 0xCBF29CE484222325ull;
        auto mix = [&](std::uint64_t x) {
            h ^= x;
            h *= 0x100000001B3ull;
        };
        mix(k.tbp);
        mix(k.tbw);
        mix(k.psm);
        mix(k.tw);
        mix(k.th);
        mix(k.clut_hash);
        return static_cast<std::size_t>(h);
    }
};

struct GpuTexture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    std::uint32_t w = 0, h = 0;
    std::uint64_t version = 0;
    std::uint64_t last_used_frame = 0;
};

struct GpuRenderTarget {
    std::uint32_t fbp = 0;
    std::uint32_t logical_w = 640, logical_h = 448;
    std::uint32_t phys_w = 640, phys_h = 448;
    VkImage color_img = VK_NULL_HANDLE;
    VkDeviceMemory color_mem = VK_NULL_HANDLE;
    VkImageView color_view = VK_NULL_HANDLE;
    VkImage depth_img = VK_NULL_HANDLE;
    VkDeviceMemory depth_mem = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;
    VkFramebuffer fb = VK_NULL_HANDLE;
    VkImageLayout color_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool initialized = false;
    std::uint64_t last_draw_frame = 0;
    std::uint64_t last_draw_gen = 0;
};

constexpr int kFramesInFlight = 2;
constexpr VkDeviceSize kVertexRingBytes = 8u * 1024u * 1024u;   // 8 MiB per frame
constexpr VkDeviceSize kStagingRingBytes = 16u * 1024u * 1024u; // 16 MiB per frame
constexpr std::size_t kMaxCachedTextures = 512;

struct FrameSync {
    VkCommandPool cmd_pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore img_avail = VK_NULL_HANDLE;
    VkSemaphore render_done = VK_NULL_HANDLE;
    VkDescriptorPool desc_pool = VK_NULL_HANDLE;
    VkBuffer vbo = VK_NULL_HANDLE;
    VkDeviceMemory vbo_mem = VK_NULL_HANDLE;
    std::uint8_t* vbo_map = nullptr;
    VkDeviceSize vbo_offset = 0;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory staging_mem = VK_NULL_HANDLE;
    std::uint8_t* staging_map = nullptr;
    VkDeviceSize staging_offset = 0;
    bool recording = false;
};

// ============================================================================
// Native Vulkan 1.1 PS2 GS Renderer Engine
// ============================================================================

class VkNativeGs {
public:
    GsVram vram;
    GsGifParser gif{vram};

    VkApi vk{};
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties mem_props{};
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queue_family = 0;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swap_fmt = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat depth_fmt = VK_FORMAT_D24_UNORM_S8_UINT;
    VkExtent2D swap_extent{1280, 720};
    std::vector<VkImage> swap_images;
    std::vector<VkImageView> swap_views;
    std::vector<VkFramebuffer> swap_fbs;

    VkRenderPass rt_pass_load = VK_NULL_HANDLE;
    VkRenderPass rt_pass_clear = VK_NULL_HANDLE;
    VkRenderPass present_pass = VK_NULL_HANDLE;

    VkDescriptorSetLayout desc_layout = VK_NULL_HANDLE;
    VkPipelineLayout draw_layout = VK_NULL_HANDLE;
    VkPipelineLayout present_layout = VK_NULL_HANDLE;
    VkShaderModule draw_vs = VK_NULL_HANDLE;
    VkShaderModule draw_fs = VK_NULL_HANDLE;
    VkShaderModule present_vs = VK_NULL_HANDLE;
    VkShaderModule present_fs = VK_NULL_HANDLE;
    VkPipeline present_pipe = VK_NULL_HANDLE;
    VkSampler sampler_linear = VK_NULL_HANDLE;
    VkSampler sampler_nearest = VK_NULL_HANDLE;

    GpuTexture white_tex{};
    GpuTexture scanout_tex{};
    GpuTexture feedback_tex{};

    FrameSync frames[kFramesInFlight]{};
    int frame_idx = 0;
    std::uint64_t frame_num = 1;

    std::unordered_map<PipelineKey, VkPipeline, PipelineKeyHash> pipelines;
    std::unordered_map<TexCacheKey, GpuTexture, TexCacheKeyHash> tex_cache;
    std::unordered_map<std::uint32_t, GpuRenderTarget> rt_pool;

    // Window & options
    void* win_native = nullptr;
    std::uint32_t win_w = 1280, win_h = 720;
    std::uint32_t scale = 1;
    bool widescreen = true;
    bool opened = false;
    bool swapchain_dirty = false;

    // Active render pass tracking inside current command buffer
    GpuRenderTarget* active_rt = nullptr;

    // Stats & scratch buffers
    std::uint64_t total_draws = 0;
    std::uint64_t total_reads = 0;
    std::uint64_t total_tex_uploads = 0;
    double total_busy_ms = 0.0;
    double last_frame_ms = 0.0;
    std::vector<std::uint32_t> scratch_rgba;
    std::vector<std::uint32_t> last_picture_rgba;
    std::uint32_t last_picture_w = 0, last_picture_h = 0;

    std::uint32_t find_memory_type(std::uint32_t bits, VkMemoryPropertyFlags req) const {
        for (std::uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
            if ((bits & (1u << i)) && (mem_props.memoryTypes[i].propertyFlags & req) == req) return i;
        }
        return 0;
    }

    bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                       VkBuffer& out_buf, VkDeviceMemory& out_mem, std::uint8_t** out_map = nullptr) {
        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = size;
        bci.usage = usage;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vk.vkCreateBuffer(device, &bci, nullptr, &out_buf) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vk.vkGetBufferMemoryRequirements(device, out_buf, &mr);
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = find_memory_type(mr.memoryTypeBits, props);
        if (vk.vkAllocateMemory(device, &mai, nullptr, &out_mem) != VK_SUCCESS) return false;
        if (vk.vkBindBufferMemory(device, out_buf, out_mem, 0) != VK_SUCCESS) return false;
        if (out_map) {
            void* p = nullptr;
            if (vk.vkMapMemory(device, out_mem, 0, size, 0, &p) != VK_SUCCESS) return false;
            *out_map = static_cast<std::uint8_t*>(p);
        }
        return true;
    }

    bool create_image_2d(std::uint32_t w, std::uint32_t h, VkFormat fmt, VkImageUsageFlags usage,
                         VkImageAspectFlags aspect, VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = fmt;
        ici.extent = {w, h, 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = usage;
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vk.vkCreateImage(device, &ici, nullptr, &img) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vk.vkGetImageMemoryRequirements(device, img, &mr);
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = find_memory_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vk.vkAllocateMemory(device, &mai, nullptr, &mem) != VK_SUCCESS) return false;
        if (vk.vkBindImageMemory(device, img, mem, 0) != VK_SUCCESS) return false;
        VkImageViewCreateInfo ivci{};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = img;
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = fmt;
        ivci.subresourceRange = {aspect, 0, 1, 0, 1};
        return vk.vkCreateImageView(device, &ivci, nullptr, &view) == VK_SUCCESS;
    }

    void destroy_texture(GpuTexture& t) {
        if (t.view) vk.vkDestroyImageView(device, t.view, nullptr);
        if (t.image) vk.vkDestroyImage(device, t.image, nullptr);
        if (t.mem) vk.vkFreeMemory(device, t.mem, nullptr);
        t = {};
    }

    void destroy_rt(GpuRenderTarget& rt) {
        if (rt.fb) vk.vkDestroyFramebuffer(device, rt.fb, nullptr);
        if (rt.color_view) vk.vkDestroyImageView(device, rt.color_view, nullptr);
        if (rt.color_img) vk.vkDestroyImage(device, rt.color_img, nullptr);
        if (rt.color_mem) vk.vkFreeMemory(device, rt.color_mem, nullptr);
        if (rt.depth_view) vk.vkDestroyImageView(device, rt.depth_view, nullptr);
        if (rt.depth_img) vk.vkDestroyImage(device, rt.depth_img, nullptr);
        if (rt.depth_mem) vk.vkFreeMemory(device, rt.depth_mem, nullptr);
        rt = {};
    }

    void transition_image(VkCommandBuffer cmd, VkImage img, VkImageAspectFlags aspect,
                          VkImageLayout old_l, VkImageLayout new_l,
                          VkAccessFlags src_acc, VkAccessFlags dst_acc,
                          VkPipelineStageFlags src_stg, VkPipelineStageFlags dst_stg) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = src_acc;
        b.dstAccessMask = dst_acc;
        b.oldLayout = old_l;
        b.newLayout = new_l;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img;
        b.subresourceRange = {aspect, 0, 1, 0, 1};
        vk.vkCmdPipelineBarrier(cmd, src_stg, dst_stg, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    void end_active_rt_pass(VkCommandBuffer cmd) {
        if (!active_rt) return;
        vk.vkCmdEndRenderPass(cmd);
        active_rt->color_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        active_rt = nullptr;
    }

    void ensure_frame_recording() {
        FrameSync& f = frames[frame_idx];
        if (f.recording) return;
        vk.vkWaitForFences(device, 1, &f.fence, VK_TRUE, UINT64_MAX);
        vk.vkResetFences(device, 1, &f.fence);
        vk.vkResetCommandPool(device, f.cmd_pool, 0);
        vk.vkResetDescriptorPool(device, f.desc_pool, 0);
        f.vbo_offset = 0;
        f.staging_offset = 0;

        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vk.vkBeginCommandBuffer(f.cmd, &bi);
        f.recording = true;
    }

    bool upload_rgba_to_texture(GpuTexture& tex, std::uint32_t w, std::uint32_t h, const std::uint32_t* rgba) {
        FrameSync& f = frames[frame_idx];
        const VkDeviceSize bytes = VkDeviceSize(w) * h * 4u;
        const VkDeviceSize aligned = (f.staging_offset + 15u) & ~VkDeviceSize(15u);
        if (aligned + bytes > kStagingRingBytes) return false;

        end_active_rt_pass(f.cmd);

        if (tex.w != w || tex.h != h || !tex.image) {
            if (tex.image) {
                // Safe only if we recreate a fresh image; wait idle for rare size change
                vk.vkDeviceWaitIdle(device);
                destroy_texture(tex);
            }
            if (!create_image_2d(w, h, VK_FORMAT_R8G8B8A8_UNORM,
                                 VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                 VK_IMAGE_ASPECT_COLOR_BIT, tex.image, tex.mem, tex.view)) {
                return false;
            }
            tex.w = w;
            tex.h = h;
        }

        std::memcpy(f.staging_map + aligned, rgba, bytes);
        f.staging_offset = aligned + bytes;

        transition_image(f.cmd, tex.image, VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         0, VK_ACCESS_TRANSFER_WRITE_BIT,
                         VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

        VkBufferImageCopy region{};
        region.bufferOffset = aligned;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {w, h, 1};
        vk.vkCmdCopyBufferToImage(f.cmd, f.staging, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

        transition_image(f.cmd, tex.image, VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        return true;
    }

    GpuRenderTarget* get_or_create_rt(std::uint32_t fbp, std::uint32_t logical_w, std::uint32_t logical_h) {
        auto it = rt_pool.find(fbp);
        const std::uint32_t pw = std::clamp<std::uint32_t>(logical_w * scale, 64u, 2048u);
        const std::uint32_t ph = std::clamp<std::uint32_t>(logical_h * scale, 64u, 2048u);
        if (it != rt_pool.end()) {
            if (it->second.phys_w == pw && it->second.phys_h == ph) {
                it->second.logical_w = logical_w;
                it->second.logical_h = logical_h;
                return &it->second;
            }
            end_active_rt_pass(frames[frame_idx].cmd);
            vk.vkDeviceWaitIdle(device);
            destroy_rt(it->second);
            rt_pool.erase(it);
        }

        GpuRenderTarget rt{};
        rt.fbp = fbp;
        rt.logical_w = logical_w;
        rt.logical_h = logical_h;
        rt.phys_w = pw;
        rt.phys_h = ph;
        if (!create_image_2d(pw, ph, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, rt.color_img, rt.color_mem, rt.color_view)) {
            return nullptr;
        }
        if (!create_image_2d(pw, ph, depth_fmt,
                             VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                             VK_IMAGE_ASPECT_DEPTH_BIT, rt.depth_img, rt.depth_mem, rt.depth_view)) {
            destroy_rt(rt);
            return nullptr;
        }
        VkImageView views[2] = {rt.color_view, rt.depth_view};
        VkFramebufferCreateInfo fbci{};
        fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbci.renderPass = rt_pass_load;
        fbci.attachmentCount = 2;
        fbci.pAttachments = views;
        fbci.width = pw;
        fbci.height = ph;
        fbci.layers = 1;
        if (vk.vkCreateFramebuffer(device, &fbci, nullptr, &rt.fb) != VK_SUCCESS) {
            destroy_rt(rt);
            return nullptr;
        }
        auto [ins, ok] = rt_pool.emplace(fbp, rt);
        return &ins->second;
    }

    VkImageView resolve_texture_view(const GsDrawKey& key) {
        if (!key.tme) return white_tex.view;
        const std::uint32_t tbp = static_cast<std::uint32_t>(key.tex0) & 0x3FFFu;
        const std::uint32_t tbw = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(key.tex0 >> 14) & 0x3Fu);
        const std::uint32_t psm = static_cast<std::uint32_t>(key.tex0 >> 20) & 0x3Fu;
        const std::uint32_t tw = 1u << std::min<std::uint32_t>(10u, static_cast<std::uint32_t>(key.tex0 >> 26) & 0xFu);
        const std::uint32_t th = 1u << std::min<std::uint32_t>(10u, static_cast<std::uint32_t>(key.tex0 >> 30) & 0xFu);

        // Hardware Render-to-Texture shortcut: if sampling an existing GPU Render Target
        if ((tbp & 31u) == 0u && (psm == PSMCT32 || psm == PSMCT24 || psm == PSMCT16 || psm == PSMCT16S)) {
            const std::uint32_t rt_fbp = tbp >> 5;
            auto rtit = rt_pool.find(rt_fbp);
            if (rtit != rt_pool.end() && rtit->second.initialized && rtit->second.last_draw_frame + 4 >= frame_num) {
                if (rt_fbp != key.fbp) {
                    return rtit->second.color_view;
                }
                // Self-feedback post-processing (e.g. SH3 blur/bloom/fog reading the RT being drawn):
                // Hardware GPU-to-GPU image copy instead of falling back to garbage CPU VRAM!
                if (vk.vkCmdCopyImage) {
                    FrameSync& f = frames[frame_idx];
                    end_active_rt_pass(f.cmd);
                    const std::uint32_t fw = rtit->second.phys_w;
                    const std::uint32_t fh = rtit->second.phys_h;
                    if (!feedback_tex.image || feedback_tex.w != fw || feedback_tex.h != fh) {
                        if (feedback_tex.image) {
                            vk.vkDeviceWaitIdle(device);
                            destroy_texture(feedback_tex);
                        }
                        if (create_image_2d(fw, fh, VK_FORMAT_R8G8B8A8_UNORM,
                                            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                            VK_IMAGE_ASPECT_COLOR_BIT, feedback_tex.image, feedback_tex.mem, feedback_tex.view)) {
                            feedback_tex.w = fw;
                            feedback_tex.h = fh;
                        }
                    }
                    if (feedback_tex.image) {
                        transition_image(f.cmd, rtit->second.color_img, VK_IMAGE_ASPECT_COLOR_BIT,
                                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                         VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                         VK_PIPELINE_STAGE_TRANSFER_BIT);
                        transition_image(f.cmd, feedback_tex.image, VK_IMAGE_ASPECT_COLOR_BIT,
                                         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                         0, VK_ACCESS_TRANSFER_WRITE_BIT,
                                         VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
                        VkImageCopy cp{};
                        cp.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                        cp.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                        cp.extent = {fw, fh, 1};
                        vk.vkCmdCopyImage(f.cmd, rtit->second.color_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                          feedback_tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
                        transition_image(f.cmd, rtit->second.color_img, VK_IMAGE_ASPECT_COLOR_BIT,
                                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                         VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT,
                                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
                        transition_image(f.cmd, feedback_tex.image, VK_IMAGE_ASPECT_COLOR_BIT,
                                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                         VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                                         VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
                        return feedback_tex.view;
                    }
                }
            }
        }

        TexCacheKey ck{};
        ck.tbp = tbp;
        ck.tbw = tbw;
        ck.psm = psm;
        ck.tw = tw;
        ck.th = th;
        ck.clut_hash = vram.clut_hash(key.tex0);

        const std::uint64_t ver = vram.texture_version(key.tex0);
        auto it = tex_cache.find(ck);
        if (it != tex_cache.end() && it->second.version == ver) {
            it->second.last_used_frame = frame_num;
            return it->second.view;
        }

        if (it == tex_cache.end() && tex_cache.size() >= kMaxCachedTextures) {
            // Evict least-recently-used texture to stay lean on low-end 3-4 GB RAM devices
            auto oldest = tex_cache.begin();
            for (auto iter = tex_cache.begin(); iter != tex_cache.end(); ++iter) {
                if (iter->second.last_used_frame < oldest->second.last_used_frame) oldest = iter;
            }
            if (oldest->second.last_used_frame + 2 < frame_num) {
                destroy_texture(oldest->second);
                tex_cache.erase(oldest);
            }
        }

        std::uint32_t dw = 0, dh = 0;
        vram.decode_texture(key.tex0, key.texa, dw, dh, scratch_rgba);
        GpuTexture& dst = tex_cache[ck];
        if (!upload_rgba_to_texture(dst, dw, dh, scratch_rgba.data())) {
            return white_tex.view;
        }
        ++total_tex_uploads;
        dst.version = ver;
        dst.last_used_frame = frame_num;
        return dst.view;
    }

    // Map PS2 ALPHA equation: Cout = (A - B) * C + D (A/B/D: 0=Cs, 1=Cd, 2=0; C: 0=As, 1=Ad, 2=FIX)
    static void map_ps2_blend(std::uint64_t alpha_reg, PipelineKey& pk, float& out_fix) {
        const std::uint32_t a = static_cast<std::uint32_t>(alpha_reg & 3u);
        const std::uint32_t b = static_cast<std::uint32_t>((alpha_reg >> 2) & 3u);
        const std::uint32_t c = static_cast<std::uint32_t>((alpha_reg >> 4) & 3u);
        const std::uint32_t d = static_cast<std::uint32_t>((alpha_reg >> 6) & 3u);
        const std::uint32_t fix = static_cast<std::uint32_t>((alpha_reg >> 32) & 0xFFu);
        out_fix = std::clamp(float(fix) * (1.0f / 128.0f), 0.0f, 1.0f);

        auto cf = [&]() -> VkBlendFactor {
            if (c == 0u) return VK_BLEND_FACTOR_SRC_ALPHA;
            if (c == 1u) return VK_BLEND_FACTOR_DST_ALPHA;
            return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        };
        auto inv_cf = [&]() -> VkBlendFactor {
            if (c == 0u) return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            if (c == 1u) return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
            return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        };

        pk.blend_op = 0;  // ADD
        if (a == 0u && b == 1u && d == 1u) {
            // (Cs - Cd)*C + Cd = Cs*C + Cd*(1-C) — standard alpha blend
            pk.src_rgb = static_cast<std::uint8_t>(cf());
            pk.dst_rgb = static_cast<std::uint8_t>(inv_cf());
        } else if (a == 0u && b == 2u && d == 1u) {
            // Cs*C + Cd — additive glow/fog/flashlight
            pk.src_rgb = static_cast<std::uint8_t>(cf());
            pk.dst_rgb = static_cast<std::uint8_t>(VK_BLEND_FACTOR_ONE);
        } else if (a == 2u && b == 0u && d == 1u) {
            // Cd - Cs*C — subtractive shadow
            pk.blend_op = 2;  // REVERSE_SUBTRACT
            pk.src_rgb = static_cast<std::uint8_t>(cf());
            pk.dst_rgb = static_cast<std::uint8_t>(VK_BLEND_FACTOR_ONE);
        } else if (a == 1u && b == 0u && d == 0u) {
            // (Cd - Cs)*C + Cs = Cs*(1-C) + Cd*C
            pk.src_rgb = static_cast<std::uint8_t>(inv_cf());
            pk.dst_rgb = static_cast<std::uint8_t>(cf());
        } else if (a == 1u && b == 2u && d == 0u) {
            // Cs + Cd*C
            pk.src_rgb = static_cast<std::uint8_t>(VK_BLEND_FACTOR_ONE);
            pk.dst_rgb = static_cast<std::uint8_t>(cf());
        } else if (a == 0u && b == 2u && d == 2u) {
            // Cs*C
            pk.src_rgb = static_cast<std::uint8_t>(cf());
            pk.dst_rgb = static_cast<std::uint8_t>(VK_BLEND_FACTOR_ZERO);
        } else if (a == 1u && b == 2u && d == 2u) {
            // Cd*C — multiplicative darkening/shadows
            pk.src_rgb = static_cast<std::uint8_t>(VK_BLEND_FACTOR_ZERO);
            pk.dst_rgb = static_cast<std::uint8_t>(cf());
        } else {
            // Fallback standard alpha blend
            pk.src_rgb = static_cast<std::uint8_t>(VK_BLEND_FACTOR_SRC_ALPHA);
            pk.dst_rgb = static_cast<std::uint8_t>(VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
        }
    }

    VkPipeline get_or_create_pipeline(const PipelineKey& pk) {
        auto it = pipelines.find(pk);
        if (it != pipelines.end()) return it->second;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = draw_vs;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = draw_fs;
        stages[1].pName = "main";

        VkVertexInputBindingDescription bind{};
        bind.binding = 0;
        bind.stride = sizeof(GsGpuVertex);
        bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        VkVertexInputAttributeDescription attrs[3]{};
        attrs[0] = {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
        attrs[1] = {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16};
        attrs[2] = {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 32};

        VkPipelineVertexInputStateCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = 3;
        vi.pVertexAttributeDescriptions = attrs;

        VkPipelineInputAssemblyStateCreateInfo ia{};
        ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        ia.topology = (pk.topo == 2u) ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                                      : ((pk.topo == 1u) ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                                         : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);

        VkPipelineViewportStateCreateInfo vp{};
        vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vp.viewportCount = 1;
        vp.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rs{};
        rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
        rs.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo ds{};
        ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        ds.depthTestEnable = (pk.ztest != 1u || pk.zwrite != 0u) ? VK_TRUE : VK_FALSE;
        ds.depthWriteEnable = pk.zwrite ? VK_TRUE : VK_FALSE;
        if (pk.ztest == 0u) ds.depthCompareOp = VK_COMPARE_OP_NEVER;
        else if (pk.ztest == 1u) ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
        else if (pk.ztest == 2u) ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
        else ds.depthCompareOp = VK_COMPARE_OP_GREATER;

        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = pk.color_mask & 0xFu;
        cba.blendEnable = pk.blend_en ? VK_TRUE : VK_FALSE;
        cba.srcColorBlendFactor = static_cast<VkBlendFactor>(pk.src_rgb);
        cba.dstColorBlendFactor = static_cast<VkBlendFactor>(pk.dst_rgb);
        cba.colorBlendOp = (pk.blend_op == 2u) ? VK_BLEND_OP_REVERSE_SUBTRACT
                                               : ((pk.blend_op == 1u) ? VK_BLEND_OP_SUBTRACT : VK_BLEND_OP_ADD);
        cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        cba.alphaBlendOp = VK_BLEND_OP_ADD;

        VkPipelineColorBlendStateCreateInfo cb{};
        cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;

        VkDynamicState dyn_states[3] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS};
        VkPipelineDynamicStateCreateInfo dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dyn.dynamicStateCount = 3;
        dyn.pDynamicStates = dyn_states;

        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.stageCount = 2;
        gpci.pStages = stages;
        gpci.pVertexInputState = &vi;
        gpci.pInputAssemblyState = &ia;
        gpci.pViewportState = &vp;
        gpci.pRasterizationState = &rs;
        gpci.pMultisampleState = &ms;
        gpci.pDepthStencilState = &ds;
        gpci.pColorBlendState = &cb;
        gpci.pDynamicState = &dyn;
        gpci.layout = draw_layout;
        gpci.renderPass = rt_pass_load;

        VkPipeline pipe = VK_NULL_HANDLE;
        if (vk.vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &pipe) != VK_SUCCESS) {
            return VK_NULL_HANDLE;
        }
        pipelines.emplace(pk, pipe);
        return pipe;
    }

    void draw_batch(const GsDrawBatch& batch) {
        if (!opened || batch.vertices.empty()) return;
        ensure_frame_recording();
        FrameSync& f = frames[frame_idx];

        const GsDrawKey& key = batch.key;
        const std::uint32_t rtw = std::clamp<std::uint32_t>(key.fbw * 64u, 64u, 1024u);
        const std::uint32_t scy1 = static_cast<std::uint32_t>((key.scissor >> 48) & 0x7FFu) + 1u;
        const std::uint32_t rth = std::clamp<std::uint32_t>(std::max<std::uint32_t>(scy1, 448u), 64u, 1024u);

        // Resolve texture BEFORE starting/continuing RT render pass (uploads need outside renderpass)
        VkImageView tex_view = resolve_texture_view(key);

        GpuRenderTarget* rt = get_or_create_rt(key.fbp, rtw, rth);
        if (!rt) return;

        // Upload vertices into per-frame ring buffer
        const VkDeviceSize vbytes = VkDeviceSize(batch.vertices.size()) * sizeof(GsGpuVertex);
        const VkDeviceSize voff = (f.vbo_offset + 15u) & ~VkDeviceSize(15u);
        if (voff + vbytes > kVertexRingBytes) return;
        std::memcpy(f.vbo_map + voff, batch.vertices.data(), vbytes);
        f.vbo_offset = voff + vbytes;

        // Allocate standard Vulkan 1.0 descriptor set (100% Mali-G57 safe!)
        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = f.desc_pool;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &desc_layout;
        VkDescriptorSet dset = VK_NULL_HANDLE;
        if (vk.vkAllocateDescriptorSets(device, &dsai, &dset) != VK_SUCCESS) return;

        const bool linear = key.tme && (((key.tex1 >> 5) & 1u) != 0u);
        VkDescriptorImageInfo dii{};
        dii.sampler = linear ? sampler_linear : sampler_nearest;
        dii.imageView = tex_view;
        dii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkWriteDescriptorSet wds{};
        wds.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wds.dstSet = dset;
        wds.dstBinding = 0;
        wds.descriptorCount = 1;
        wds.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wds.pImageInfo = &dii;
        vk.vkUpdateDescriptorSets(device, 1, &wds, 0, nullptr);

        // Begin or keep active RT render pass
        if (active_rt != rt) {
            end_active_rt_pass(f.cmd);
            VkRenderPassBeginInfo rpbi{};
            rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            rpbi.renderPass = rt->initialized ? rt_pass_load : rt_pass_clear;
            rpbi.framebuffer = rt->fb;
            rpbi.renderArea = {{0, 0}, {rt->phys_w, rt->phys_h}};
            VkClearValue clears[2]{};
            clears[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
            clears[1].depthStencil = {0.0f, 0};
            rpbi.clearValueCount = rt->initialized ? 0u : 2u;
            rpbi.pClearValues = rt->initialized ? nullptr : clears;
            vk.vkCmdBeginRenderPass(f.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            rt->initialized = true;
            active_rt = rt;
        }
        rt->last_draw_frame = frame_num;
        rt->last_draw_gen = vram.global_gen();

        // Build pipeline key
        PipelineKey pk{};
        pk.topo = key.prim_topo;
        const bool zte = ((key.test >> 16) & 1u) != 0u;
        const std::uint32_t ztst = static_cast<std::uint32_t>((key.test >> 17) & 3u);
        pk.ztest = zte ? static_cast<std::uint8_t>(ztst) : 1u;
        pk.zwrite = (!key.zmsk && zte && ztst != 0u) ? 1u : 0u;
        pk.blend_en = key.abe ? 1u : 0u;
        float blend_fix = 1.0f;
        if (key.abe) map_ps2_blend(key.alpha, pk, blend_fix);

        // FBMSK: each byte == 0xFF masks that channel out
        std::uint8_t cmask = 0;
        if ((key.fbmsk & 0x000000FFu) != 0x000000FFu) cmask |= VK_COLOR_COMPONENT_R_BIT;
        if ((key.fbmsk & 0x0000FF00u) != 0x0000FF00u) cmask |= VK_COLOR_COMPONENT_G_BIT;
        if ((key.fbmsk & 0x00FF0000u) != 0x00FF0000u) cmask |= VK_COLOR_COMPONENT_B_BIT;
        if ((key.fbmsk & 0xFF000000u) != 0xFF000000u) cmask |= VK_COLOR_COMPONENT_A_BIT;
        pk.color_mask = cmask;

        VkPipeline pipe = get_or_create_pipeline(pk);
        if (!pipe) return;

        vk.vkCmdBindPipeline(f.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vk.vkCmdBindDescriptorSets(f.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, draw_layout, 0, 1, &dset, 0, nullptr);

        VkViewport vp{0.0f, 0.0f, float(rt->phys_w), float(rt->phys_h), 0.0f, 1.0f};
        vk.vkCmdSetViewport(f.cmd, 0, 1, &vp);

        const std::int32_t sx0 = static_cast<std::int32_t>(key.scissor & 0x7FFu) * int(scale);
        const std::int32_t sx1 = (static_cast<std::int32_t>((key.scissor >> 16) & 0x7FFu) + 1) * int(scale);
        const std::int32_t sy0 = static_cast<std::int32_t>((key.scissor >> 32) & 0x7FFu) * int(scale);
        const std::int32_t sy1 = (static_cast<std::int32_t>((key.scissor >> 48) & 0x7FFu) + 1) * int(scale);
        const std::int32_t cx0 = std::clamp(sx0, 0, int(rt->phys_w));
        const std::int32_t cy0 = std::clamp(sy0, 0, int(rt->phys_h));
        const std::int32_t cx1 = std::clamp(sx1, cx0, int(rt->phys_w));
        const std::int32_t cy1 = std::clamp(sy1, cy0, int(rt->phys_h));
        VkRect2D sc{{cx0, cy0}, {std::uint32_t(std::max(1, cx1 - cx0)), std::uint32_t(std::max(1, cy1 - cy0))}};
        vk.vkCmdSetScissor(f.cmd, 0, 1, &sc);

        const float bc[4] = {blend_fix, blend_fix, blend_fix, blend_fix};
        vk.vkCmdSetBlendConstants(f.cmd, bc);

        GsPushConstants pc{};
        pc.fog_r = float(key.fogcol & 0xFFu) * (1.0f / 255.0f);
        pc.fog_g = float((key.fogcol >> 8) & 0xFFu) * (1.0f / 255.0f);
        pc.fog_b = float((key.fogcol >> 16) & 0xFFu) * (1.0f / 255.0f);
        pc.fog_en = key.fge ? 1.0f : 0.0f;

        const std::uint32_t tfx = static_cast<std::uint32_t>((key.tex0 >> 35) & 3u);
        const std::uint32_t tcc = static_cast<std::uint32_t>((key.tex0 >> 34) & 1u);
        const std::uint32_t ate = static_cast<std::uint32_t>(key.test & 1u);
        const std::uint32_t atst = static_cast<std::uint32_t>((key.test >> 1) & 7u);
        const std::uint32_t aref = static_cast<std::uint32_t>((key.test >> 4) & 0xFFu);
        const std::uint32_t afail = static_cast<std::uint32_t>((key.test >> 12) & 3u);
        const std::uint32_t wms = static_cast<std::uint32_t>(key.clamp & 3u);
        const std::uint32_t wmt = static_cast<std::uint32_t>((key.clamp >> 2) & 3u);

        pc.flags0 = (key.tme ? 1u : 0u) | (tfx << 1) | (tcc << 3) | (ate << 4) | (atst << 5) | (afail << 8) |
                    (key.fba ? (1u << 10) : 0u) | ((wms & 3u) << 12) | ((wmt & 3u) << 14);
        pc.flags1 = aref;
        vk.vkCmdPushConstants(f.cmd, draw_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

        VkDeviceSize vb_off = voff;
        vk.vkCmdBindVertexBuffers(f.cmd, 0, 1, &f.vbo, &vb_off);
        vk.vkCmdDraw(f.cmd, static_cast<std::uint32_t>(batch.vertices.size()), 1, 0, 0);
        ++total_draws;
    }

    bool rebuild_swapchain() {
        vk.vkDeviceWaitIdle(device);
        for (auto fb : swap_fbs) vk.vkDestroyFramebuffer(device, fb, nullptr);
        swap_fbs.clear();
        for (auto iv : swap_views) vk.vkDestroyImageView(device, iv, nullptr);
        swap_views.clear();
        if (swapchain) {
            vk.vkDestroySwapchainKHR(device, swapchain, nullptr);
            swapchain = VK_NULL_HANDLE;
        }

        VkSurfaceCapabilitiesKHR caps{};
        if (vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps) != VK_SUCCESS) return false;
        swap_extent = caps.currentExtent;
        if (swap_extent.width == 0xFFFFFFFFu || swap_extent.width == 0) {
            swap_extent.width = std::clamp(win_w, caps.minImageExtent.width, caps.maxImageExtent.width);
            swap_extent.height = std::clamp(win_h, caps.minImageExtent.height, caps.maxImageExtent.height);
        }

        std::uint32_t fmt_count = 0;
        vk.vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmt_count, nullptr);
        std::vector<VkSurfaceFormatKHR> fmts(fmt_count);
        vk.vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmt_count, fmts.data());
        VkSurfaceFormatKHR chosen = fmts.empty() ? VkSurfaceFormatKHR{VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR} : fmts[0];
        for (const auto& sf : fmts) {
            if (sf.format == VK_FORMAT_R8G8B8A8_UNORM || sf.format == VK_FORMAT_B8G8R8A8_UNORM) {
                chosen = sf;
                break;
            }
        }
        swap_fmt = chosen.format;

        std::uint32_t pm_count = 0;
        vk.vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pm_count, nullptr);
        std::vector<VkPresentModeKHR> pms(pm_count);
        vk.vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pm_count, pms.data());
        VkPresentModeKHR pmode = VK_PRESENT_MODE_FIFO_KHR;
        for (auto pm : pms) {
            if (pm == VK_PRESENT_MODE_MAILBOX_KHR) {
                pmode = pm;
                break;
            }
        }

        std::uint32_t img_count = std::max(caps.minImageCount, 3u);
        if (caps.maxImageCount > 0) img_count = std::min(img_count, caps.maxImageCount);

        VkSwapchainCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        sci.surface = surface;
        sci.minImageCount = img_count;
        sci.imageFormat = chosen.format;
        sci.imageColorSpace = chosen.colorSpace;
        sci.imageExtent = swap_extent;
        sci.imageArrayLayers = 1;
        sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                               ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                               : caps.currentTransform;
        sci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                                 ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                 : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
        sci.presentMode = pmode;
        sci.clipped = VK_TRUE;

        if (vk.vkCreateSwapchainKHR(device, &sci, nullptr, &swapchain) != VK_SUCCESS) return false;

        std::uint32_t count = 0;
        vk.vkGetSwapchainImagesKHR(device, swapchain, &count, nullptr);
        swap_images.resize(count);
        vk.vkGetSwapchainImagesKHR(device, swapchain, &count, swap_images.data());

        if (!present_pass) {
            VkAttachmentDescription att{};
            att.format = swap_fmt;
            att.samples = VK_SAMPLE_COUNT_1_BIT;
            att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

            VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            VkSubpassDescription sp{};
            sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            sp.colorAttachmentCount = 1;
            sp.pColorAttachments = &ref;

            VkSubpassDependency dep{};
            dep.srcSubpass = VK_SUBPASS_EXTERNAL;
            dep.dstSubpass = 0;
            dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

            VkRenderPassCreateInfo rpci{};
            rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
            rpci.attachmentCount = 1;
            rpci.pAttachments = &att;
            rpci.subpassCount = 1;
            rpci.pSubpasses = &sp;
            rpci.dependencyCount = 1;
            rpci.pDependencies = &dep;
            if (vk.vkCreateRenderPass(device, &rpci, nullptr, &present_pass) != VK_SUCCESS) return false;
        }

        if (!present_pipe) {
            VkPipelineShaderStageCreateInfo stages[2]{};
            stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
            stages[0].module = present_vs;
            stages[0].pName = "main";
            stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            stages[1].module = present_fs;
            stages[1].pName = "main";

            VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            vp.viewportCount = 1;
            vp.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = VK_CULL_MODE_NONE;
            rs.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState cba{};
            cba.colorWriteMask = 0xF;
            VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            cb.attachmentCount = 1;
            cb.pAttachments = &cba;
            VkDynamicState dyn_s[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dyn.dynamicStateCount = 2;
            dyn.pDynamicStates = dyn_s;

            VkGraphicsPipelineCreateInfo gpci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            gpci.stageCount = 2;
            gpci.pStages = stages;
            gpci.pVertexInputState = &vi;
            gpci.pInputAssemblyState = &ia;
            gpci.pViewportState = &vp;
            gpci.pRasterizationState = &rs;
            gpci.pMultisampleState = &ms;
            gpci.pColorBlendState = &cb;
            gpci.pDynamicState = &dyn;
            gpci.layout = present_layout;
            gpci.renderPass = present_pass;
            if (vk.vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &present_pipe) != VK_SUCCESS) {
                return false;
            }
        }

        swap_views.resize(count);
        swap_fbs.resize(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            VkImageViewCreateInfo ivci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            ivci.image = swap_images[i];
            ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            ivci.format = swap_fmt;
            ivci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (vk.vkCreateImageView(device, &ivci, nullptr, &swap_views[i]) != VK_SUCCESS) return false;
            VkFramebufferCreateInfo fbci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fbci.renderPass = present_pass;
            fbci.attachmentCount = 1;
            fbci.pAttachments = &swap_views[i];
            fbci.width = swap_extent.width;
            fbci.height = swap_extent.height;
            fbci.layers = 1;
            if (vk.vkCreateFramebuffer(device, &fbci, nullptr, &swap_fbs[i]) != VK_SUCCESS) return false;
        }
        swapchain_dirty = false;
        return true;
    }

    bool open(const BackendOptions& options) {
        if (opened) close();
        scale = std::clamp<std::uint32_t>(static_cast<std::uint32_t>(std::lround(options.scale)), 1u, 3u);
        widescreen = options.widescreen;

        if (!vk.load_global()) {
            std::fprintf(stderr, "[vk_native] libvulkan.so unavailable\n");
            return false;
        }

        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "PS2NativeVulkanGS";
        app.apiVersion = VK_API_VERSION_1_0;

        const char* inst_exts[] = {
            "VK_KHR_surface",
#ifdef __ANDROID__
            "VK_KHR_android_surface",
#endif
        };
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        ici.enabledExtensionCount = static_cast<std::uint32_t>(std::size(inst_exts));
        ici.ppEnabledExtensionNames = inst_exts;
        if (vk.vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS) {
            std::fprintf(stderr, "[vk_native] vkCreateInstance failed\n");
            return false;
        }
        if (!vk.load_instance_fns(instance)) {
            close();
            return false;
        }

        std::uint32_t gpus = 0;
        vk.vkEnumeratePhysicalDevices(instance, &gpus, nullptr);
        if (!gpus) {
            close();
            return false;
        }
        std::vector<VkPhysicalDevice> devs(gpus);
        vk.vkEnumeratePhysicalDevices(instance, &gpus, devs.data());
        phys = devs[0];
        VkPhysicalDeviceProperties props{};
        vk.vkGetPhysicalDeviceProperties(phys, &props);
        vk.vkGetPhysicalDeviceMemoryProperties(phys, &mem_props);

        // Pick best depth format supported by mobile GPU
        const VkFormat depth_cands[3] = {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM};
        depth_fmt = VK_FORMAT_D16_UNORM;
        for (VkFormat cand : depth_cands) {
            VkFormatProperties fp{};
            vk.vkGetPhysicalDeviceFormatProperties(phys, cand, &fp);
            if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
                depth_fmt = cand;
                break;
            }
        }

#ifdef __ANDROID__
        if (win_native && vk.vkCreateAndroidSurfaceKHR) {
            VkAndroidSurfaceCreateInfoKHR asci{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
            asci.window = static_cast<ANativeWindow*>(win_native);
            if (vk.vkCreateAndroidSurfaceKHR(instance, &asci, nullptr, &surface) != VK_SUCCESS) {
                std::fprintf(stderr, "[vk_native] vkCreateAndroidSurfaceKHR failed\n");
                close();
                return false;
            }
        }
#endif
        if (!surface) {
            std::fprintf(stderr, "[vk_native] no native window surface attached\n");
            close();
            return false;
        }

        std::uint32_t qcount = 0;
        vk.vkGetPhysicalDeviceQueueFamilyProperties(phys, &qcount, nullptr);
        std::vector<VkQueueFamilyProperties> qprops(qcount);
        vk.vkGetPhysicalDeviceQueueFamilyProperties(phys, &qcount, qprops.data());
        queue_family = UINT32_MAX;
        for (std::uint32_t i = 0; i < qcount; ++i) {
            VkBool32 sup = VK_FALSE;
            vk.vkGetPhysicalDeviceSurfaceSupportKHR(phys, i, surface, &sup);
            if ((qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && sup) {
                queue_family = i;
                break;
            }
        }
        if (queue_family == UINT32_MAX) {
            close();
            return false;
        }

        const float prio = 1.0f;
        VkDeviceQueueCreateInfo dqci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        dqci.queueFamilyIndex = queue_family;
        dqci.queueCount = 1;
        dqci.pQueuePriorities = &prio;

        const char* dev_exts[] = {"VK_KHR_swapchain"};
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &dqci;
        dci.enabledExtensionCount = 1;
        dci.ppEnabledExtensionNames = dev_exts;
        if (vk.vkCreateDevice(phys, &dci, nullptr, &device) != VK_SUCCESS) {
            close();
            return false;
        }
        vk.vkGetDeviceQueue(device, queue_family, 0, &queue);

        // Create RT render passes (load + clear)
        auto make_rt_pass = [&](VkAttachmentLoadOp load_op, VkImageLayout init_layout) -> VkRenderPass {
            VkAttachmentDescription atts[2]{};
            atts[0].format = VK_FORMAT_R8G8B8A8_UNORM;
            atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
            atts[0].loadOp = load_op;
            atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            atts[0].initialLayout = init_layout;
            atts[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            atts[1].format = depth_fmt;
            atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
            atts[1].loadOp = load_op;
            atts[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            atts[1].initialLayout = (load_op == VK_ATTACHMENT_LOAD_OP_LOAD)
                                        ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                        : VK_IMAGE_LAYOUT_UNDEFINED;
            atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

            VkAttachmentReference cref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            VkAttachmentReference dref{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
            VkSubpassDescription sp{};
            sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            sp.colorAttachmentCount = 1;
            sp.pColorAttachments = &cref;
            sp.pDepthStencilAttachment = &dref;

            VkSubpassDependency deps[2]{};
            deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
            deps[0].dstSubpass = 0;
            deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
            deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            deps[1].srcSubpass = 0;
            deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
            deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

            VkRenderPassCreateInfo rpci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            rpci.attachmentCount = 2;
            rpci.pAttachments = atts;
            rpci.subpassCount = 1;
            rpci.pSubpasses = &sp;
            rpci.dependencyCount = 2;
            rpci.pDependencies = deps;
            VkRenderPass rp = VK_NULL_HANDLE;
            vk.vkCreateRenderPass(device, &rpci, nullptr, &rp);
            return rp;
        };

        rt_pass_load = make_rt_pass(VK_ATTACHMENT_LOAD_OP_LOAD, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        rt_pass_clear = make_rt_pass(VK_ATTACHMENT_LOAD_OP_CLEAR, VK_IMAGE_LAYOUT_UNDEFINED);

        // Descriptor set layout (set 0, binding 0: combined image sampler)
        VkDescriptorSetLayoutBinding dslb{};
        dslb.binding = 0;
        dslb.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        dslb.descriptorCount = 1;
        dslb.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo dslci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dslci.bindingCount = 1;
        dslci.pBindings = &dslb;
        vk.vkCreateDescriptorSetLayout(device, &dslci, nullptr, &desc_layout);

        VkPushConstantRange draw_pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(GsPushConstants)};
        VkPipelineLayoutCreateInfo dlci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        dlci.setLayoutCount = 1;
        dlci.pSetLayouts = &desc_layout;
        dlci.pushConstantRangeCount = 1;
        dlci.pPushConstantRanges = &draw_pcr;
        vk.vkCreatePipelineLayout(device, &dlci, nullptr, &draw_layout);

        VkPushConstantRange pres_pcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(PresentPushConstants)};
        VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &desc_layout;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pres_pcr;
        vk.vkCreatePipelineLayout(device, &plci, nullptr, &present_layout);

        // Load precompiled & spirv-val verified SPIR-V modules (ZERO glslang!)
        auto make_shader = [&](const std::uint32_t* code, std::size_t size) -> VkShaderModule {
            VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            smci.codeSize = size;
            smci.pCode = code;
            VkShaderModule sm = VK_NULL_HANDLE;
            vk.vkCreateShaderModule(device, &smci, nullptr, &sm);
            return sm;
        };
        draw_vs = make_shader(shaders::kGsDrawVertSpv, shaders::kGsDrawVertSpvSize);
        draw_fs = make_shader(shaders::kGsDrawFragSpv, shaders::kGsDrawFragSpvSize);
        present_vs = make_shader(shaders::kGsPresentVertSpv, shaders::kGsPresentVertSpvSize);
        present_fs = make_shader(shaders::kGsPresentFragSpv, shaders::kGsPresentFragSpvSize);

        auto make_sampler = [&](VkFilter filter) -> VkSampler {
            VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sci.magFilter = filter;
            sci.minFilter = filter;
            sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            VkSampler s = VK_NULL_HANDLE;
            vk.vkCreateSampler(device, &sci, nullptr, &s);
            return s;
        };
        sampler_linear = make_sampler(VK_FILTER_LINEAR);
        sampler_nearest = make_sampler(VK_FILTER_NEAREST);

        // Per-frame sync, rings, and standard Vulkan 1.0 descriptor pools
        for (int i = 0; i < kFramesInFlight; ++i) {
            FrameSync& f = frames[i];
            VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            cpci.queueFamilyIndex = queue_family;
            cpci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
            vk.vkCreateCommandPool(device, &cpci, nullptr, &f.cmd_pool);

            VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            cbai.commandPool = f.cmd_pool;
            cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            cbai.commandBufferCount = 1;
            vk.vkAllocateCommandBuffers(device, &cbai, &f.cmd);

            VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            vk.vkCreateFence(device, &fci, nullptr, &f.fence);
            VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            vk.vkCreateSemaphore(device, &sci, nullptr, &f.img_avail);
            vk.vkCreateSemaphore(device, &sci, nullptr, &f.render_done);

            VkDescriptorPoolSize dps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8192};
            VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            dpci.maxSets = 8192;
            dpci.poolSizeCount = 1;
            dpci.pPoolSizes = &dps;
            vk.vkCreateDescriptorPool(device, &dpci, nullptr, &f.desc_pool);

            const VkMemoryPropertyFlags host_props = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            if (!create_buffer(kVertexRingBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, host_props, f.vbo, f.vbo_mem, &f.vbo_map) ||
                !create_buffer(kStagingRingBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, host_props, f.staging, f.staging_mem, &f.staging_map)) {
                close();
                return false;
            }
        }

        if (!rebuild_swapchain()) {
            close();
            return false;
        }

        // Upload 1x1 white fallback texture
        ensure_frame_recording();
        const std::uint32_t white_px = 0x80FFFFFFu;  // PS2 1.0 alpha = 128
        upload_rgba_to_texture(white_tex, 1, 1, &white_px);

        opened = true;
        std::fprintf(stderr, "[vk_native] Reusable Native Vulkan 1.1 PS2 GS ready on %s (%ux%u, %ux scale, 0%% PCSX2, 0%% glslang)\n",
                     props.deviceName, swap_extent.width, swap_extent.height, scale);
        return true;
    }

    void vsync(const PrivRegs& regs) {
        if (!opened) return;
        const auto t0 = std::chrono::steady_clock::now();

        gif.flush([&](const GsDrawBatch& b) { draw_batch(b); });

        if (swapchain_dirty) {
            if (!rebuild_swapchain()) return;
        }

        ensure_frame_recording();
        FrameSync& f = frames[frame_idx];
        end_active_rt_pass(f.cmd);

        // Determine active display circuit (prefer circuit 2 if EN2, else circuit 1)
        const bool en2 = ((regs.pmode >> 1) & 1u) != 0u;
        const std::uint64_t dispfb = en2 ? regs.dispfb2 : regs.dispfb1;
        const std::uint64_t display = en2 ? regs.display2 : regs.display1;
        const std::uint32_t fbp = static_cast<std::uint32_t>(dispfb & 0x1FFu);
        const std::uint32_t fbw = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>((dispfb >> 9) & 0x3Fu));
        const std::uint32_t psm = static_cast<std::uint32_t>((dispfb >> 15) & 0x1Fu);
        const std::uint32_t dbx = static_cast<std::uint32_t>((dispfb >> 32) & 0x7FFu);
        const std::uint32_t dby = static_cast<std::uint32_t>((dispfb >> 43) & 0x7FFu);
        const std::uint32_t magh = static_cast<std::uint32_t>((display >> 23) & 0xFu) + 1u;
        const std::uint32_t magv = static_cast<std::uint32_t>((display >> 27) & 3u) + 1u;
        std::uint32_t dw = (static_cast<std::uint32_t>((display >> 32) & 0xFFFu) + 1u) / magh;
        std::uint32_t dh = (static_cast<std::uint32_t>((display >> 44) & 0x7FFu) + 1u) / magv;
        if ((regs.smode2 & 3u) == 1u && dh > 576u) dh /= 2u;
        dw = std::clamp<std::uint32_t>(dw ? dw : fbw * 64u, 64u, 1024u);
        dh = std::clamp<std::uint32_t>(dh ? dh : 448u, 64u, 640u);

        // Choose between GPU-drawn RT vs CPU-uploaded VRAM scanout
        VkImageView present_view = white_tex.view;
        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;

        auto rtit = rt_pool.find(fbp);
        const std::uint64_t cur_vram_ver = vram.region_version(fbp * 32u, fbw, psm, dbx, dby, dw, dh);
        const std::uint64_t disp_max_gen = vram.max_page_gen(fbp * 32u, fbw, psm, dbx, dby, dw, dh);
        const bool use_gpu_rt = (rtit != rt_pool.end() && rtit->second.initialized &&
                                 (rtit->second.last_draw_frame + 2 >= frame_num ||
                                  rtit->second.last_draw_gen >= disp_max_gen));

        if (use_gpu_rt) {
            present_view = rtit->second.color_view;
            u0 = float(dbx) / float(rtit->second.logical_w);
            v0 = float(dby) / float(rtit->second.logical_h);
            u1 = std::min(1.0f, float(dbx + dw) / float(rtit->second.logical_w));
            v1 = std::min(1.0f, float(dby + dh) / float(rtit->second.logical_h));
        } else {
            // CPU-uploaded framebuffer (logos, FMV frames, 2D screens) — cached by VRAM page version!
            if (scanout_tex.view && scanout_tex.w == dw && scanout_tex.h == dh && scanout_tex.version == cur_vram_ver) {
                present_view = scanout_tex.view;
            } else {
                vram.decode_framebuffer(fbp * 32u, fbw, psm, dbx, dby, dw, dh, scratch_rgba);
                if (upload_rgba_to_texture(scanout_tex, dw, dh, scratch_rgba.data())) {
                    scanout_tex.version = cur_vram_ver;
                    present_view = scanout_tex.view;
                }
            }
        }
        if (frame_num == 15 || (frame_num % 300 == 0)) {
            std::fprintf(stderr, "[vk_native] f=%llu draws=%llu prims=%llu tex_up=%llu cached=%zu rts=%zu disp(fbp=0x%X fbw=%u psm=%u %ux%u) use_gpu=%d\n",
                         static_cast<unsigned long long>(frame_num), static_cast<unsigned long long>(total_draws),
                         static_cast<unsigned long long>(gif.total_primitives()),
                         static_cast<unsigned long long>(total_tex_uploads), tex_cache.size(), rt_pool.size(),
                         fbp, fbw, psm, dw, dh, use_gpu_rt ? 1 : 0);
        }

        std::uint32_t img_idx = 0;
        VkResult acq = vk.vkAcquireNextImageKHR(device, swapchain, 100000000ull, f.img_avail, VK_NULL_HANDLE, &img_idx);
        if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
            swapchain_dirty = true;
            vk.vkEndCommandBuffer(f.cmd);
            f.recording = false;
            return;
        }
        if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
            vk.vkEndCommandBuffer(f.cmd);
            f.recording = false;
            return;
        }

        VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dsai.descriptorPool = f.desc_pool;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &desc_layout;
        VkDescriptorSet pset = VK_NULL_HANDLE;
        if (vk.vkAllocateDescriptorSets(device, &dsai, &pset) == VK_SUCCESS) {
            VkDescriptorImageInfo dii{sampler_linear, present_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet wds{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            wds.dstSet = pset;
            wds.dstBinding = 0;
            wds.descriptorCount = 1;
            wds.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            wds.pImageInfo = &dii;
            vk.vkUpdateDescriptorSets(device, 1, &wds, 0, nullptr);

            VkRenderPassBeginInfo rpbi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            rpbi.renderPass = present_pass;
            rpbi.framebuffer = swap_fbs[img_idx];
            rpbi.renderArea = {{0, 0}, swap_extent};
            VkClearValue clear{};
            clear.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
            rpbi.clearValueCount = 1;
            rpbi.pClearValues = &clear;
            vk.vkCmdBeginRenderPass(f.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

            vk.vkCmdBindPipeline(f.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, present_pipe);
            vk.vkCmdBindDescriptorSets(f.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, present_layout, 0, 1, &pset, 0, nullptr);

            VkViewport vp{0.0f, 0.0f, float(swap_extent.width), float(swap_extent.height), 0.0f, 1.0f};
            VkRect2D sc{{0, 0}, swap_extent};
            vk.vkCmdSetViewport(f.cmd, 0, 1, &vp);
            vk.vkCmdSetScissor(f.cmd, 0, 1, &sc);

            // Aspect ratio fit (4:3 pillarbox vs 16:9 widescreen fill)
            const float win_aspect = float(swap_extent.width) / std::max(1.0f, float(swap_extent.height));
            const float target_aspect = widescreen ? (16.0f / 9.0f) : (4.0f / 3.0f);
            float sx = 1.0f, sy = 1.0f;
            if (win_aspect > target_aspect) sx = target_aspect / win_aspect;
            else sy = win_aspect / target_aspect;

            PresentPushConstants ppc{u0, v0, u1, v1, -sx, -sy, sx, sy};
            vk.vkCmdPushConstants(f.cmd, present_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ppc), &ppc);
            vk.vkCmdDraw(f.cmd, 6, 1, 0, 0);
            vk.vkCmdEndRenderPass(f.cmd);
        }

        vk.vkEndCommandBuffer(f.cmd);
        f.recording = false;

        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &f.img_avail;
        si.pWaitDstStageMask = &wait_stage;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &f.cmd;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &f.render_done;
        vk.vkQueueSubmit(queue, 1, &si, f.fence);

        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &f.render_done;
        pi.swapchainCount = 1;
        pi.pSwapchains = &swapchain;
        pi.pImageIndices = &img_idx;
        VkResult pres = vk.vkQueuePresentKHR(queue, &pi);
        // On Android portrait panels rotated to landscape, VK_SUBOPTIMAL_KHR is returned every frame;
        // only rebuild the swapchain on true VK_ERROR_OUT_OF_DATE_KHR!
        if (pres == VK_ERROR_OUT_OF_DATE_KHR) {
            swapchain_dirty = true;
        }

        frame_idx = (frame_idx + 1) % kFramesInFlight;
        ++frame_num;

        last_frame_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        total_busy_ms += last_frame_ms;
    }

    void close() {
        if (device) {
            vk.vkDeviceWaitIdle(device);
            for (auto& [k, p] : pipelines) vk.vkDestroyPipeline(device, p, nullptr);
            pipelines.clear();
            for (auto& [k, t] : tex_cache) destroy_texture(t);
            tex_cache.clear();
            for (auto& [k, rt] : rt_pool) destroy_rt(rt);
            rt_pool.clear();
            destroy_texture(white_tex);
            destroy_texture(scanout_tex);
            destroy_texture(feedback_tex);

            for (int i = 0; i < kFramesInFlight; ++i) {
                FrameSync& f = frames[i];
                if (f.vbo_map) vk.vkUnmapMemory(device, f.vbo_mem);
                if (f.vbo) vk.vkDestroyBuffer(device, f.vbo, nullptr);
                if (f.vbo_mem) vk.vkFreeMemory(device, f.vbo_mem, nullptr);
                if (f.staging_map) vk.vkUnmapMemory(device, f.staging_mem);
                if (f.staging) vk.vkDestroyBuffer(device, f.staging, nullptr);
                if (f.staging_mem) vk.vkFreeMemory(device, f.staging_mem, nullptr);
                if (f.desc_pool) vk.vkDestroyDescriptorPool(device, f.desc_pool, nullptr);
                if (f.fence) vk.vkDestroyFence(device, f.fence, nullptr);
                if (f.img_avail) vk.vkDestroySemaphore(device, f.img_avail, nullptr);
                if (f.render_done) vk.vkDestroySemaphore(device, f.render_done, nullptr);
                if (f.cmd_pool) vk.vkDestroyCommandPool(device, f.cmd_pool, nullptr);
                f = {};
            }
            if (present_pipe) vk.vkDestroyPipeline(device, present_pipe, nullptr);
            if (draw_vs) vk.vkDestroyShaderModule(device, draw_vs, nullptr);
            if (draw_fs) vk.vkDestroyShaderModule(device, draw_fs, nullptr);
            if (present_vs) vk.vkDestroyShaderModule(device, present_vs, nullptr);
            if (present_fs) vk.vkDestroyShaderModule(device, present_fs, nullptr);
            if (sampler_linear) vk.vkDestroySampler(device, sampler_linear, nullptr);
            if (sampler_nearest) vk.vkDestroySampler(device, sampler_nearest, nullptr);
            if (draw_layout) vk.vkDestroyPipelineLayout(device, draw_layout, nullptr);
            if (present_layout) vk.vkDestroyPipelineLayout(device, present_layout, nullptr);
            if (desc_layout) vk.vkDestroyDescriptorSetLayout(device, desc_layout, nullptr);
            if (rt_pass_load) vk.vkDestroyRenderPass(device, rt_pass_load, nullptr);
            if (rt_pass_clear) vk.vkDestroyRenderPass(device, rt_pass_clear, nullptr);
            if (present_pass) vk.vkDestroyRenderPass(device, present_pass, nullptr);
            for (auto fb : swap_fbs) vk.vkDestroyFramebuffer(device, fb, nullptr);
            swap_fbs.clear();
            for (auto iv : swap_views) vk.vkDestroyImageView(device, iv, nullptr);
            swap_views.clear();
            if (swapchain) vk.vkDestroySwapchainKHR(device, swapchain, nullptr);
            vk.vkDestroyDevice(device, nullptr);
        }
        if (surface && instance) vk.vkDestroySurfaceKHR(instance, surface, nullptr);
        if (instance) vk.vkDestroyInstance(instance, nullptr);

        instance = VK_NULL_HANDLE;
        phys = VK_NULL_HANDLE;
        device = VK_NULL_HANDLE;
        queue = VK_NULL_HANDLE;
        surface = VK_NULL_HANDLE;
        swapchain = VK_NULL_HANDLE;
        rt_pass_load = rt_pass_clear = present_pass = VK_NULL_HANDLE;
        desc_layout = VK_NULL_HANDLE;
        draw_layout = present_layout = VK_NULL_HANDLE;
        draw_vs = draw_fs = present_vs = present_fs = VK_NULL_HANDLE;
        present_pipe = VK_NULL_HANDLE;
        sampler_linear = sampler_nearest = VK_NULL_HANDLE;
        active_rt = nullptr;
        opened = false;
    }
};

VkNativeGs& eng() {
    static VkNativeGs instance;
    return instance;
}

// ============================================================================
// ps2::gs::Backend Callbacks
// ============================================================================

bool cb_open(const BackendOptions& options) { return eng().open(options); }

void cb_transfer(int path, const std::uint8_t* data, std::uint32_t qwc) {
    eng().gif.transfer(path, data, qwc, [](const GsDrawBatch& b) { eng().draw_batch(b); });
}

void cb_end_packet(int path) {
    eng().gif.end_packet(path, [](const GsDrawBatch& b) { eng().draw_batch(b); });
}

void cb_gif_reset() {
    eng().gif.gif_reset([](const GsDrawBatch& b) { eng().draw_batch(b); });
}

void cb_reset(bool power_on) {
    eng().gif.reset();
    eng().vram.reset(power_on);
}

void cb_vsync(const PrivRegs& regs) { eng().vsync(regs); }

void cb_read_image(std::uint8_t* data, std::uint32_t qwords) {
    ++eng().total_reads;
    eng().vram.read_image(data, qwords);
}

bool cb_trip_save(std::uint32_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint32_t) { return false; }
bool cb_trip_restore(std::uint32_t, int, std::uint32_t) { return false; }
bool cb_trip_read(std::uint32_t, std::uint8_t*, std::uint32_t) { return false; }

void cb_transfer_registers(std::uint64_t& buf, std::uint64_t& pos, std::uint64_t& reg) {
    State st{};
    Extras ex{};
    eng().gif.save_state(st, ex);
    buf = st.bitbltbuf;
    pos = st.trxpos;
    reg = st.trxreg;
}

bool cb_picture(std::vector<std::uint32_t>& rgba, std::uint32_t& width, std::uint32_t& height) {
    if (eng().last_picture_rgba.empty()) return false;
    rgba = eng().last_picture_rgba;
    width = eng().last_picture_w;
    height = eng().last_picture_h;
    return true;
}

bool cb_set_window(int /*kind*/, void* /*display*/, std::uint64_t window, void* surface,
                   std::uint32_t width, std::uint32_t height) {
    eng().win_native = surface ? surface : reinterpret_cast<void*>(static_cast<std::uintptr_t>(window));
    eng().win_w = std::max(1u, width);
    eng().win_h = std::max(1u, height);
    return eng().win_native != nullptr;
}

void cb_resize_window(std::uint32_t width, std::uint32_t height) {
    eng().win_w = std::max(1u, width);
    eng().win_h = std::max(1u, height);
    eng().swapchain_dirty = true;
}

void cb_present_again() {}
void cb_overlay(const std::uint32_t*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) {}

std::uint32_t cb_set_scale(std::uint32_t s) {
    eng().scale = std::clamp(s, 1u, 3u);
    return eng().scale;
}

void cb_set_widescreen(bool wide) { eng().widescreen = wide; }

void cb_wait_idle() {
    if (eng().device) eng().vk.vkDeviceWaitIdle(eng().device);
}

void cb_load(const State& state, const std::uint8_t* memory, const Extras& extras) {
    if (memory && memory != ps2::gs::memory()) {
        std::memcpy(ps2::gs::memory(), memory, kVramBytes);
    }
    eng().vram.mark_all_dirty();
    eng().gif.load_state(state, extras);
}

bool cb_save(State& state, std::uint8_t* memory, Extras& extras) {
    if (memory && memory != ps2::gs::memory()) {
        std::memcpy(memory, ps2::gs::memory(), kVramBytes);
    }
    eng().gif.save_state(state, extras);
    return true;
}

void cb_load_paths(const PathState (&paths)[4]) { eng().gif.load_paths(paths); }

BackendStats cb_stats() {
    BackendStats s{};
    s.chip_ms = eng().last_frame_ms;
    s.draws = eng().total_draws;
    s.reads = eng().total_reads;
    return s;
}

double cb_busy_ms() { return eng().total_busy_ms; }

void cb_close() { eng().close(); }

const Backend kBackend = {
    "vk_native",
    cb_open,
    cb_transfer,
    cb_end_packet,
    cb_gif_reset,
    cb_reset,
    cb_vsync,
    cb_read_image,
    cb_trip_save,
    cb_trip_restore,
    cb_trip_read,
    cb_transfer_registers,
    cb_picture,
    cb_set_window,
    cb_resize_window,
    cb_present_again,
    cb_overlay,
    3u,  // max_scale: up to 3x HD on mobile Vulkan
    cb_set_scale,
    cb_set_widescreen,
    cb_wait_idle,
    cb_load,
    cb_save,
    cb_load_paths,
    cb_stats,
    cb_busy_ms,
    cb_close,
};

struct AutoRegister {
    AutoRegister() { register_backend(); }
};
AutoRegister g_auto_register;

}  // namespace

const Backend& backend() { return kBackend; }

void register_backend() { ps2::gs::offer(kBackend); }

}  // namespace ps2::gs::vk_native
