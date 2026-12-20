/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the NXAevora contributors */
/* XS-1's T1 (coord/mac-xs1-spec.md): does the device's driver keep a vertex program's stores to storage buffers with the
   rasterizer discarded, as the capture by stores needs where there is no transform feedback (MoltenVK, KosmicKrisp)?
   vertex_store.vert stores each vertex's words at slot * stride + offset, slot = VertexIndex - first_vertex, only where
   slot < slots[b]. Cases, each compared word for word, the words it must not store left as they were:
   (a) a point list of 1000 vertices from a first vertex of 37, a gap of two words in each of buffer 0's strides
   (b) a triangle list of 1000 vertices whose slots stop at 999: the tail vertex stores nothing
   (c) a point list of 1000 vertices into buffers bound for 500: nothing past them
   (d) (a) with every uniform buffer and storage buffer the vertex set may bind besides (D1-c) */
#define VOLK_IMPLEMENTATION
#include "volk.h"
#include "common/gpu/vk/vk_common.h"
#include "vertex_store_spv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SENTINEL 0xDEADBEEFu
#define STRIDE0  6u /* words: four stored and a gap of two */
#define STRIDE1  3u /* words: one stored at word 1 */
#define VERTS    1000u
#define FIRST    37u
#define ALIGN    256u /* every binding's offset, a multiple of any device's minStorageBufferOffsetAlignment */

static int failures;
static VkDevice dev;
static VkQueue queue;
static uint32_t family;
static VkPhysicalDeviceMemoryProperties memory;

