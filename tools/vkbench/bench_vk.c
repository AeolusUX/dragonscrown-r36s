/* Vulkan side of the benchmark: same workload as bench_gl.c, written the way
 * a dcrt Vulkan backend would: persistently mapped vertex ring, push constants
 * for the per-draw uniforms, one prebuilt descriptor set per texture, one
 * pipeline per blend state. Offscreen render pass, fence wait ends each frame. */
#include "common.h"
#include <dlfcn.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "vs.h"
#include "fs.h"

static PFN_vkGetInstanceProcAddr gipa;
#define IF(X) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) \
  X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define DF(X) X(vkGetDeviceQueue) X(vkCreateImage) X(vkGetImageMemoryRequirements) X(vkAllocateMemory) \
  X(vkBindImageMemory) X(vkCreateImageView) X(vkCreateRenderPass) X(vkCreateFramebuffer) X(vkCreateBuffer) \
  X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory) X(vkCreateSampler) \
  X(vkCreateDescriptorSetLayout) X(vkCreatePipelineLayout) X(vkCreateShaderModule) X(vkCreateGraphicsPipelines) \
  X(vkCreateDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCreateCommandPool) \
  X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) \
  X(vkCmdCopyBufferToImage) X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkCreateFence) X(vkWaitForFences) \
  X(vkResetFences) X(vkResetCommandPool) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) \
  X(vkCmdBindDescriptorSets) X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer) X(vkCmdPushConstants) \
  X(vkCmdDrawIndexed) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkFlushMappedMemoryRanges)
#define DECL(n) static PFN_##n p_##n;
IF(DECL) DF(DECL)
static PFN_vkCreateInstance p_vkCreateInstance;

#define CK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { fprintf(stderr, "%s failed: %d (line %d)\n", #x, r_, __LINE__); exit(3); } } while (0)

static VkPhysicalDeviceMemoryProperties mp;
static int coherent_host = 1;
static uint32_t memtype(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}
static VkDevice dev;
static VkDeviceMemory alloc_for(VkMemoryRequirements rq, VkMemoryPropertyFlags want) {
    uint32_t t = memtype(rq.memoryTypeBits, want);
    if (t == UINT32_MAX && (want & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
        coherent_host = 0; t = memtype(rq.memoryTypeBits, want & ~VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    }
    if (t == UINT32_MAX) t = memtype(rq.memoryTypeBits, 0);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, rq.size, t };
    VkDeviceMemory m; CK(p_vkAllocateMemory(dev, &ai, NULL, &m)); return m;
}
static VkBuffer mkbuf(VkDeviceSize sz, VkBufferUsageFlags use, VkDeviceMemory *mem, void **map) {
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, sz, use, VK_SHARING_MODE_EXCLUSIVE };
    VkBuffer b; CK(p_vkCreateBuffer(dev, &bi, NULL, &b));
    VkMemoryRequirements rq; p_vkGetBufferMemoryRequirements(dev, b, &rq);
    *mem = alloc_for(rq, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    CK(p_vkBindBufferMemory(dev, b, *mem, 0)); CK(p_vkMapMemory(dev, *mem, 0, VK_WHOLE_SIZE, 0, map));
    return b;
}
static VkImage mkimg(uint32_t w, uint32_t h, VkImageUsageFlags use, VkImageView *view) {
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R8G8B8A8_UNORM; ii.extent = (VkExtent3D){ w, h, 1 };
    ii.mipLevels = 1; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = use; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage im; CK(p_vkCreateImage(dev, &ii, NULL, &im));
    VkMemoryRequirements rq; p_vkGetImageMemoryRequirements(dev, im, &rq);
    CK(p_vkBindImageMemory(dev, im, alloc_for(rq, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0));
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, im, VK_IMAGE_VIEW_TYPE_2D,
        VK_FORMAT_R8G8B8A8_UNORM, {0}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    CK(p_vkCreateImageView(dev, &vi, NULL, view)); return im;
}
static void barrier(VkCommandBuffer cb, VkImage im, VkImageLayout from, VkImageLayout to, VkAccessFlags sa, VkAccessFlags da,
                    VkPipelineStageFlags ss, VkPipelineStageFlags ds) {
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, sa, da, from, to,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, im, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    p_vkCmdPipelineBarrier(cb, ss, ds, 0, 0, NULL, 0, NULL, 1, &b);
}

int main(int argc, char **argv) {
    Cfg c = parse_cfg(argc, argv);
    void *hv = dlopen("libvulkan.so.1", RTLD_NOW);
    if (!hv) hv = dlopen("libvulkan.so", RTLD_NOW);
    if (!hv) { fprintf(stderr, "no libvulkan: %s\n", dlerror()); return 2; }
    gipa = (PFN_vkGetInstanceProcAddr)dlsym(hv, "vkGetInstanceProcAddr");
    p_vkCreateInstance = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "dcrt-vkbench", 1, NULL, 0, VK_API_VERSION_1_0 };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app };
    VkInstance inst; CK(p_vkCreateInstance(&ici, NULL, &inst));
#define LI(n) p_##n = (PFN_##n)gipa(inst, #n); if (!p_##n) { fprintf(stderr, "missing %s\n", #n); return 2; }
    IF(LI)
    uint32_t npd = 0; CK(p_vkEnumeratePhysicalDevices(inst, &npd, NULL));
    if (!npd) { fprintf(stderr, "no Vulkan devices\n"); return 2; }
    VkPhysicalDevice pds[4]; if (npd > 4) npd = 4; p_vkEnumeratePhysicalDevices(inst, &npd, pds);
    VkPhysicalDevice pd = pds[0];
    VkPhysicalDeviceProperties props; p_vkGetPhysicalDeviceProperties(pd, &props);
    p_vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    printf("VK device=%s api=%u.%u.%u driver=0x%x maxPushConstants=%u\n", props.deviceName,
           VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion), VK_VERSION_PATCH(props.apiVersion),
           props.driverVersion, props.limits.maxPushConstantsSize);
    uint32_t nqf = 0; p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, NULL);
    VkQueueFamilyProperties qf[8]; if (nqf > 8) nqf = 8; p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, qf);
    uint32_t qfi = 0; for (uint32_t i = 0; i < nqf; i++) if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qfi = i; break; }
    float prio = 1.f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, qfi, 1, &prio };
    VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci };
    CK(p_vkCreateDevice(pd, &dci, NULL, &dev));
#define LD(n) p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n); if (!p_##n) { fprintf(stderr, "missing %s\n", #n); return 2; }
    DF(LD)
    VkQueue q; p_vkGetDeviceQueue(dev, qfi, 0, &q);

    VkCommandPoolCreateInfo cpi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, 0, qfi };
    VkCommandPool pool; CK(p_vkCreateCommandPool(dev, &cpi, NULL, &pool));
    VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
    VkCommandBuffer cb; CK(p_vkAllocateCommandBuffers(dev, &cai, &cb));
    VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkFence fence; CK(p_vkCreateFence(dev, &fci, NULL, &fence));
    VkCommandBufferBeginInfo bbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };

    /* render target */
    VkImageView rtv; (void)mkimg(W, H, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, &rtv);
    VkAttachmentDescription ad = { 0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR,
        VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkAttachmentReference ar = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sd = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 1, &ar };
    VkRenderPassCreateInfo rpi = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 1, &ad, 1, &sd };
    VkRenderPass rp; CK(p_vkCreateRenderPass(dev, &rpi, NULL, &rp));
    VkFramebufferCreateInfo fbi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rp, 1, &rtv, W, H, 1 };
    VkFramebuffer fb; CK(p_vkCreateFramebuffer(dev, &fbi, NULL, &fb));

    /* textures, uploaded once through a staging buffer */
    VkDeviceMemory sm; void *smap;
    VkBuffer stg = mkbuf((VkDeviceSize)NTEX * TEXSZ * TEXSZ * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &sm, &smap);
    VkImage tex[NTEX]; VkImageView texv[NTEX];
    CK(p_vkBeginCommandBuffer(cb, &bbi));
    for (int t = 0; t < NTEX; t++) {
        make_tex(t, (uint32_t *)smap + (size_t)t * TEXSZ * TEXSZ);
        tex[t] = mkimg(TEXSZ, TEXSZ, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &texv[t]);
        barrier(cb, tex[t], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy bic = { (VkDeviceSize)t * TEXSZ * TEXSZ * 4, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, {0, 0, 0}, { TEXSZ, TEXSZ, 1 } };
        p_vkCmdCopyBufferToImage(cb, stg, tex[t], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
        barrier(cb, tex[t], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
    CK(p_vkEndCommandBuffer(cb));
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb };
    CK(p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE)); CK(p_vkQueueWaitIdle(q));

    VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR; sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.maxLod = 0.25f;
    VkSampler samp; CK(p_vkCreateSampler(dev, &sci, NULL, &samp));
    VkDescriptorSetLayoutBinding lb = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayoutCreateInfo dli = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &lb };
    VkDescriptorSetLayout dsl; CK(p_vkCreateDescriptorSetLayout(dev, &dli, NULL, &dsl));
    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT, 0, NUNI * 16 };
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 1, &pcr };
    VkPipelineLayout pl; CK(p_vkCreatePipelineLayout(dev, &pli, NULL, &pl));
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NTEX };
    VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, NTEX, 1, &ps };
    VkDescriptorPool dp; CK(p_vkCreateDescriptorPool(dev, &dpi, NULL, &dp));
    VkDescriptorSet ds[NTEX];
    for (int t = 0; t < NTEX; t++) {
        VkDescriptorSetAllocateInfo dai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl };
        CK(p_vkAllocateDescriptorSets(dev, &dai, &ds[t]));
        VkDescriptorImageInfo dii = { samp, texv[t], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds[t], 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &dii };
        p_vkUpdateDescriptorSets(dev, 1, &w, 0, NULL);
    }

    /* pipelines: one per blend state */
    VkShaderModuleCreateInfo smi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(spv_vs), spv_vs };
    VkShaderModule vsm, fsm; CK(p_vkCreateShaderModule(dev, &smi, NULL, &vsm));
    smi.codeSize = sizeof(spv_fs); smi.pCode = spv_fs; CK(p_vkCreateShaderModule(dev, &smi, NULL, &fsm));
    VkPipelineShaderStageCreateInfo st[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vsm, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fsm, "main" } };
    VkVertexInputBindingDescription vib = { 0, sizeof(Vtx), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription via[3] = { { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 }, { 1, 0, VK_FORMAT_R32G32_SFLOAT, 8 },
                                                 { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, 16 } };
    VkPipelineVertexInputStateCreateInfo vis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 1, &vib, 3, via };
    VkPipelineInputAssemblyStateCreateInfo ias = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vps = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, NULL, 1, NULL };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dsi = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 2, dyn };
    VkPipeline pipe[2];
    for (int b = 0; b < 2; b++) {
        VkPipelineColorBlendAttachmentState cba = { VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA,
            b ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD,
            VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 0xf };
        VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE, 0, 1, &cba };
        VkGraphicsPipelineCreateInfo gpi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 2, st, &vis, &ias, NULL,
            &vps, &rs, &ms, NULL, &cbs, &dsi, pl, rp, 0 };
        CK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpi, NULL, &pipe[b]));
    }

    int qpd = (QUADS_PER_FRAME + c.draws - 1) / c.draws;
    size_t vbsize = (size_t)qpd * c.draws * 4 * sizeof(Vtx);
    VkDeviceMemory vm, im; void *vmap, *imap;
    VkBuffer vb = mkbuf(vbsize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vm, &vmap);
    VkBuffer ib = mkbuf((VkDeviceSize)qpd * 12, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &im, &imap);
    uint16_t *idx = imap;
    for (int qq = 0; qq < qpd; qq++) { uint16_t b = qq * 4; uint16_t *o = idx + qq * 6;
        o[0] = b; o[1] = b + 1; o[2] = b + 2; o[3] = b; o[4] = b + 2; o[5] = b + 3; }
    printf("VK host_coherent=%d\n", coherent_host);
    float uni[NUNI * 4];
    VkViewport vp = { 0, 0, W, H, 0, 1 }; VkRect2D sc = { {0, 0}, { W, H } };
    VkClearValue cv = { .color = { { 0.1f, 0.1f, 0.2f, 1.f } } };
    VkRenderPassBeginInfo rbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, sc, 1, &cv };

    int total = c.warmup + c.frames;
    double *cpu = malloc(sizeof(double) * total), *tot = malloc(sizeof(double) * total);
    for (int f = 0; f < total; f++) {
        double t0 = now_ms();
        CK(p_vkResetCommandPool(dev, pool, 0));
        CK(p_vkBeginCommandBuffer(cb, &bbi));
        p_vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        p_vkCmdSetViewport(cb, 0, 1, &vp); p_vkCmdSetScissor(cb, 0, 1, &sc);
        VkDeviceSize zero = 0;
        p_vkCmdBindVertexBuffers(cb, 0, 1, &vb, &zero);
        p_vkCmdBindIndexBuffer(cb, ib, 0, VK_INDEX_TYPE_UINT16);
        int qleft = QUADS_PER_FRAME, cur = -1;
        for (int d = 0; d < c.draws && qleft > 0; d++) {
            int nq = qleft < qpd ? qleft : qpd; qleft -= nq;
            int base = d * qpd * 4;
            fill_quads((Vtx *)vmap + base, nq, d, f);
            int bs = (d / c.blend_every) & 1;
            if (bs != cur) { p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe[bs]); cur = bs; }
            p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds[(d * 7 + f) % NTEX], 0, NULL);
            fill_uniforms(uni, d, f);
            p_vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(uni), uni);
            p_vkCmdDrawIndexed(cb, nq * 6, 1, 0, base, 0);
        }
        p_vkCmdEndRenderPass(cb);
        CK(p_vkEndCommandBuffer(cb));
        if (!coherent_host) { VkMappedMemoryRange r = { VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, NULL, vm, 0, VK_WHOLE_SIZE }; p_vkFlushMappedMemoryRanges(dev, 1, &r); }
        CK(p_vkQueueSubmit(q, 1, &si, fence));
        double t1 = now_ms();
        CK(p_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
        CK(p_vkResetFences(dev, 1, &fence));
        double t2 = now_ms();
        if (f >= c.warmup) { cpu[f - c.warmup] = t1 - t0; tot[f - c.warmup] = t2 - t0; }
    }
    report("vulkan", &c, cpu, tot, c.frames);
    return 0;
}