#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                                               \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)
#define VK(x)                                                                                                          \
    do {                                                                                                               \
        VkResult r_ = (x);                                                                                             \
        if (r_ != VK_SUCCESS) {                                                                                        \
            fprintf(stderr, "vertex_store: %s failed: %s\n", #x, snx_vk_result_str(r_));                               \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)

static float expect_word(uint32_t slot, uint32_t k) {
    const float v[4] = {(float)slot, (float)slot * 0.5f + 1.0f, -(float)slot, 3.0f};
    return v[k];
}
static uint32_t bits(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

typedef struct {
    VkBuffer buf;
    VkDeviceMemory mem;
    uint32_t* words;
    VkDeviceSize size;
} Host;
static Host host_buffer(VkDeviceSize size) {
    Host h = {.size = size};
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                             .size = size,
                             .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VK(vkCreateBuffer(dev, &bi, NULL, &h.buf));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, h.buf, &req);
    const VkMemoryPropertyFlags need = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < memory.memoryTypeCount; i++)
        if ((req.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & need) == need) {
            type = i;
            break;
        }
    if (type == UINT32_MAX) {
        fprintf(stderr, "vertex_store: no host-visible coherent memory\n");
        exit(1);
    }
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                               .allocationSize = req.size,
                               .memoryTypeIndex = type};
    VK(vkAllocateMemory(dev, &ai, NULL, &h.mem));
    VK(vkBindBufferMemory(dev, h.buf, h.mem, 0));
    VK(vkMapMemory(dev, h.mem, 0, size, 0, (void**)&h.words));
    return h;
}

/* one draw of the case: the buffer's layout is the words at 0, buffer 0 at out0, buffer 1 at out1, and for big the
   uniform and other storage buffers' zeros at zeros. bound0/1 bytes of each are bound */
static void run(const char* name, int big, VkPrimitiveTopology topology, uint32_t slots0, uint32_t slots1,
                VkDeviceSize bound0, VkDeviceSize bound1) {
    const VkDeviceSize out0 = ALIGN, out1 = out0 + ((VERTS * STRIDE0 * 4 + ALIGN - 1) / ALIGN) * ALIGN;
    const VkDeviceSize zeros = out1 + ((VERTS * STRIDE1 * 4 + ALIGN - 1) / ALIGN) * ALIGN;
    Host h = host_buffer(zeros + ALIGN);
    for (VkDeviceSize i = 0; i < h.size / 4; i++) h.words[i] = SENTINEL;
    memset((uint8_t*)h.words + zeros, 0, ALIGN);
    h.words[0] = FIRST, h.words[1] = slots0, h.words[2] = slots1;

    VkDescriptorSetLayoutBinding b[5] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL},
        {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 18, VK_SHADER_STAGE_VERTEX_BIT, NULL},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 11, VK_SHADER_STAGE_VERTEX_BIT, NULL}};
    VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                          .bindingCount = big ? 5 : 3,
                                          .pBindings = b};
    VkDescriptorSetLayout dsl;
    VK(vkCreateDescriptorSetLayout(dev, &li, NULL, &dsl));
    VkPushConstantRange pr = {VK_SHADER_STAGE_VERTEX_BIT, 0, 8};
    VkPipelineLayoutCreateInfo pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                      .setLayoutCount = 1,
                                      .pSetLayouts = &dsl,
                                      .pushConstantRangeCount = 1,
                                      .pPushConstantRanges = &pr};
    VkPipelineLayout layout;
    VK(vkCreatePipelineLayout(dev, &pli, NULL, &layout));
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 14}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 18}};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                     .maxSets = 1,
                                     .poolSizeCount = 2,
                                     .pPoolSizes = ps};
    VkDescriptorPool pool;
    VK(vkCreateDescriptorPool(dev, &pi, NULL, &pool));
    VkDescriptorSetAllocateInfo sai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                       .descriptorPool = pool,
                                       .descriptorSetCount = 1,
                                       .pSetLayouts = &dsl};
    VkDescriptorSet set;
    VK(vkAllocateDescriptorSets(dev, &sai, &set));
    VkDescriptorBufferInfo bi[3 + 18 + 11];
    bi[0] = (VkDescriptorBufferInfo){h.buf, 0, 16};
    bi[1] = (VkDescriptorBufferInfo){h.buf, out0, bound0};
    bi[2] = (VkDescriptorBufferInfo){h.buf, out1, bound1};
    for (int i = 0; i < 29; i++) bi[3 + i] = (VkDescriptorBufferInfo){h.buf, zeros, 16};
    VkWriteDescriptorSet w[5];
    for (int i = 0; i < 5; i++)
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                      .dstSet = set,
                                      .dstBinding = (uint32_t)i,
                                      .descriptorCount = i < 3 ? 1 : i == 3 ? 18 : 11,
                                      .descriptorType = i == 3 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                                               : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                      .pBufferInfo = &bi[i < 3 ? i : i == 3 ? 3 : 21]};
    vkUpdateDescriptorSets(dev, big ? 5 : 3, w, 0, NULL);

    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                   .codeSize = (size_t)(big ? vertex_store_big_spv_size : vertex_store_spv_size),
                                   .pCode = big ? vertex_store_big_spv : vertex_store_spv};
    VkShaderModule module;
    VK(vkCreateShaderModule(dev, &mi, NULL, &module));
    VkPipelineShaderStageCreateInfo stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                             .stage = VK_SHADER_STAGE_VERTEX_BIT,
                                             .module = module,
                                             .pName = "main"};
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = topology};
    VkViewport viewport = {0, 0, 1, 1, 0, 1};
    VkRect2D scissor = {{0, 0}, {1, 1}};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                            .viewportCount = 1,
                                            .pViewports = &viewport,
                                            .scissorCount = 1,
                                            .pScissors = &scissor};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .rasterizerDiscardEnable = VK_TRUE,
                                                 .polygonMode = VK_POLYGON_MODE_FILL,
                                                 .cullMode = VK_CULL_MODE_NONE,
                                                 .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .pNext = &ri,
                                       .stageCount = 1,
                                       .pStages = &stage,
                                       .pVertexInputState = &vi,
                                       .pInputAssemblyState = &ia,
                                       .pViewportState = &vp,
                                       .pRasterizationState = &rs,
                                       .pMultisampleState = &ms,
                                       .layout = layout};
    VkPipeline pipe;
    VK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gi, NULL, &pipe));

    VkCommandPoolCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = family};
    VkCommandPool cpool;
    VK(vkCreateCommandPool(dev, &ci, NULL, &cpool));
    VkCommandBufferAllocateInfo cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                       .commandPool = cpool,
                                       .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                       .commandBufferCount = 1};
    VkCommandBuffer cb;
    VK(vkAllocateCommandBuffers(dev, &cai, &cb));
    VkCommandBufferBeginInfo cbi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                    .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK(vkBeginCommandBuffer(cb, &cbi));
    VkRenderingInfo rinfo = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = scissor, .layerCount = 1};
    vkCmdBeginRendering(cb, &rinfo);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, NULL);
    const uint32_t strides[2] = {STRIDE0, STRIDE1};
    vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof strides, strides);
    vkCmdDraw(cb, VERTS, 1, FIRST, 0);
    vkCmdEndRendering(cb);
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                           .srcStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                           .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
                           .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &di);
    VK(vkEndCommandBuffer(cb));
    VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    VK(vkCreateFence(dev, &fi, NULL, &fence));
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
    VK(vkQueueSubmit(queue, 1, &si, fence));
    VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, 10ull * 1000000000ull));

    /* every slot below slots stored, every other word as it was */
    const uint32_t* o0 = h.words + out0 / 4;
    const uint32_t* o1 = h.words + out1 / 4;
    uint32_t wrong0 = 0, wrong1 = 0, stored0 = 0, stored1 = 0;
    for (uint32_t s = 0; s < VERTS; s++) {
        for (uint32_t k = 0; k < STRIDE0; k++) {
            const int store = s < slots0 && k < 4;
            const uint32_t want = store ? bits(expect_word(s, k)) : SENTINEL;
            wrong0 += o0[s * STRIDE0 + k] != want;
            stored0 += store;
        }
        for (uint32_t k = 0; k < STRIDE1; k++) {
            const int store = s < slots1 && k == 1;
            const uint32_t want = store ? bits(expect_word(s, 1)) : SENTINEL;
            wrong1 += o1[s * STRIDE1 + k] != want;
            stored1 += store;
        }
    }
    printf("vertex_store: %s: buffer 0 %u words stored, %u wrong; buffer 1 %u stored, %u wrong\n", name, stored0,
           wrong0, stored1, wrong1);
    CHECK(!wrong0 && !wrong1);

    vkDestroyFence(dev, fence, NULL);
    vkDestroyCommandPool(dev, cpool, NULL);
    vkDestroyPipeline(dev, pipe, NULL);
    vkDestroyShaderModule(dev, module, NULL);
    vkDestroyDescriptorPool(dev, pool, NULL);
    vkDestroyPipelineLayout(dev, layout, NULL);
    vkDestroyDescriptorSetLayout(dev, dsl, NULL);
    vkUnmapMemory(dev, h.mem);
    vkDestroyBuffer(dev, h.buf, NULL);
    vkFreeMemory(dev, h.mem, NULL);
}

int main(void) {
    if (volkInitialize() != VK_SUCCESS) {
        fprintf(stderr, "vertex_store: no Vulkan loader\n");
        return 1;
    }
    SnxVkInstanceInfo ii = {.app_name = "vertex_store", .portability = true};
    SnxVkInstance inst;
    VK(snx_vk_instance_create(&ii, &inst));
    uint32_t n = 1;
    VkPhysicalDevice phys;
    VkResult r = vkEnumeratePhysicalDevices(inst.instance, &n, &phys);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !n) {
        fprintf(stderr, "vertex_store: no Vulkan device\n");
        return 1;
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(phys, &props);
    VkPhysicalDeviceFeatures have;
    vkGetPhysicalDeviceFeatures(phys, &have);
    printf("vertex_store: %s, Vulkan %u.%u, driver %08x, vertex-stage stores %s\n", props.deviceName,
           VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion), props.driverVersion,
           have.vertexPipelineStoresAndAtomics ? "yes" : "no");
    if (!have.vertexPipelineStoresAndAtomics || props.limits.minStorageBufferOffsetAlignment > ALIGN) {
        fprintf(stderr, "vertex_store: the device cannot run the test\n");
        return 1;
    }
    family = snx_vk_queue_family(phys, VK_QUEUE_GRAPHICS_BIT, VK_NULL_HANDLE, 0);
    if (family == UINT32_MAX) {
        fprintf(stderr, "vertex_store: no graphics queue\n");
        return 1;
    }
    vkGetPhysicalDeviceMemoryProperties(phys, &memory);
    SnxVkExtensions ext;
    const char* names[1];
    uint32_t next = 0;
    if (snx_vk_device_extensions(phys, &ext)) {
        if (snx_vk_extensions_has(&ext, "VK_KHR_portability_subset")) names[next++] = "VK_KHR_portability_subset";
        snx_vk_extensions_free(&ext);
    }
    VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
                                            .synchronization2 = VK_TRUE,
                                            .dynamicRendering = VK_TRUE};
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                                    .pNext = &f13,
                                    .features = {.vertexPipelineStoresAndAtomics = VK_TRUE}};
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo q = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                 .queueFamilyIndex = family, .queueCount = 1, .pQueuePriorities = &priority};
    VkDeviceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f2,
                             .queueCreateInfoCount = 1, .pQueueCreateInfos = &q,
                             .enabledExtensionCount = next, .ppEnabledExtensionNames = names};
    VK(vkCreateDevice(phys, &ci, NULL, &dev));
    volkLoadDevice(dev);
    vkGetDeviceQueue(dev, family, 0, &queue);

    const VkDeviceSize all0 = (VkDeviceSize)VERTS * STRIDE0 * 4, all1 = (VkDeviceSize)VERTS * STRIDE1 * 4;
    run("(a) points from 37", 0, VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VERTS, VERTS, all0, all1);
    run("(b) triangles, the tail not stored", 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VERTS - VERTS % 3,
        VERTS - VERTS % 3, all0, all1);
    run("(c) buffers bound for 500", 0, VK_PRIMITIVE_TOPOLOGY_POINT_LIST, 500, 500, 500ull * STRIDE0 * 4,
        500ull * STRIDE1 * 4);
    run("(d) points with every buffer bound", 1, VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VERTS, VERTS, all0, all1);

    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(inst.instance, NULL);
    if (failures) return 1;
    printf("vertex_store: ok\n");
    return 0;
}
