/* Copyright 2024 Kinglet B.V.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "aex_backend.h"
#include "aex_draw_params.h"
#include "aex_vulkan_backend.h"
#include "aex_spirv_emitter.h"
#include "aex_uniform_pack.h"
#include "aex_attrib_fetch.h"
#include "sampler_2d.h"
#include "attrib_set.h"
#include "sl_shader.h"
#include "sl_uniforms.h"
#include "primitive_assembly.h"

/* The Vulkan backend, second accelerator behind the seam (after D3D11). This
 * file currently lands the device creation, the diagnostic describe and the
 * clear/readback probe; the draw path and flush_ follow in later commits. When
 * Vulkan headers are unavailable the whole implementation compiles to stubs so
 * the library still builds everywhere.
 */

#if defined( __has_include)
# if __has_include(<vulkan/vulkan.h>)
#  define AEX_HAVE_VULKAN 1
# endif
#endif

#ifdef AEX_HAVE_VULKAN

#include <vulkan/vulkan.h>

/* One compiled pipeline, keyed by the program's vertex+fragment shader pair (same
 * cache key as the D3D11 backend). Holds the SPIR-V modules, the graphics
 * pipeline and its layout. */
struct aex_vulkan_pipeline {
  struct sl_shader *vs_sh_;
  struct sl_shader *fs_sh_;
  uint64_t state_sig_;            /* baked pipeline state (blend/depth/topology) */
  VkShaderModule vs_mod_;
  VkShaderModule fs_mod_;
  VkPipelineLayout layout_;
  VkPipeline pipe_;
  struct aex_vulkan_pipeline *next_;
};

/* Resident render target: the RGBA8 color image and its framebuffer plus the
 * depth buffer, sized to the framebuffer. Recreated only when the size changes. */
struct aex_vulkan_target {
  unsigned int width_, height_;
  VkImage color_;
  VkDeviceMemory color_mem_;
  VkImageView color_view_;
  VkImage depth_;
  VkDeviceMemory depth_mem_;
  VkImageView depth_view_;
  VkFramebuffer fb_;
  VkRenderPass rp_;              /* render pass valid for this depth/no-depth shape */
  int rp_has_depth_;
};

struct aex_vulkan_backend {
  VkInstance instance_;
  VkPhysicalDevice physical_;
  VkDevice device_;
  VkQueue queue_;
  uint32_t queue_family_;
  int device_type_;
  uint32_t api_version_;
  char device_name_[256];

  /* Draw path */
  struct aex_vulkan_pipeline *pipelines_;
  struct aex_vulkan_target target_;
  VkDescriptorSetLayout dsl_;      /* set 0: binding 0 = uniform block, 1+n = samplers */
  VkDescriptorPool dpool_;
  VkDescriptorSet dset_;
  VkCommandPool cmd_pool_;
  VkCommandBuffer cmd_;
  int cmd_in_flight_;             /* cmd_ was begun and not yet submitted */

  /* Persistent host-visible buffers reused across draws (grow-only). During a
   * batch they accumulate every draw's vertex/uniform data at increasing
   * offsets; the used offsets reset when the batch is submitted at flush. */
  VkBuffer pv_buf_;  VkDeviceMemory pv_mem_;  size_t pv_cap_;
  VkBuffer pu_buf_;  VkDeviceMemory pu_mem_;  size_t pu_cap_;
  size_t frame_vused_, frame_uused_;

  /* Frame batching: draws between flushes are recorded into one command buffer
   * with the render pass held open, and submitted once in vk_flush. */
  int frame_open_;
  unsigned int frame_width_, frame_height_;
  int frame_depth_;
  int color_in_attachment_;       /* current color image layout is COLOR_ATTACHMENT */
  uint32_t frame_set_count_;      /* descriptor sets allocated this batch */
  VkBuffer seed_stage_;           /* seed staging buffer, freed after frame submit */
  VkDeviceMemory seed_stage_mem_;
  VkSampler sampler_linear_;
  VkSampler sampler_nearest_;

  /* Sampler upload cache: a VkImage per (sampler, level-0 bitmap) so a texture
   * that does not change is uploaded once, not on every draw. */
  struct aex_vk_sampler_cache {
    struct sampler_2d *s2d_;
    void *bitmap0_;
    int width_, height_, num_maps_;
    VkImage img_;
    VkDeviceMemory mem_;
    VkImageView view_;
    struct aex_vk_sampler_cache *next_;
  } *sampler_cache_;

  /* Deferred readback: which CPU buffers the resident target maps to. */
  int dirty_;
  int target_valid_;
  unsigned long target_gen_;
  uint8_t *rb_rgba_;
  size_t rb_rgba_stride_;
  unsigned int rb_width_, rb_height_;
};

static struct aex_vulkan_backend *vk_data(struct aex_backend *backend) {
  return (struct aex_vulkan_backend *) backend->data_;
}

/* Find a memory type index with the given type bits and required properties. */
static int vk_find_memory_type(VkPhysicalDevice phys, uint32_t type_bits,
                               VkMemoryPropertyFlags props, uint32_t *pindex) {
  VkPhysicalDeviceMemoryProperties mp;
  uint32_t i;
  vkGetPhysicalDeviceMemoryProperties(phys, &mp);
  for (i = 0; i < mp.memoryTypeCount; i++) {
    if ((type_bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) {
      *pindex = i;
      return 0;
    }
  }
  return -1;
}

/* Pick the first physical device that has a graphics+compute-less queue family
 * (graphics is enough for our offscreen use). Prefer a discrete GPU. */
static int vk_pick_physical(VkInstance inst, VkPhysicalDevice *pphys, uint32_t *pfamily) {
  uint32_t count = 0, i;
  VkPhysicalDevice best = VK_NULL_HANDLE;
  uint32_t best_family = 0;
  int best_score = -1;
  if (vkEnumeratePhysicalDevices(inst, &count, NULL) != VK_SUCCESS || count == 0) return -1;
  {
    VkPhysicalDevice *devs = (VkPhysicalDevice *) malloc(count * sizeof(VkPhysicalDevice));
    if (!devs) return -1;
    if (vkEnumeratePhysicalDevices(inst, &count, devs) != VK_SUCCESS) { free(devs); return -1; }
    for (i = 0; i < count; i++) {
      VkPhysicalDeviceProperties props;
      uint32_t qcount = 0, q;
      int score;
      vkGetPhysicalDeviceProperties(devs[i], &props);
      score = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) ? 100 :
              (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) ? 50 : 10;
      vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qcount, NULL);
      {
        VkQueueFamilyProperties *qf = (VkQueueFamilyProperties *) malloc(qcount * sizeof(VkQueueFamilyProperties));
        int found = 0;
        uint32_t fam = 0;
        if (qf) {
          vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qcount, qf);
          for (q = 0; q < qcount; q++) {
            if (qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) { found = 1; fam = q; break; }
          }
          free(qf);
        }
        if (found && score > best_score) {
          best_score = score;
          best = devs[i];
          best_family = fam;
        }
      }
    }
    free(devs);
  }
  if (best == VK_NULL_HANDLE) return -1;
  *pphys = best;
  *pfamily = best_family;
  return 0;
}

/* One-shot helper: create a command pool + buffer, record, submit, wait, free. */
struct vk_cmd {
  VkCommandPool pool_;
  VkCommandBuffer buf_;
};

static int vk_begin_one_shot(struct aex_vulkan_backend *b, struct vk_cmd *cmd) {
  VkCommandPoolCreateInfo pci;
  VkCommandBufferAllocateInfo ai;
  VkCommandBufferBeginInfo bi;
  memset(&pci, 0, sizeof(pci));
  pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
  pci.queueFamilyIndex = b->queue_family_;
  if (vkCreateCommandPool(b->device_, &pci, NULL, &cmd->pool_) != VK_SUCCESS) return -1;
  memset(&ai, 0, sizeof(ai));
  ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  ai.commandPool = cmd->pool_;
  ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ai.commandBufferCount = 1;
  if (vkAllocateCommandBuffers(b->device_, &ai, &cmd->buf_) != VK_SUCCESS) {
    vkDestroyCommandPool(b->device_, cmd->pool_, NULL);
    return -1;
  }
  memset(&bi, 0, sizeof(bi));
  bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (vkBeginCommandBuffer(cmd->buf_, &bi) != VK_SUCCESS) {
    vkDestroyCommandPool(b->device_, cmd->pool_, NULL);
    return -1;
  }
  return 0;
}

static int vk_end_submit(struct aex_vulkan_backend *b, struct vk_cmd *cmd) {
  VkSubmitInfo si;
  int rc = 0;
  if (vkEndCommandBuffer(cmd->buf_) != VK_SUCCESS) rc = -1;
  if (!rc) {
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd->buf_;
    if (vkQueueSubmit(b->queue_, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) rc = -1;
    else if (vkQueueWaitIdle(b->queue_) != VK_SUCCESS) rc = -1;
  }
  vkDestroyCommandPool(b->device_, cmd->pool_, NULL);
  return rc;
}

static void vk_image_barrier(VkCommandBuffer cb, VkImage img,
                             VkImageLayout oldl, VkImageLayout newl,
                             VkAccessFlags src, VkAccessFlags dst,
                             VkPipelineStageFlags srcs, VkPipelineStageFlags dsts) {
  VkImageMemoryBarrier b;
  memset(&b, 0, sizeof(b));
  b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  b.oldLayout = oldl;
  b.newLayout = newl;
  b.srcAccessMask = src;
  b.dstAccessMask = dst;
  b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = img;
  b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  b.subresourceRange.levelCount = 1;
  b.subresourceRange.layerCount = 1;
  vkCmdPipelineBarrier(cb, srcs, dsts, 0, 0, NULL, 0, NULL, 1, &b);
}

/* -------------------------------------------------------------------------
 * Draw path.
 *
 * Mirrors the D3D11 backend: pack vertices on the CPU exactly as the software
 * rasterizer does (aex_attrib_fetch_component), pack uniforms with the shared
 * aex_pack_uniform_block, render into a resident RGBA8 target, and defer the
 * readback to flush_(). Shaders come from the SPIR-V emitter.
 * ------------------------------------------------------------------------- */

/* Map a GLES2 primitive mode to a Vulkan topology. Indexed draws are unrolled
 * into a per-element vertex buffer, so topology applies to the element sequence.
 * Returns 0 for modes with no Vulkan topology (line loop, triangle fan), which
 * the backend declines to software. */
static int mode_to_topology(primitive_assembly_mode_t mode, VkPrimitiveTopology *ptopo) {
  switch (mode) {
    case PAM_POINTS: *ptopo = VK_PRIMITIVE_TOPOLOGY_POINT_LIST; return 1;
    case PAM_LINES: *ptopo = VK_PRIMITIVE_TOPOLOGY_LINE_LIST; return 1;
    case PAM_LINE_STRIP: *ptopo = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP; return 1;
    case PAM_TRIANGLES: *ptopo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; return 1;
    case PAM_TRIANGLE_STRIP: *ptopo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; return 1;
    case PAM_LINE_LOOP:
    case PAM_TRIANGLE_FAN:
    default: return 0;
  }
}

/* Create a device-local image + memory + view. Returns 0 on success. */
static int vk_create_image(struct aex_vulkan_backend *b, unsigned int w, unsigned int h,
                           unsigned int mip_levels, VkFormat fmt, VkImageUsageFlags usage,
                           VkImage *pimg, VkDeviceMemory *pmem, VkImageView *pview) {
  VkImageCreateInfo ici;
  VkMemoryRequirements mr;
  VkMemoryAllocateInfo mai;
  VkImageViewCreateInfo vci;
  memset(&ici, 0, sizeof(ici));
  ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ici.imageType = VK_IMAGE_TYPE_2D;
  ici.format = fmt;
  ici.extent.width = w;
  ici.extent.height = h;
  ici.extent.depth = 1;
  ici.mipLevels = mip_levels ? mip_levels : 1;
  ici.arrayLayers = 1;
  ici.samples = VK_SAMPLE_COUNT_1_BIT;
  ici.tiling = VK_IMAGE_TILING_OPTIMAL;
  ici.usage = usage;
  ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  if (vkCreateImage(b->device_, &ici, NULL, pimg) != VK_SUCCESS) return -1;
  vkGetImageMemoryRequirements(b->device_, *pimg, &mr);
  memset(&mai, 0, sizeof(mai));
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = mr.size;
  if (vk_find_memory_type(b->physical_, mr.memoryTypeBits,
                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mai.memoryTypeIndex)) return -1;
  if (vkAllocateMemory(b->device_, &mai, NULL, pmem) != VK_SUCCESS) return -1;
  if (vkBindImageMemory(b->device_, *pimg, *pmem, 0) != VK_SUCCESS) return -1;
  memset(&vci, 0, sizeof(vci));
  vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  vci.image = *pimg;
  vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vci.format = fmt;
  vci.subresourceRange.aspectMask = (fmt == VK_FORMAT_D32_SFLOAT)
                                      ? VK_IMAGE_ASPECT_DEPTH_BIT
                                      : (fmt == VK_FORMAT_D24_UNORM_S8_UINT)
                                        ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                        : VK_IMAGE_ASPECT_COLOR_BIT;
  vci.subresourceRange.levelCount = mip_levels ? mip_levels : 1;
  vci.subresourceRange.layerCount = 1;
  if (vkCreateImageView(b->device_, &vci, NULL, pview) != VK_SUCCESS) return -1;
  return 0;
}

static void vk_destroy_target(struct aex_vulkan_backend *b) {
  struct aex_vulkan_target *t = &b->target_;
  if (t->fb_) vkDestroyFramebuffer(b->device_, t->fb_, NULL);
  if (t->rp_) vkDestroyRenderPass(b->device_, t->rp_, NULL);
  if (t->color_view_) vkDestroyImageView(b->device_, t->color_view_, NULL);
  if (t->color_) vkDestroyImage(b->device_, t->color_, NULL);
  if (t->color_mem_) vkFreeMemory(b->device_, t->color_mem_, NULL);
  if (t->depth_view_) vkDestroyImageView(b->device_, t->depth_view_, NULL);
  if (t->depth_) vkDestroyImage(b->device_, t->depth_, NULL);
  if (t->depth_mem_) vkFreeMemory(b->device_, t->depth_mem_, NULL);
  memset(t, 0, sizeof(*t));
}

/* Build a render pass with one color attachment (RGBA8, cleared to the seed) and
 * optionally a depth attachment. The color load op is LOAD because the target is
 * seeded from the CPU framebuffer before the draw; depth is also LOAD. */
static int vk_create_render_pass(struct aex_vulkan_backend *b, int has_depth, VkRenderPass *prp) {
  VkAttachmentDescription att[2];
  VkAttachmentReference color_ref, depth_ref;
  VkSubpassDescription sub;
  VkSubpassDependency dep;
  VkRenderPassCreateInfo rci;
  uint32_t natt = 0;
  memset(att, 0, sizeof(att));
  att[natt].format = VK_FORMAT_R8G8B8A8_UNORM;
  att[natt].samples = VK_SAMPLE_COUNT_1_BIT;
  att[natt].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  att[natt].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  att[natt].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  att[natt].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  att[natt].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  att[natt].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color_ref.attachment = natt;
  color_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  natt++;
  if (has_depth) {
    att[natt].format = VK_FORMAT_D24_UNORM_S8_UINT;
    att[natt].samples = VK_SAMPLE_COUNT_1_BIT;
    att[natt].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att[natt].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att[natt].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att[natt].stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
    att[natt].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    att[natt].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth_ref.attachment = natt;
    depth_ref.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    natt++;
  }
  memset(&sub, 0, sizeof(sub));
  sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  sub.colorAttachmentCount = 1;
  sub.pColorAttachments = &color_ref;
  sub.pDepthStencilAttachment = has_depth ? &depth_ref : NULL;
  memset(&dep, 0, sizeof(dep));
  dep.srcSubpass = VK_SUBPASS_EXTERNAL;
  dep.dstSubpass = 0;
  dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
  dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
  dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  memset(&rci, 0, sizeof(rci));
  rci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  rci.attachmentCount = natt;
  rci.pAttachments = att;
  rci.subpassCount = 1;
  rci.pSubpasses = &sub;
  rci.dependencyCount = 1;
  rci.pDependencies = &dep;
  if (vkCreateRenderPass(b->device_, &rci, NULL, prp) != VK_SUCCESS) return -1;
  return 0;
}

/* Ensure the resident target matches width x height and has a depth buffer iff
 * want_depth. Recreates only when the size or depth shape changes. */
static int vk_ensure_target(struct aex_vulkan_backend *b, unsigned int width, unsigned int height,
                            int want_depth) {
  struct aex_vulkan_target *t = &b->target_;
  if (t->color_ && t->width_ == width && t->height_ == height && t->rp_has_depth_ == want_depth)
    return 0;
  /* Recreating loses the image contents: force a re-seed on the next draw. */
  b->target_valid_ = 0;
  b->color_in_attachment_ = 0;
  vkDeviceWaitIdle(b->device_);
  vk_destroy_target(b);
  t->width_ = width;
  t->height_ = height;
  t->rp_has_depth_ = want_depth;
  if (vk_create_image(b, width, height, 1, VK_FORMAT_R8G8B8A8_UNORM,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                      VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      &t->color_, &t->color_mem_, &t->color_view_)) return -1;
  if (want_depth) {
    if (vk_create_image(b, width, height, 1, VK_FORMAT_D24_UNORM_S8_UINT,
                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                        &t->depth_, &t->depth_mem_, &t->depth_view_)) return -1;
  }
  if (vk_create_render_pass(b, want_depth, &t->rp_)) return -1;
  {
    VkImageView views[2];
    VkFramebufferCreateInfo fci;
    uint32_t n = 0;
    views[n++] = t->color_view_;
    if (want_depth) views[n++] = t->depth_view_;
    memset(&fci, 0, sizeof(fci));
    fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = t->rp_;
    fci.attachmentCount = n;
    fci.pAttachments = views;
    fci.width = width;
    fci.height = height;
    fci.layers = 1;
    if (vkCreateFramebuffer(b->device_, &fci, NULL, &t->fb_) != VK_SUCCESS) return -1;
  }
  return 0;
}

/* Create a shader module from SPIR-V words. */
static VkShaderModule vk_make_module(struct aex_vulkan_backend *b, const uint32_t *words, size_t n) {
  VkShaderModuleCreateInfo ci;
  VkShaderModule mod = VK_NULL_HANDLE;
  memset(&ci, 0, sizeof(ci));
  ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  ci.codeSize = n * sizeof(uint32_t);
  ci.pCode = words;
  if (vkCreateShaderModule(b->device_, &ci, NULL, &mod) != VK_SUCCESS) return VK_NULL_HANDLE;
  return mod;
}

/* Map GL blend func/eq to Vulkan. */
static VkBlendFactor blend_func_vk(blend_func_t f) {
  switch (f) {
    case BF_ZERO: return VK_BLEND_FACTOR_ZERO;
    case BF_ONE: return VK_BLEND_FACTOR_ONE;
    case BF_SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR;
    case BF_ONE_MINUS_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case BF_DST_COLOR: return VK_BLEND_FACTOR_DST_COLOR;
    case BF_ONE_MINUS_DST_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case BF_SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
    case BF_ONE_MINUS_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case BF_DST_ALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
    case BF_ONE_MINUS_DST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case BF_CONSTANT_COLOR: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case BF_ONE_MINUS_CONSTANT_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case BF_CONSTANT_ALPHA: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
    case BF_ONE_MINUS_CONSTANT_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    case BF_SRC_ALPHA_SATURATE: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    default: return VK_BLEND_FACTOR_ONE;
  }
}

static VkBlendOp blend_eq_vk(blend_eq_t e) {
  switch (e) {
    case BEQ_FUNC_ADD: return VK_BLEND_OP_ADD;
    case BEQ_FUNC_SUBTRACT: return VK_BLEND_OP_SUBTRACT;
    case BEQ_FUNC_REVERSE_SUBTRACT: return VK_BLEND_OP_REVERSE_SUBTRACT;
    default: return VK_BLEND_OP_ADD;
  }
}

static VkCompareOp zbuf_func_vk(primitive_assembly_zbuf_func_t f) {
  switch (f) {
    case PAZF_NEVER: return VK_COMPARE_OP_NEVER;
    case PAZF_LESS: return VK_COMPARE_OP_LESS;
    case PAZF_EQUAL: return VK_COMPARE_OP_EQUAL;
    case PAZF_LEQUAL: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case PAZF_GREATER: return VK_COMPARE_OP_GREATER;
    case PAZF_NOTEQUAL: return VK_COMPARE_OP_NOT_EQUAL;
    case PAZF_GEQUAL: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case PAZF_ALWAYS: return VK_COMPARE_OP_ALWAYS;
    default: return VK_COMPARE_OP_ALWAYS;
  }
}

static VkStencilOp stencil_op_vk(primitive_assembly_stencil_op_t o) {
  switch (o) {
    case PASO_ZERO: return VK_STENCIL_OP_ZERO;
    case PASO_REPLACE: return VK_STENCIL_OP_REPLACE;
    case PASO_INCR: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
    case PASO_DECR: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case PASO_INCR_WRAP: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
    case PASO_DECR_WRAP: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    case PASO_INVERT: return VK_STENCIL_OP_INVERT;
    case PASO_KEEP: default: return VK_STENCIL_OP_KEEP;
  }
}

static VkCompareOp stencil_func_vk(primitive_assembly_stencil_func_t f) {
  switch (f) {
    case PASF_EQUAL: return VK_COMPARE_OP_EQUAL;
    case PASF_NOTEQUAL: return VK_COMPARE_OP_NOT_EQUAL;
    case PASF_LESS: return VK_COMPARE_OP_LESS;
    case PASF_GREATER: return VK_COMPARE_OP_GREATER;
    case PASF_LEQUAL: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case PASF_GEQUAL: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case PASF_NEVER: return VK_COMPARE_OP_NEVER;
    case PASF_ALWAYS: default: return VK_COMPARE_OP_ALWAYS;
  }
}

/* A hash of every draw-param field that the graphics pipeline bakes in, so a
 * pipeline is only reused for draws whose baked state matches. Blend/depth/cull/
 * topology and the depth attachment shape all matter. */
static uint64_t vk_state_signature(struct aex_draw_params *p, VkPrimitiveTopology topo, int has_depth) {
  uint64_t s = 0xcbf29ce484222325ull;
#define MIX(v) do { s ^= (uint64_t) (v); s *= 0x100000001b3ull; } while (0)
  MIX((uint64_t) topo);
  MIX(has_depth);
  MIX(p->rgb_eq_);
  MIX(p->alpha_eq_);
  MIX(p->src_rgb_fn_);
  MIX(p->dst_rgb_fn_);
  MIX(p->src_alpha_fn_);
  MIX(p->dst_alpha_fn_);
  MIX(p->enable_zbuf_test_);
  MIX(p->enable_zbuf_write_);
  MIX(p->zbuf_func_);
  MIX(p->enable_red_);
  MIX(p->enable_green_);
  MIX(p->enable_blue_);
  MIX(p->enable_alpha_);
  MIX(p->permitted_orientations_);
  MIX(p->enable_stencil_test_);
  MIX(p->stencil_cw_mask_);
  MIX(p->stencil_cw_func_);
  MIX(p->stencil_cw_func_ref_);
  MIX(p->stencil_cw_func_mask_);
  MIX(p->stencil_cw_sfail_);
  MIX(p->stencil_cw_zfail_);
  MIX(p->stencil_cw_zpass_);
  MIX(p->stencil_ccw_mask_);
  MIX(p->stencil_ccw_func_);
  MIX(p->stencil_ccw_func_ref_);
  MIX(p->stencil_ccw_func_mask_);
  MIX(p->stencil_ccw_sfail_);
  MIX(p->stencil_ccw_zfail_);
  MIX(p->stencil_ccw_zpass_);
#undef MIX
  return s;
}

/* Return the declaration-order index of the attribute variable that owns GL
 * register `reg` (the Location the SPIR-V emitter assigns it), or -1. Mirrors
 * the D3D11 backend's attr_decl_order and the emitter's rule: attributes in
 * global declaration order, skipping builtins. */
static int attr_location(struct sl_shader *vs, int reg) {
  struct sl_variable *v;
  int loc = 0;
  if (!vs) return -1;
  v = vs->cu_.global_frame_.variables_;
  if (!v) return -1;
  do {
    struct sl_type *t = v->type_;
    int q = 0;
    while (t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
    if ((q & SL_TYPE_QUALIFIER_ATTRIBUTE) && v->name_ && v->reg_alloc_.kind_ != slrak_void) {
      int owned = 0;
      int nregs = 1;
      int i;
      switch (v->reg_alloc_.kind_) {
        case slrak_vec2: nregs = 2; break;
        case slrak_vec3: nregs = 3; break;
        case slrak_vec4: nregs = 4; break;
        case slrak_mat2: nregs = 4; break;
        case slrak_mat3: nregs = 9; break;
        case slrak_mat4: nregs = 16; break;
        default: nregs = 1; break;
      }
      if (nregs > 16) nregs = 16;
      for (i = 0; i < nregs; i++)
        if (v->reg_alloc_.v_.regs_[i] == reg) { owned = 1; break; }
      if (owned) return loc;
      loc++;
    }
    v = v->chain_;
  } while (v != vs->cu_.global_frame_.variables_);
  return -1;
}

/* Build (or fetch from cache) the pipeline for this program. The pipeline bakes
 * in the blend/depth/cull state and the vertex input layout, so it is keyed by
 * the shader pair plus a signature of the state that affects it. For the first
 * slice we key only by shader pair and rebuild state per draw via dynamic state
 * where possible; blend/depth are baked, so include them in the key. */
static struct aex_vulkan_pipeline *vk_get_pipeline(struct aex_vulkan_backend *b,
                                                   struct aex_draw_params *params,
                                                   VkPrimitiveTopology topo,
                                                   int has_depth) {
  struct sl_shader *vs_sh = params->vertex_shader_;
  struct sl_shader *fs_sh = params->fragment_shader_;
  struct aex_vulkan_pipeline *p;
  uint32_t *vs_words = NULL, *fs_words = NULL;
  size_t vs_n = 0, fs_n = 0;
  VkPipelineShaderStageCreateInfo stages[2];
  VkVertexInputBindingDescription bind;
  VkVertexInputAttributeDescription attrs[32];
  uint32_t num_attrs = 0;
  VkPipelineVertexInputStateCreateInfo vi;
  VkPipelineInputAssemblyStateCreateInfo ia;
  VkPipelineViewportStateCreateInfo vp;
  VkPipelineRasterizationStateCreateInfo rs;
  VkPipelineMultisampleStateCreateInfo ms;
  VkPipelineDepthStencilStateCreateInfo ds;
  VkPipelineColorBlendAttachmentState cba;
  VkPipelineColorBlendStateCreateInfo cb;
  VkDynamicState dyn[2];
  VkPipelineDynamicStateCreateInfo dynci;
  VkGraphicsPipelineCreateInfo gpci;
  VkPipelineLayoutCreateInfo lci;
  VkDescriptorSetLayoutBinding bindings[17];
  VkDescriptorSetLayoutCreateInfo dslci;
  size_t num_cols = params->pa_->num_cols_;
  size_t u;
  uint64_t state_sig = 0;
  int rc = -1;

  /* Cache key: shader pair + a signature of the baked pipeline state (blend,
   * depth, topology, depth-attachment shape). */
  {
    uint64_t sig = vk_state_signature(params, topo, has_depth);
    for (p = b->pipelines_; p; p = p->next_) {
      if (p->vs_sh_ == vs_sh && p->fs_sh_ == fs_sh && p->state_sig_ == sig) return p;
    }
    state_sig = sig;
  }

  if (aex_spirv_emit_shader(vs_sh, aex_spirv_stage_vertex, params->uniforms_, &vs_words, &vs_n)) goto done;
  if (aex_spirv_emit_shader(fs_sh, aex_spirv_stage_fragment, params->uniforms_, &fs_words, &fs_n)) goto done;

  p = (struct aex_vulkan_pipeline *) calloc(1, sizeof(*p));
  if (!p) goto done;
  p->vs_sh_ = vs_sh;
  p->fs_sh_ = fs_sh;
  p->state_sig_ = state_sig;
  p->vs_mod_ = vk_make_module(b, vs_words, vs_n);
  p->fs_mod_ = vk_make_module(b, fs_words, fs_n);
  if (!p->vs_mod_ || !p->fs_mod_) goto done;

  /* Descriptor set layout: binding 0 = uniform block (if any), then one combined
   * image sampler per sampler location. We build it once on the backend (dsl_),
   * not per pipeline, since the binding model is fixed. */
  if (!b->dsl_) {
    uint32_t nb = 0;
    size_t num_locations = 0;
    bindings[nb].binding = 0;
    bindings[nb].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[nb].descriptorCount = 1;
    bindings[nb].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[nb].pImmutableSamplers = NULL;
    nb++;
    if (params->uniforms_ && !sl_uniform_table_num_locations(params->uniforms_, &num_locations)) {
      size_t loc;
      for (loc = 0; loc < num_locations && nb < 17; loc++) {
        void *slab = NULL;
        sl_reg_alloc_kind_t kind = slrak_void;
        size_t name_length = 0;
        char namebuf[256];
        if (sl_uniform_get_location_info(params->uniforms_, loc, &slab, &kind,
                                         &name_length, namebuf, NULL, NULL)) continue;
        if (kind != slrak_sampler2D && kind != slrak_samplerCube) continue;
        bindings[nb].binding = 1 + (uint32_t) loc;
        bindings[nb].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[nb].descriptorCount = 1;
        bindings[nb].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT;
        bindings[nb].pImmutableSamplers = NULL;
        nb++;
      }
    }
    memset(&dslci, 0, sizeof(dslci));
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = nb;
    dslci.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(b->device_, &dslci, NULL, &b->dsl_) != VK_SUCCESS) goto done;
  }

  memset(&lci, 0, sizeof(lci));
  lci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  lci.setLayoutCount = 1;
  lci.pSetLayouts = &b->dsl_;
  if (vkCreatePipelineLayout(b->device_, &lci, NULL, &p->layout_) != VK_SUCCESS) goto done;

  memset(stages, 0, sizeof(stages));
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = p->vs_mod_;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = p->fs_mod_;
  stages[1].pName = "main";

  /* Vertex input: one binding, one attribute per run of columns that share an
   * attribute (a vec2 attribute is two consecutive columns). Location = the
   * attribute's declaration order, matching the SPIR-V emitter. */
  bind.binding = 0;
  bind.stride = (uint32_t) (num_cols * sizeof(float));
  bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
  u = 0;
  while (u < num_cols && num_attrs < 32) {
    struct primitive_assembly_column_descriptor *cd = params->pa_->column_descriptors_ + u;
    int attr_index = cd->attrib_index_;
    size_t run = 1;
    int loc;
    while (u + run < num_cols &&
           params->pa_->column_descriptors_[u + run].attrib_index_ == attr_index)
      run++;
    loc = attr_location(vs_sh, cd->register_);
    if (loc < 0) loc = 0;
    attrs[num_attrs].location = (uint32_t) loc;
    attrs[num_attrs].binding = 0;
    switch (run) {
      case 1: attrs[num_attrs].format = VK_FORMAT_R32_SFLOAT; break;
      case 2: attrs[num_attrs].format = VK_FORMAT_R32G32_SFLOAT; break;
      case 3: attrs[num_attrs].format = VK_FORMAT_R32G32B32_SFLOAT; break;
      default: attrs[num_attrs].format = VK_FORMAT_R32G32B32A32_SFLOAT; break;
    }
    attrs[num_attrs].offset = (uint32_t) (u * sizeof(float));
    num_attrs++;
    u += run;
  }
  memset(&vi, 0, sizeof(vi));
  vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  vi.vertexBindingDescriptionCount = 1;
  vi.pVertexBindingDescriptions = &bind;
  vi.vertexAttributeDescriptionCount = num_attrs;
  vi.pVertexAttributeDescriptions = attrs;

  memset(&ia, 0, sizeof(ia));
  ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ia.topology = topo;
  ia.primitiveRestartEnable = VK_FALSE;

  memset(&vp, 0, sizeof(vp));
  vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vp.viewportCount = 1;
  vp.scissorCount = 1;

  memset(&rs, 0, sizeof(rs));
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  /* Culling from the permitted orientations, mirroring the D3D11 backend. The
   * SPIR-V vertex emitter negates gl_Position.y (GL origin -> Vulkan), which
   * flips the screen-space winding, so the front face is the opposite of the
   * GL-facing the orientation bit names. */
  if (params->permitted_orientations_ == RASTERIZER_BOTH) {
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  } else if (params->permitted_orientations_ & RASTERIZER_CLOCKWISE) {
    /* Only clockwise (GL) front faces are visible. The y-flip reverses winding,
     * so clockwise-in-GL becomes clockwise-in-Vulkan's rasterizer view when the
     * Vulkan front face is CLOCKWISE. (Verified empirically against software.) */
    rs.cullMode = VK_CULL_MODE_BACK_BIT;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
  } else {
    rs.cullMode = VK_CULL_MODE_BACK_BIT;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  }
  rs.lineWidth = 1.0f;
  rs.depthClampEnable = VK_FALSE;
  rs.rasterizerDiscardEnable = VK_FALSE;

  memset(&ms, 0, sizeof(ms));
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

  memset(&ds, 0, sizeof(ds));
  ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  ds.depthTestEnable = has_depth && params->enable_zbuf_test_ ? VK_TRUE : VK_FALSE;
  ds.depthWriteEnable = has_depth && params->enable_zbuf_write_ ? VK_TRUE : VK_FALSE;
  ds.depthCompareOp = zbuf_func_vk(params->zbuf_func_);
  ds.depthBoundsTestEnable = VK_FALSE;
  ds.stencilTestEnable = (has_depth && params->enable_stencil_test_) ? VK_TRUE : VK_FALSE;
  ds.front.failOp = stencil_op_vk(params->stencil_cw_sfail_);
  ds.front.passOp = stencil_op_vk(params->stencil_cw_zpass_);
  ds.front.depthFailOp = stencil_op_vk(params->stencil_cw_zfail_);
  ds.front.compareOp = stencil_func_vk(params->stencil_cw_func_);
  ds.front.compareMask = params->stencil_cw_func_mask_ ? params->stencil_cw_func_mask_ : 0xFF;
  ds.front.writeMask = params->stencil_cw_mask_ ? params->stencil_cw_mask_ : 0xFF;
  ds.front.reference = params->stencil_cw_func_ref_;
  ds.back = ds.front;
  ds.back.failOp = stencil_op_vk(params->stencil_ccw_sfail_);
  ds.back.passOp = stencil_op_vk(params->stencil_ccw_zpass_);
  ds.back.depthFailOp = stencil_op_vk(params->stencil_ccw_zfail_);
  ds.back.compareOp = stencil_func_vk(params->stencil_ccw_func_);
  ds.back.compareMask = params->stencil_ccw_func_mask_ ? params->stencil_ccw_func_mask_ : 0xFF;
  ds.back.writeMask = params->stencil_ccw_mask_ ? params->stencil_ccw_mask_ : 0xFF;
  ds.back.reference = params->stencil_ccw_func_ref_;

  memset(&cba, 0, sizeof(cba));
  cba.blendEnable = (params->rgb_eq_ != BEQ_FUNC_ADD ||
                     params->src_rgb_fn_ != BF_ONE || params->dst_rgb_fn_ != BF_ZERO) ? VK_TRUE : VK_FALSE;
  cba.srcColorBlendFactor = blend_func_vk(params->src_rgb_fn_);
  cba.dstColorBlendFactor = blend_func_vk(params->dst_rgb_fn_);
  cba.colorBlendOp = blend_eq_vk(params->rgb_eq_);
  cba.srcAlphaBlendFactor = blend_func_vk(params->src_alpha_fn_);
  cba.dstAlphaBlendFactor = blend_func_vk(params->dst_alpha_fn_);
  cba.alphaBlendOp = blend_eq_vk(params->alpha_eq_);
  cba.colorWriteMask = (params->enable_red_ ? VK_COLOR_COMPONENT_R_BIT : 0) |
                       (params->enable_green_ ? VK_COLOR_COMPONENT_G_BIT : 0) |
                       (params->enable_blue_ ? VK_COLOR_COMPONENT_B_BIT : 0) |
                       (params->enable_alpha_ ? VK_COLOR_COMPONENT_A_BIT : 0);
  memset(&cb, 0, sizeof(cb));
  cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cb.attachmentCount = 1;
  cb.pAttachments = &cba;

  dyn[0] = VK_DYNAMIC_STATE_VIEWPORT;
  dyn[1] = VK_DYNAMIC_STATE_SCISSOR;
  memset(&dynci, 0, sizeof(dynci));
  dynci.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynci.dynamicStateCount = 2;
  dynci.pDynamicStates = dyn;

  memset(&gpci, 0, sizeof(gpci));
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
  gpci.pDynamicState = &dynci;
  gpci.layout = p->layout_;
  gpci.renderPass = b->target_.rp_;
  gpci.subpass = 0;
  if (vkCreateGraphicsPipelines(b->device_, VK_NULL_HANDLE, 1, &gpci, NULL, &p->pipe_) != VK_SUCCESS)
    goto done;

  p->next_ = b->pipelines_;
  b->pipelines_ = p;
  rc = 0;

done:
  free(vs_words);
  free(fs_words);
  if (rc) {
    if (p) {
      if (p->pipe_) vkDestroyPipeline(b->device_, p->pipe_, NULL);
      if (p->layout_) vkDestroyPipelineLayout(b->device_, p->layout_, NULL);
      if (p->vs_mod_) vkDestroyShaderModule(b->device_, p->vs_mod_, NULL);
      if (p->fs_mod_) vkDestroyShaderModule(b->device_, p->fs_mod_, NULL);
      free(p);
    }
    return NULL;
  }
  return p;
}

/* Create a device-local vertex buffer, upload data, return buffer + memory. */
static int vk_upload_buffer(struct aex_vulkan_backend *b, VkBufferUsageFlags usage,
                            const void *data, size_t bytes,
                            VkBuffer *pbuf, VkDeviceMemory *pmem) {
  VkBufferCreateInfo bci;
  VkMemoryRequirements mr;
  VkMemoryAllocateInfo mai;
  void *mapped = NULL;
  memset(&bci, 0, sizeof(bci));
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = bytes;
  bci.usage = usage;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(b->device_, &bci, NULL, pbuf) != VK_SUCCESS) return -1;
  vkGetBufferMemoryRequirements(b->device_, *pbuf, &mr);
  memset(&mai, 0, sizeof(mai));
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = mr.size;
  if (vk_find_memory_type(b->physical_, mr.memoryTypeBits,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          &mai.memoryTypeIndex)) return -1;
  if (vkAllocateMemory(b->device_, &mai, NULL, pmem) != VK_SUCCESS) return -1;
  if (vkBindBufferMemory(b->device_, *pbuf, *pmem, 0) != VK_SUCCESS) return -1;
  if (vkMapMemory(b->device_, *pmem, 0, bytes, 0, &mapped) != VK_SUCCESS) return -1;
  memcpy(mapped, data, bytes);
  vkUnmapMemory(b->device_, *pmem);
  return 0;
}

/* Update a persistent host-visible buffer: (re)allocate only when the data
 * outgrows the current capacity, otherwise map and overwrite in place. Returns
 * 0 on success. *pcap_ updated to the new capacity. */
static int vk_update_persistent(struct aex_vulkan_backend *b, VkBufferUsageFlags usage,
                                const void *data, size_t bytes,
                                VkBuffer *pbuf, VkDeviceMemory *pmem, size_t *pcap) {
  if (bytes > *pcap) {
    size_t cap = bytes < 4096 ? 4096 : bytes;
    VkBufferCreateInfo bci;
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo mai;
    if (*pbuf) { vkDestroyBuffer(b->device_, *pbuf, NULL); *pbuf = VK_NULL_HANDLE; }
    if (*pmem) { vkFreeMemory(b->device_, *pmem, NULL); *pmem = VK_NULL_HANDLE; }
    memset(&bci, 0, sizeof(bci));
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = cap;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(b->device_, &bci, NULL, pbuf) != VK_SUCCESS) return -1;
    vkGetBufferMemoryRequirements(b->device_, *pbuf, &mr);
    memset(&mai, 0, sizeof(mai));
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    if (vk_find_memory_type(b->physical_, mr.memoryTypeBits,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &mai.memoryTypeIndex)) return -1;
    if (vkAllocateMemory(b->device_, &mai, NULL, pmem) != VK_SUCCESS) return -1;
    if (vkBindBufferMemory(b->device_, *pbuf, *pmem, 0) != VK_SUCCESS) return -1;
    *pcap = cap;
  }
  {
    void *mapped = NULL;
    if (vkMapMemory(b->device_, *pmem, 0, bytes, 0, &mapped) != VK_SUCCESS) return -1;
    memcpy(mapped, data, bytes);
    vkUnmapMemory(b->device_, *pmem);
  }
  return 0;
}

/* Ensure a persistent host-visible buffer has at least `needed` bytes, copying
 * existing contents to the new allocation when it must grow. Returns 0 on
 * success. */
static int vk_reserve(struct aex_vulkan_backend *b, VkBufferUsageFlags usage, size_t needed,
                      VkBuffer *pbuf, VkDeviceMemory *pmem, size_t *pcap) {
  if (needed <= *pcap) return 0;
  {
    size_t cap = needed < 65536 ? 65536 : needed * 2;
    VkBufferCreateInfo bci;
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo mai;
    VkBuffer nbuf = VK_NULL_HANDLE;
    VkDeviceMemory nmem = VK_NULL_HANDLE;
    void *nmapped = NULL, *omapped = NULL;
    memset(&bci, 0, sizeof(bci));
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = cap;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(b->device_, &bci, NULL, &nbuf) != VK_SUCCESS) return -1;
    vkGetBufferMemoryRequirements(b->device_, nbuf, &mr);
    memset(&mai, 0, sizeof(mai));
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    if (vk_find_memory_type(b->physical_, mr.memoryTypeBits,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &mai.memoryTypeIndex)) { vkDestroyBuffer(b->device_, nbuf, NULL); return -1; }
    if (vkAllocateMemory(b->device_, &mai, NULL, &nmem) != VK_SUCCESS) {
      vkDestroyBuffer(b->device_, nbuf, NULL); return -1;
    }
    if (vkBindBufferMemory(b->device_, nbuf, nmem, 0) != VK_SUCCESS) {
      vkFreeMemory(b->device_, nmem, NULL); vkDestroyBuffer(b->device_, nbuf, NULL); return -1;
    }
    if (*pbuf && *pmem && *pcap) {
      if (vkMapMemory(b->device_, nmem, 0, *pcap, 0, &nmapped) == VK_SUCCESS &&
          vkMapMemory(b->device_, *pmem, 0, *pcap, 0, &omapped) == VK_SUCCESS) {
        memcpy(nmapped, omapped, *pcap);
        vkUnmapMemory(b->device_, *pmem);
        vkUnmapMemory(b->device_, nmem);
      }
    }
    if (*pbuf) vkDestroyBuffer(b->device_, *pbuf, NULL);
    if (*pmem) vkFreeMemory(b->device_, *pmem, NULL);
    *pbuf = nbuf; *pmem = nmem; *pcap = cap;
  }
  return 0;
}

/* Map a persistent buffer and copy `bytes` from `data` at byte offset `off`. */
static int vk_write_at(struct aex_vulkan_backend *b, VkDeviceMemory mem, size_t off,
                       const void *data, size_t bytes) {
  void *mapped = NULL;
  if (vkMapMemory(b->device_, mem, off, bytes, 0, &mapped) != VK_SUCCESS) return -1;
  memcpy(mapped, data, bytes);
  vkUnmapMemory(b->device_, mem);
  return 0;
}

/* Convert one mipmap level to tightly-packed RGBA8 (bottom-up -> top-down). */
static uint8_t *vk_convert_level_rgba(struct sampler_2d_map *m, int *psrc_bpp) {
  int src_bpp, x, y;
  uint8_t *rgba;
  switch (m->components_) {
    case s2d_rgba: src_bpp = 4; break;
    case s2d_rgb: src_bpp = 3; break;
    case s2d_luminance_alpha: src_bpp = 2; break;
    case s2d_luminance: src_bpp = 1; break;
    case s2d_alpha: src_bpp = 1; break;
    default: return NULL;
  }
  *psrc_bpp = src_bpp;
  rgba = (uint8_t *) malloc((size_t) m->width_ * m->height_ * 4);
  if (!rgba) return NULL;
  for (y = 0; y < m->height_; y++) {
    const uint8_t *src = (const uint8_t *) m->bitmap_ +
                         (size_t) (m->height_ - 1 - y) * m->num_bytes_per_bitmap_row_;
    uint8_t *dst = rgba + (size_t) y * m->width_ * 4;
    for (x = 0; x < m->width_; x++) {
      const uint8_t *p = src + (size_t) x * src_bpp;
      uint8_t *o = dst + (size_t) x * 4;
      switch (m->components_) {
        case s2d_rgba: o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3]; break;
        case s2d_rgb: o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = 255; break;
        case s2d_luminance_alpha: o[0] = o[1] = o[2] = p[0]; o[3] = p[1]; break;
        case s2d_luminance: o[0] = o[1] = o[2] = p[0]; o[3] = 255; break;
        case s2d_alpha: o[0] = o[1] = o[2] = 0; o[3] = p[0]; break;
        default: break;
      }
    }
  }
  return rgba;
}

/* Upload a sampler_2d to a VkImage + view, including every mipmap level the
 * sampler holds, so mipmapped min filters sample real data. Returns 0 on
 * success. */
static int vk_upload_sampler(struct aex_vulkan_backend *b, struct sampler_2d *s2d,
                             VkImage *pimg, VkDeviceMemory *pmem, VkImageView *pview) {
  struct sampler_2d_map *m;
  unsigned int num_levels;
  unsigned int level;
  int rc = -1;

  if (!s2d || !s2d->num_maps_ || !s2d->mipmaps_ || !s2d->mipmaps_[0].bitmap_) return -1;
  m = &s2d->mipmaps_[0];
  if (m->width_ <= 0 || m->height_ <= 0) return -1;
  num_levels = (unsigned int) s2d->num_maps_;

  if (vk_create_image(b, (unsigned int) m->width_, (unsigned int) m->height_, num_levels,
                      VK_FORMAT_R8G8B8A8_UNORM,
                      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      pimg, pmem, pview)) return -1;

  for (level = 0; level < num_levels; level++) {
    struct sampler_2d_map *lm = &s2d->mipmaps_[level];
    VkBuffer stage = VK_NULL_HANDLE;
    VkDeviceMemory stage_mem = VK_NULL_HANDLE;
    struct vk_cmd cmd;
    uint8_t *rgba;
    int src_bpp;
    if (!lm->bitmap_ || lm->width_ <= 0 || lm->height_ <= 0) { level = num_levels; rc = 0; goto done; }
    rgba = vk_convert_level_rgba(lm, &src_bpp);
    if (!rgba) goto done;
    if (vk_upload_buffer(b, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, rgba,
                         (size_t) lm->width_ * lm->height_ * 4, &stage, &stage_mem)) {
      free(rgba);
      goto done;
    }
    free(rgba);
    if (vk_begin_one_shot(b, &cmd)) {
      vkFreeMemory(b->device_, stage_mem, NULL);
      vkDestroyBuffer(b->device_, stage, NULL);
      goto done;
    }
    {
      VkBufferImageCopy region;
      VkImageLayout from = (level == 0) ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      vk_image_barrier(cmd.buf_, *pimg, from, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       0, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
      memset(&region, 0, sizeof(region));
      region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      region.imageSubresource.mipLevel = level;
      region.imageSubresource.layerCount = 1;
      region.imageExtent.width = (uint32_t) lm->width_;
      region.imageExtent.height = (uint32_t) lm->height_;
      region.imageExtent.depth = 1;
      vkCmdCopyBufferToImage(cmd.buf_, stage, *pimg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
      vk_image_barrier(cmd.buf_, *pimg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
      if (vk_end_submit(b, &cmd)) {
        vkFreeMemory(b->device_, stage_mem, NULL);
        vkDestroyBuffer(b->device_, stage, NULL);
        goto done;
      }
    }
    vkFreeMemory(b->device_, stage_mem, NULL);
    vkDestroyBuffer(b->device_, stage, NULL);
  }
  rc = 0;

done:
  return rc;
}

/* Return a cached image/view for a sampler, uploading it only when the sampler
 * or its level-0 bitmap changed. Returns 0 on success. */
static int vk_get_sampler(struct aex_vulkan_backend *b, struct sampler_2d *s2d,
                          VkImageView *pview) {
  struct aex_vk_sampler_cache *e;
  void *bitmap0;
  int w, h, nm;
  if (!s2d || !s2d->num_maps_ || !s2d->mipmaps_ || !s2d->mipmaps_[0].bitmap_) return -1;
  bitmap0 = s2d->mipmaps_[0].bitmap_;
  w = s2d->mipmaps_[0].width_;
  h = s2d->mipmaps_[0].height_;
  nm = s2d->num_maps_;
  for (e = b->sampler_cache_; e; e = e->next_) {
    if (e->s2d_ == s2d && e->bitmap0_ == bitmap0 && e->width_ == w &&
        e->height_ == h && e->num_maps_ == nm) {
      *pview = e->view_;
      return 0;
    }
  }
  /* (Re)upload. Free an existing entry for this sampler first. */
  for (e = b->sampler_cache_; e; e = e->next_) {
    if (e->s2d_ == s2d) {
      if (e->view_) vkDestroyImageView(b->device_, e->view_, NULL);
      if (e->img_) vkDestroyImage(b->device_, e->img_, NULL);
      if (e->mem_) vkFreeMemory(b->device_, e->mem_, NULL);
      e->view_ = VK_NULL_HANDLE; e->img_ = VK_NULL_HANDLE; e->mem_ = VK_NULL_HANDLE;
      e->bitmap0_ = bitmap0; e->width_ = w; e->height_ = h; e->num_maps_ = nm;
      if (vk_upload_sampler(b, s2d, &e->img_, &e->mem_, &e->view_)) return -1;
      *pview = e->view_;
      return 0;
    }
  }
  e = (struct aex_vk_sampler_cache *) calloc(1, sizeof(*e));
  if (!e) return -1;
  e->s2d_ = s2d; e->bitmap0_ = bitmap0; e->width_ = w; e->height_ = h; e->num_maps_ = nm;
  if (vk_upload_sampler(b, s2d, &e->img_, &e->mem_, &e->view_)) { free(e); return -1; }
  e->next_ = b->sampler_cache_;
  b->sampler_cache_ = e;
  *pview = e->view_;
  return 0;
}

/* Open a new batch: reset the descriptor pool, reset the frame buffer used
 * offsets, begin the command buffer, seed the color target from the CPU
 * framebuffer if it is stale (copy buffer->image before the render pass), and
 * begin the render pass. Records into b->cmd_. Returns 0 on success. */
static int vk_frame_begin(struct aex_vulkan_backend *b, struct aex_draw_params *params,
                          unsigned int width, unsigned int height, int has_depth,
                          int can_skip_seed) {
  VkCommandBufferBeginInfo bi;
  VkRenderPassBeginInfo rbi;
  VkClearValue clears[2];

  vkResetDescriptorPool(b->device_, b->dpool_, 0);
  b->frame_set_count_ = 0;
  b->frame_vused_ = 0;
  b->frame_uused_ = 0;
  b->frame_width_ = width;
  b->frame_height_ = height;
  b->frame_depth_ = has_depth;

  if (!b->cmd_pool_) {
    VkCommandPoolCreateInfo pci;
    VkCommandBufferAllocateInfo ai;
    memset(&pci, 0, sizeof(pci));
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = b->queue_family_;
    if (vkCreateCommandPool(b->device_, &pci, NULL, &b->cmd_pool_) != VK_SUCCESS) return -1;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = b->cmd_pool_;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(b->device_, &ai, &b->cmd_) != VK_SUCCESS) return -1;
  }
  if (vkResetCommandBuffer(b->cmd_, 0) != VK_SUCCESS) return -1;
  memset(&bi, 0, sizeof(bi));
  bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (vkBeginCommandBuffer(b->cmd_, &bi) != VK_SUCCESS) return -1;

  if (!can_skip_seed) {
    /* Seed color: copy the CPU framebuffer into the color image. */
    size_t row_bytes = (size_t) width * 4;
    uint8_t *seed = (uint8_t *) malloc(row_bytes * height);
    VkBuffer stage = VK_NULL_HANDLE;
    VkDeviceMemory stage_mem = VK_NULL_HANDLE;
    VkBufferImageCopy region;
    if (!seed) return -1;
    {
      unsigned int y;
      for (y = 0; y < height; y++)
        memcpy(seed + (size_t) y * row_bytes,
               params->rgba_ + (size_t) y * params->rgba_stride_, row_bytes);
    }
    if (vk_upload_buffer(b, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, seed, row_bytes * height,
                         &stage, &stage_mem)) { free(seed); return -1; }
    free(seed);
    vk_image_barrier(b->cmd_, b->target_.color_, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    memset(&region, 0, sizeof(region));
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = width;
    region.imageExtent.height = height;
    region.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(b->cmd_, stage, b->target_.color_,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    vk_image_barrier(b->cmd_, b->target_.color_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    b->color_in_attachment_ = 1;
    /* The staging buffer must live until the submit; keep it on the backend. */
    /* Free it now is unsafe; defer: since seed only happens at batch start and
     * we submit at flush, record it for deferred free at flush. Simplest: wait
     * idle after seeding is NOT needed because we submit at flush; but freeing
     * now would be premature. Instead store it to free after the flush submit. */
    b->seed_stage_ = stage;
    b->seed_stage_mem_ = stage_mem;
    if (has_depth) {
      VkClearValue dc;
      VkImageSubresourceRange rng;
      dc.depthStencil.depth = 1.0f;
      dc.depthStencil.stencil = 0;
      memset(&rng, 0, sizeof(rng));
      rng.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
      rng.levelCount = 1;
      rng.layerCount = 1;
      vk_image_barrier(b->cmd_, b->target_.depth_, VK_IMAGE_LAYOUT_UNDEFINED,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
      vkCmdClearDepthStencilImage(b->cmd_, b->target_.depth_,
                                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &rng);
      vk_image_barrier(b->cmd_, b->target_.depth_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                       VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
    }
  } else {
    /* No seed: transition color from wherever it is to COLOR_ATTACHMENT. */
    VkImageLayout from = b->color_in_attachment_ ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                                 : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    if (b->color_in_attachment_) {
      vk_image_barrier(b->cmd_, b->target_.color_, from, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       0, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    } else {
      vk_image_barrier(b->cmd_, b->target_.color_, from, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    }
    b->color_in_attachment_ = 1;
  }

  memset(clears, 0, sizeof(clears));
  memset(&rbi, 0, sizeof(rbi));
  rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  rbi.renderPass = b->target_.rp_;
  rbi.framebuffer = b->target_.fb_;
  rbi.renderArea.extent.width = width;
  rbi.renderArea.extent.height = height;
  rbi.clearValueCount = has_depth ? 2 : 1;
  rbi.pClearValues = clears;
  vkCmdBeginRenderPass(b->cmd_, &rbi, VK_SUBPASS_CONTENTS_INLINE);
  b->frame_open_ = 1;
  return 0;
}

/* End the render pass, transition color to TRANSFER_SRC, end and submit the
 * command buffer once, and wait for it. Frees the deferred seed staging buffer.
 * Leaves the target holding the batch result. Returns 0 on success. */
static int vk_frame_submit(struct aex_vulkan_backend *b) {
  VkSubmitInfo si;
  if (!b->frame_open_) return 0;
  vkCmdEndRenderPass(b->cmd_);
  vk_image_barrier(b->cmd_, b->target_.color_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  b->color_in_attachment_ = 0;
  if (vkEndCommandBuffer(b->cmd_) != VK_SUCCESS) { b->frame_open_ = 0; return -1; }
  memset(&si, 0, sizeof(si));
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &b->cmd_;
  if (vkQueueSubmit(b->queue_, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) { b->frame_open_ = 0; return -1; }
  if (vkQueueWaitIdle(b->queue_) != VK_SUCCESS) { b->frame_open_ = 0; return -1; }
  b->frame_open_ = 0;
  if (b->seed_stage_mem_) { vkFreeMemory(b->device_, b->seed_stage_mem_, NULL); b->seed_stage_mem_ = VK_NULL_HANDLE; }
  if (b->seed_stage_) { vkDestroyBuffer(b->device_, b->seed_stage_, NULL); b->seed_stage_ = VK_NULL_HANDLE; }
  return 0;
}

/* The general draw path. Renders one draw into params->rgba_ through Vulkan and
 * defers the readback to flush_. Returns 1 if it drew, 0 to decline (software
 * renders). */
static int vk_draw(struct aex_backend *backend, struct aex_draw_params *params) {
  struct aex_vulkan_backend *b = vk_data(backend);
  struct sl_shader *vs_sh, *fs_sh;
  struct primitive_assembly *pa;
  struct attrib_set *as;
  struct aex_vulkan_pipeline *pipe;
  VkPrimitiveTopology topo;
  uint8_t *cb_data = NULL;
  size_t cb_bytes = 0;
  float *verts = NULL;
  const uint32_t *indices32 = NULL;
  uint32_t *own_indices = NULL;
  size_t num_vertices, num_cols, stride, u;
  unsigned int width, height;
  int has_depth;
  VkBuffer vbuf = VK_NULL_HANDLE, ubuf = VK_NULL_HANDLE;
  VkDeviceSize vertex_offset_ = 0, ubo_offset_ = 0, ubo_range_ = 0;
  VkDescriptorBufferInfo ubo_info;
  VkDescriptorImageInfo img_infos[16];
  VkWriteDescriptorSet writes[17];
  uint32_t num_writes = 0;
  int num_samplers = 0;
  VkImageView samp_views[16];
  int rc = 0;

  if (!b) return 0;
  memset(samp_views, 0, sizeof(samp_views));
  vs_sh = params->vertex_shader_;
  fs_sh = params->fragment_shader_;
  pa = params->pa_;
  as = params->as_;

  if (!vs_sh || !fs_sh || !pa || !as) return 0;
  if (!mode_to_topology(params->mode_, &topo)) return 0;
  if (!params->rgba_) return 0;
  num_cols = pa->num_cols_;
  num_vertices = params->num_elements_;
  if (!num_cols || !num_vertices) return 0;

  width = params->screen_width_;
  height = params->screen_height_;
  if (!width || !height) return 0;
  has_depth = (params->zbuf_ != NULL) || params->enable_zbuf_test_;

  /* Index buffer, expanded to uint32. Triangle-fan and line-loop have no Vulkan
   * topology, so expand them here into a triangle-list / line-list index
   * sequence (the same element order the software rasterizer walks). */
  {
    uint32_t *src32 = NULL;
    size_t i;
    if (params->indices_) {
      src32 = (uint32_t *) malloc(num_vertices * sizeof(uint32_t));
      if (!src32) return 0;
      switch (params->index_type_) {
        case PAIT_UNSIGNED_BYTE: {
          const uint8_t *src = (const uint8_t *) params->indices_;
          for (i = 0; i < num_vertices; i++) src32[i] = src[i];
          break;
        }
        case PAIT_UNSIGNED_SHORT: {
          const uint16_t *src = (const uint16_t *) params->indices_;
          for (i = 0; i < num_vertices; i++) src32[i] = src[i];
          break;
        }
        case PAIT_UNSIGNED_INT:
          memcpy(src32, params->indices_, num_vertices * sizeof(uint32_t));
          break;
        default:
          free(src32);
          return 0;
      }
    }
    if (params->mode_ == PAM_TRIANGLE_FAN && num_vertices >= 3) {
      size_t ntri = (num_vertices - 2) * 3;
      own_indices = (uint32_t *) malloc(ntri * sizeof(uint32_t));
      if (!own_indices) { free(src32); return 0; }
      for (i = 0; i < num_vertices - 2; i++) {
        uint32_t v0 = src32 ? src32[0] : 0;
        uint32_t v1 = src32 ? src32[i + 1] : (uint32_t) (i + 1);
        uint32_t v2 = src32 ? src32[i + 2] : (uint32_t) (i + 2);
        own_indices[i * 3 + 0] = v0;
        own_indices[i * 3 + 1] = v1;
        own_indices[i * 3 + 2] = v2;
      }
      free(src32);
      indices32 = own_indices;
      num_vertices = ntri;
      topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    } else if (params->mode_ == PAM_LINE_LOOP && num_vertices >= 2) {
      size_t nline = num_vertices * 2; /* each segment + closing segment */
      own_indices = (uint32_t *) malloc(nline * sizeof(uint32_t));
      if (!own_indices) { free(src32); return 0; }
      for (i = 0; i < num_vertices; i++) {
        uint32_t a = src32 ? src32[i] : (uint32_t) i;
        uint32_t b = src32 ? src32[(i + 1) % num_vertices] : (uint32_t) ((i + 1) % num_vertices);
        own_indices[i * 2 + 0] = a;
        own_indices[i * 2 + 1] = b;
      }
      free(src32);
      indices32 = own_indices;
      num_vertices = nline;
      topo = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    } else {
      own_indices = src32; /* straight list / strip: use as-is */
      indices32 = own_indices;
      if (!mode_to_topology(params->mode_, &topo)) { free(own_indices); own_indices = NULL; return 0; }
    }
  }

  /* Pack vertices exactly as the software path does. */
  stride = num_cols * sizeof(float);
  verts = (float *) malloc(num_vertices * stride);
  if (!verts) goto done;
  for (u = 0; u < num_vertices; u++) {
    size_t c;
    for (c = 0; c < num_cols; c++) {
      struct primitive_assembly_column_descriptor *cd = pa->column_descriptors_ + c;
      float val;
      if (cd->attrib_index_ >= 0 && (size_t) cd->attrib_index_ < as->num_attribs_) {
        val = aex_attrib_fetch_component(as->attribs_ + cd->attrib_index_,
                                         cd->attrib_element_index_, u, indices32);
      } else {
        val = 0.0f;
      }
      verts[u * num_cols + c] = val;
    }
  }

  /* Uniform block. */
  cb_data = aex_pack_uniform_block(params->uniforms_, &cb_bytes);

  /* Decide whether this draw can join the open batch, or needs a fresh one.
   * A new batch is required when none is open, the target shape changed, or the
   * target must be re-seeded (first draw / after a clear / size change / a
   * software draw). Re-seeding also means the previous batch must be submitted
   * first so its pixels are on the image before we overwrite it. */
  {
    int can_skip_seed = b->target_valid_ && b->rb_rgba_ == params->rgba_ &&
                        b->rb_width_ == width && b->rb_height_ == height &&
                        b->target_gen_ == params->framebuffer_generation_;
    int need_new = !b->frame_open_ || b->frame_width_ != width ||
                   b->frame_height_ != height || b->frame_depth_ != has_depth ||
                   !can_skip_seed || b->frame_set_count_ >= 8000;
    if (need_new) {
      /* Any open batch (with old data) must be submitted before we reseed or
       * recreate the target. */
      if (b->frame_open_) {
        if (vk_frame_submit(b)) goto done;
        b->target_valid_ = 1;
        b->dirty_ = 1;
      }
      if (vk_ensure_target(b, width, height, has_depth)) goto done;
      /* Also flush if a prior submitted batch left pixels not yet read back and
       * we are about to reseed from CPU data that already reflect them. */
      if (vk_frame_begin(b, params, width, height, has_depth, can_skip_seed)) goto done;
    }
  }

  pipe = vk_get_pipeline(b, params, topo, has_depth);
  if (!pipe) goto done;

  /* Append this draw's vertex data to the frame vertex buffer at an aligned
   * offset. */
  {
    size_t voff = (b->frame_vused_ + 15) & ~(size_t) 15;
    size_t vbytes = num_vertices * stride;
    if (vk_reserve(b, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, voff + vbytes,
                   &b->pv_buf_, &b->pv_mem_, &b->pv_cap_)) goto done;
    if (vk_write_at(b, b->pv_mem_, voff, verts, vbytes)) goto done;
    b->frame_vused_ = voff + vbytes;
    vbuf = b->pv_buf_;
    vertex_offset_ = voff;
  }

  /* Append uniform data at a 256-byte aligned offset. */
  {
    size_t uoff = (b->frame_uused_ + 255) & ~(size_t) 255;
    size_t ubytes = cb_bytes ? cb_bytes : 16;
    if (vk_reserve(b, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, uoff + ubytes,
                   &b->pu_buf_, &b->pu_mem_, &b->pu_cap_)) goto done;
    if (cb_data && cb_bytes) {
      if (vk_write_at(b, b->pu_mem_, uoff, cb_data, cb_bytes)) goto done;
    }
    b->frame_uused_ = uoff + ubytes;
    ubuf = b->pu_buf_;
    ubo_offset_ = uoff;
    ubo_range_ = cb_bytes ? cb_bytes : 16;
  }

  /* Descriptor set for this draw. */
  {
    VkDescriptorSetAllocateInfo ai;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = b->dpool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &b->dsl_;
    if (vkAllocateDescriptorSets(b->device_, &ai, &b->dset_) != VK_SUCCESS) goto done;
    b->frame_set_count_++;
  }
  memset(&ubo_info, 0, sizeof(ubo_info));
  ubo_info.buffer = ubuf;
  ubo_info.offset = ubo_offset_;
  ubo_info.range = ubo_range_;
  memset(writes, 0, sizeof(writes));
  writes[num_writes].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[num_writes].dstSet = b->dset_;
  writes[num_writes].dstBinding = 0;
  writes[num_writes].descriptorCount = 1;
  writes[num_writes].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  writes[num_writes].pBufferInfo = &ubo_info;
  num_writes++;

  if (params->uniforms_ && params->sampler_2d_units_) {
    size_t num_locations = 0;
    size_t loc;
    if (sl_uniform_table_num_locations(params->uniforms_, &num_locations)) goto done;
    for (loc = 0; loc < num_locations && num_samplers < 16; loc++) {
      void *slab = NULL;
      sl_reg_alloc_kind_t kind = slrak_void;
      size_t name_length = 0;
      char namebuf[256];
      uint32_t unit;
      struct sampler_2d *s2d;
      if (sl_uniform_get_location_info(params->uniforms_, loc, &slab, &kind,
                                       &name_length, namebuf, NULL, NULL)) goto done;
      if (kind != slrak_sampler2D) continue;
      if (!slab) goto done;
      unit = *(uint32_t *) slab;
      if (unit >= params->num_sampler_2d_units_) goto done;
      s2d = (struct sampler_2d *) params->sampler_2d_units_[unit];
      if (vk_get_sampler(b, s2d, &samp_views[num_samplers])) goto done;
      memset(&img_infos[num_samplers], 0, sizeof(img_infos[num_samplers]));
      img_infos[num_samplers].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      img_infos[num_samplers].imageView = samp_views[num_samplers];
      img_infos[num_samplers].sampler = (s2d->mag_filter_ == s2d_linear)
                                          ? b->sampler_linear_ : b->sampler_nearest_;
      writes[num_writes].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      writes[num_writes].dstSet = b->dset_;
      writes[num_writes].dstBinding = 1 + (uint32_t) loc;
      writes[num_writes].descriptorCount = 1;
      writes[num_writes].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      writes[num_writes].pImageInfo = &img_infos[num_samplers];
      num_writes++;
      num_samplers++;
    }
  }
  vkUpdateDescriptorSets(b->device_, num_writes, writes, 0, NULL);

  /* Record the draw into the open frame command buffer. */
  {
    VkViewport viewport;
    VkRect2D scissor;
    viewport.x = (float) params->vp_x_;
    viewport.y = (float) ((int) height - params->vp_y_ - (int) params->vp_height_);
    viewport.width = (float) params->vp_width_;
    viewport.height = (float) params->vp_height_;
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(b->cmd_, 0, 1, &viewport);
    {
      int top = (int) height - (params->scissor_bottom_counted_from_bottom_ + params->scissor_height_);
      int left = params->scissor_left_;
      int right = left + params->scissor_width_;
      int bottom = top + params->scissor_height_;
      if (left < 0) left = 0;
      if (top < 0) top = 0;
      if (right > (int) width) right = (int) width;
      if (bottom > (int) height) bottom = (int) height;
      if (right < left) right = left;
      if (bottom < top) bottom = top;
      scissor.offset.x = left;
      scissor.offset.y = top;
      scissor.extent.width = (uint32_t) (right - left);
      scissor.extent.height = (uint32_t) (bottom - top);
    }
    vkCmdSetScissor(b->cmd_, 0, 1, &scissor);

    vkCmdBindPipeline(b->cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe->pipe_);
    vkCmdBindDescriptorSets(b->cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe->layout_,
                            0, 1, &b->dset_, 0, NULL);
    {
      VkDeviceSize off = vertex_offset_;
      vkCmdBindVertexBuffers(b->cmd_, 0, 1, &vbuf, &off);
    }
    vkCmdDraw(b->cmd_, (uint32_t) num_vertices, 1, 0, 0);
  }

  /* Defer the readback: the target now holds the result. */
  b->target_valid_ = 1;
  b->target_gen_ = params->framebuffer_generation_;
  b->dirty_ = 1;
  b->rb_rgba_ = params->rgba_;
  b->rb_rgba_stride_ = params->rgba_stride_;
  b->rb_width_ = width;
  b->rb_height_ = height;
  rc = 1;

done:
  /* cmd_ and the frame buffers are persistent; per-draw data lives in the frame
   * buffers at the recorded offsets and is submitted at flush. Sampler images
   * are owned by the sampler cache. Only the CPU-side temporaries are freed. */
  free(verts);
  free(own_indices);
  free(cb_data);
  return rc;
}

/* Copy the resident target back into the CPU framebuffer recorded by the last
 * draw. No-op when nothing has been drawn since the last flush. */
static int vk_flush(struct aex_backend *backend) {
  struct aex_vulkan_backend *b = vk_data(backend);
  unsigned int width = b->rb_width_, height = b->rb_height_;
  VkBuffer stage = VK_NULL_HANDLE;
  VkDeviceMemory stage_mem = VK_NULL_HANDLE;
  struct vk_cmd cmd;
  VkBufferImageCopy region;
  void *mapped = NULL;
  int rc = 1;

  /* Submit any batch that is still open before reading back. */
  if (b->frame_open_) {
    if (vk_frame_submit(b)) return 0;
  }

  if (!b->dirty_) return 1;
  if (!width || !height || !b->target_.color_) { b->dirty_ = 0; return 1; }

  if (vk_upload_buffer(b, VK_BUFFER_USAGE_TRANSFER_DST_BIT, NULL, 0, &stage, &stage_mem)) {
    /* vk_upload_buffer with 0 bytes is invalid; create a plain host buffer. */
    VkBufferCreateInfo bci;
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo mai;
    memset(&bci, 0, sizeof(bci));
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = (VkDeviceSize) width * height * 4;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (vkCreateBuffer(b->device_, &bci, NULL, &stage) != VK_SUCCESS) return 0;
    vkGetBufferMemoryRequirements(b->device_, stage, &mr);
    memset(&mai, 0, sizeof(mai));
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    if (vk_find_memory_type(b->physical_, mr.memoryTypeBits,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &mai.memoryTypeIndex)) return 0;
    if (vkAllocateMemory(b->device_, &mai, NULL, &stage_mem) != VK_SUCCESS) return 0;
    if (vkBindBufferMemory(b->device_, stage, stage_mem, 0) != VK_SUCCESS) return 0;
  }

  if (vk_begin_one_shot(b, &cmd)) { rc = 0; goto done; }
  vk_image_barrier(cmd.buf_, b->target_.color_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  memset(&region, 0, sizeof(region));
  region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  region.imageSubresource.layerCount = 1;
  region.imageExtent.width = width;
  region.imageExtent.height = height;
  region.imageExtent.depth = 1;
  vkCmdCopyImageToBuffer(cmd.buf_, b->target_.color_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         stage, 1, &region);
  {
    VkBufferMemoryBarrier bb;
    memset(&bb, 0, sizeof(bb));
    bb.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    bb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    bb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.buffer = stage;
    bb.offset = 0;
    bb.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd.buf_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 0, NULL, 1, &bb, 0, NULL);
  }
  if (vk_end_submit(b, &cmd)) { rc = 0; goto done; }

  if (vkMapMemory(b->device_, stage_mem, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) { rc = 0; goto done; }
  if (b->rb_rgba_) {
    unsigned int y;
    size_t row_bytes = (size_t) width * 4;
    for (y = 0; y < height; y++)
      memcpy(b->rb_rgba_ + (size_t) y * b->rb_rgba_stride_,
             (const uint8_t *) mapped + (size_t) y * row_bytes, row_bytes);
  }
  vkUnmapMemory(b->device_, stage_mem);
  b->dirty_ = 0;

done:
  if (stage_mem) vkFreeMemory(b->device_, stage_mem, NULL);
  if (stage) vkDestroyBuffer(b->device_, stage, NULL);
  return rc;
}



struct aex_backend *aex_vulkan_backend_create(void) {
  VkApplicationInfo app;
  VkInstanceCreateInfo ici;
  VkInstance inst = VK_NULL_HANDLE;
  VkPhysicalDevice phys = VK_NULL_HANDLE;
  uint32_t family = 0;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  struct aex_vulkan_backend *b;
  struct aex_backend *backend;

  memset(&app, 0, sizeof(app));
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "mulle-aex-gl";
  app.applicationVersion = 1;
  app.pEngineName = "mulle-aex-gl";
  app.engineVersion = 1;
  /* 1.1 makes negative viewport height (maintenance1) core. */
  app.apiVersion = VK_API_VERSION_1_1;

  memset(&ici, 0, sizeof(ici));
  ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ici.pApplicationInfo = &app;
  if (vkCreateInstance(&ici, NULL, &inst) != VK_SUCCESS) return NULL;

  if (vk_pick_physical(inst, &phys, &family)) {
    vkDestroyInstance(inst, NULL);
    return NULL;
  }

  {
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci;
    VkDeviceCreateInfo dci;
    memset(&qci, 0, sizeof(qci));
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    const char *exts[1];
    exts[0] = VK_KHR_MAINTENANCE1_EXTENSION_NAME;
    memset(&dci, 0, sizeof(dci));
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = exts;
    if (vkCreateDevice(phys, &dci, NULL, &device) != VK_SUCCESS) {
      vkDestroyInstance(inst, NULL);
      return NULL;
    }
  }
  vkGetDeviceQueue(device, family, 0, &queue);

  b = (struct aex_vulkan_backend *) calloc(1, sizeof(*b));
  if (!b) { vkDestroyDevice(device, NULL); vkDestroyInstance(inst, NULL); return NULL; }
  b->instance_ = inst;
  b->physical_ = phys;
  b->device_ = device;
  b->queue_ = queue;
  b->queue_family_ = family;
  {
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(phys, &props);
    b->device_type_ = (int) props.deviceType;
    b->api_version_ = props.apiVersion;
    snprintf(b->device_name_, sizeof(b->device_name_), "%s", props.deviceName);
  }

  backend = (struct aex_backend *) calloc(1, sizeof(*backend));
  if (!backend) { vkDestroyDevice(device, NULL); vkDestroyInstance(inst, NULL); free(b); return NULL; }
  backend->data_ = b;
  backend->draw_ = vk_draw;
  backend->flush_ = vk_flush;

  /* Descriptor pool: enough for one set with a uniform block and up to 16
   * samplers, reallocated per draw (sets are freed with the pool each draw). */
  {
    VkDescriptorPoolSize sizes[2];
    VkDescriptorPoolCreateInfo pci;
    /* One set per batched draw: allow many draws between flushes. */
    sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[0].descriptorCount = 8192;
    sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[1].descriptorCount = 8192 * 16;
    memset(&pci, 0, sizeof(pci));
    pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pci.maxSets = 8192;
    pci.poolSizeCount = 2;
    pci.pPoolSizes = sizes;
    if (vkCreateDescriptorPool(device, &pci, NULL, &b->dpool_) != VK_SUCCESS) {
      vkDestroyDevice(device, NULL); vkDestroyInstance(inst, NULL); free(b); free(backend);
      return NULL;
    }
  }
  /* Two reusable samplers: nearest and linear, clamp-to-edge. */
  {
    VkSamplerCreateInfo sci;
    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 0.0f;
    if (vkCreateSampler(device, &sci, NULL, &b->sampler_nearest_) != VK_SUCCESS) {
      vkDestroyDescriptorPool(device, b->dpool_, NULL);
      vkDestroyDevice(device, NULL); vkDestroyInstance(inst, NULL); free(b); free(backend);
      return NULL;
    }
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    if (vkCreateSampler(device, &sci, NULL, &b->sampler_linear_) != VK_SUCCESS) {
      vkDestroySampler(device, b->sampler_nearest_, NULL);
      vkDestroyDescriptorPool(device, b->dpool_, NULL);
      vkDestroyDevice(device, NULL); vkDestroyInstance(inst, NULL); free(b); free(backend);
      return NULL;
    }
  }

  return backend;
}

void aex_vulkan_backend_destroy(struct aex_backend *backend) {
  struct aex_vulkan_backend *b;
  if (!backend) return;
  b = vk_data(backend);
  if (b) {
    if (b->device_) vkDeviceWaitIdle(b->device_);
    if (b->device_) {
      struct aex_vulkan_pipeline *p = b->pipelines_;
      while (p) {
        struct aex_vulkan_pipeline *next = p->next_;
        if (p->pipe_) vkDestroyPipeline(b->device_, p->pipe_, NULL);
        if (p->layout_) vkDestroyPipelineLayout(b->device_, p->layout_, NULL);
        if (p->vs_mod_) vkDestroyShaderModule(b->device_, p->vs_mod_, NULL);
        if (p->fs_mod_) vkDestroyShaderModule(b->device_, p->fs_mod_, NULL);
        free(p);
        p = next;
      }
      vk_destroy_target(b);
      if (b->dsl_) vkDestroyDescriptorSetLayout(b->device_, b->dsl_, NULL);
      if (b->dpool_) vkDestroyDescriptorPool(b->device_, b->dpool_, NULL);
      if (b->sampler_nearest_) vkDestroySampler(b->device_, b->sampler_nearest_, NULL);
      if (b->sampler_linear_) vkDestroySampler(b->device_, b->sampler_linear_, NULL);
      if (b->cmd_pool_) vkDestroyCommandPool(b->device_, b->cmd_pool_, NULL);
      if (b->pv_buf_) vkDestroyBuffer(b->device_, b->pv_buf_, NULL);
      if (b->pv_mem_) vkFreeMemory(b->device_, b->pv_mem_, NULL);
      if (b->pu_buf_) vkDestroyBuffer(b->device_, b->pu_buf_, NULL);
      if (b->pu_mem_) vkFreeMemory(b->device_, b->pu_mem_, NULL);
      {
        struct aex_vk_sampler_cache *e = b->sampler_cache_;
        while (e) {
          struct aex_vk_sampler_cache *nx = e->next_;
          if (e->view_) vkDestroyImageView(b->device_, e->view_, NULL);
          if (e->img_) vkDestroyImage(b->device_, e->img_, NULL);
          if (e->mem_) vkFreeMemory(b->device_, e->mem_, NULL);
          free(e);
          e = nx;
        }
      }
    }
    if (b->device_) vkDestroyDevice(b->device_, NULL);
    if (b->instance_) vkDestroyInstance(b->instance_, NULL);
    free(b);
  }
  free(backend);
}

int aex_vulkan_backend_describe(struct aex_backend *backend,
                                char *device_name, size_t device_name_size,
                                int *pdevice_type, uint32_t *papi_version) {
  struct aex_vulkan_backend *b;
  if (!backend) return 0;
  b = vk_data(backend);
  if (!b || !b->device_) return 0;
  if (device_name && device_name_size) {
    snprintf(device_name, device_name_size, "%s", b->device_name_);
  }
  if (pdevice_type) *pdevice_type = b->device_type_;
  if (papi_version) *papi_version = b->api_version_;
  return 1;
}

int aex_vulkan_backend_probe_clear(struct aex_backend *backend,
                                   unsigned int width, unsigned int height,
                                   unsigned char r, unsigned char g,
                                   unsigned char b_, unsigned char a) {
  struct aex_vulkan_backend *b;
  VkImage image = VK_NULL_HANDLE;
  VkDeviceMemory mem = VK_NULL_HANDLE;
  VkBuffer buf = VK_NULL_HANDLE;
  VkDeviceMemory bufmem = VK_NULL_HANDLE;
  VkImageCreateInfo ici;
  VkMemoryRequirements mr;
  VkMemoryAllocateInfo mai;
  VkBufferCreateInfo bci;
  VkClearColorValue clear;
  VkBufferImageCopy region;
  VkMappedMemoryRange range;
  struct vk_cmd cmd;
  int rc = 0;
  void *mapped = NULL;

  if (!backend) return 1;
  b = vk_data(backend);
  if (!b || !b->device_ || !width || !height) return 1;

  /* Image: RGBA8, used as clear target and copy source. */
  memset(&ici, 0, sizeof(ici));
  ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ici.imageType = VK_IMAGE_TYPE_2D;
  ici.format = VK_FORMAT_R8G8B8A8_UNORM;
  ici.extent.width = width;
  ici.extent.height = height;
  ici.extent.depth = 1;
  ici.mipLevels = 1;
  ici.arrayLayers = 1;
  ici.samples = VK_SAMPLE_COUNT_1_BIT;
  ici.tiling = VK_IMAGE_TILING_OPTIMAL;
  ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  if (vkCreateImage(b->device_, &ici, NULL, &image) != VK_SUCCESS) return 1;
  vkGetImageMemoryRequirements(b->device_, image, &mr);
  memset(&mai, 0, sizeof(mai));
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = mr.size;
  if (vk_find_memory_type(b->physical_, mr.memoryTypeBits,
                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mai.memoryTypeIndex)) {
    vkDestroyImage(b->device_, image, NULL);
    return 1;
  }
  if (vkAllocateMemory(b->device_, &mai, NULL, &mem) != VK_SUCCESS) {
    vkDestroyImage(b->device_, image, NULL);
    return 1;
  }
  vkBindImageMemory(b->device_, image, mem, 0);

  /* Readback buffer: host-visible, width*height*4 bytes. */
  memset(&bci, 0, sizeof(bci));
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = (VkDeviceSize) width * height * 4;
  bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if (vkCreateBuffer(b->device_, &bci, NULL, &buf) != VK_SUCCESS) rc = 1;
  if (!rc) {
    VkMemoryRequirements bmr;
    vkGetBufferMemoryRequirements(b->device_, buf, &bmr);
    memset(&mai, 0, sizeof(mai));
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = bmr.size;
    if (vk_find_memory_type(b->physical_, bmr.memoryTypeBits,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &mai.memoryTypeIndex)) rc = 1;
    else if (vkAllocateMemory(b->device_, &mai, NULL, &bufmem) != VK_SUCCESS) rc = 1;
    else if (vkBindBufferMemory(b->device_, buf, bufmem, 0) != VK_SUCCESS) rc = 1;
  }

  if (!rc && vk_begin_one_shot(b, &cmd)) rc = 1;
  if (!rc) {
    /* UNDEFINED -> TRANSFER_DST for the clear. */
    vk_image_barrier(cmd.buf_, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     0, VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    memset(&clear, 0, sizeof(clear));
    clear.float32[0] = r / 255.0f;
    clear.float32[1] = g / 255.0f;
    clear.float32[2] = b_ / 255.0f;
    clear.float32[3] = a / 255.0f;
    {
      VkImageSubresourceRange rng;
      memset(&rng, 0, sizeof(rng));
      rng.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      rng.levelCount = 1;
      rng.layerCount = 1;
      vkCmdClearColorImage(cmd.buf_, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &rng);
    }
    /* TRANSFER_DST -> TRANSFER_SRC to copy out. */
    vk_image_barrier(cmd.buf_, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    memset(&region, 0, sizeof(region));
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = width;
    region.imageExtent.height = height;
    region.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd.buf_, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &region);
    /* Make the copy visible to the host. */
    {
      VkBufferMemoryBarrier bb;
      memset(&bb, 0, sizeof(bb));
      bb.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
      bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      bb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
      bb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      bb.buffer = buf;
      bb.offset = 0;
      bb.size = VK_WHOLE_SIZE;
      vkCmdPipelineBarrier(cmd.buf_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                           0, 0, NULL, 1, &bb, 0, NULL);
    }
    if (vk_end_submit(b, &cmd)) rc = 1;
  }

  if (!rc) {
    if (vkMapMemory(b->device_, bufmem, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) rc = 1;
  }
  if (!rc && mapped) {
    unsigned char *px = (unsigned char *) mapped;
    /* First pixel should be (r,g,b,a) within 1/255. */
    if (abs((int) px[0] - (int) r) > 1 || abs((int) px[1] - (int) g) > 1 ||
        abs((int) px[2] - (int) b_) > 1 || abs((int) px[3] - (int) a) > 1) {
      rc = 1;
    }
    (void) range;
    vkUnmapMemory(b->device_, bufmem);
  }

  if (bufmem) vkFreeMemory(b->device_, bufmem, NULL);
  if (buf) vkDestroyBuffer(b->device_, buf, NULL);
  if (mem) vkFreeMemory(b->device_, mem, NULL);
  if (image) vkDestroyImage(b->device_, image, NULL);
  return rc;
}

#else /* !AEX_HAVE_VULKAN */

struct aex_backend *aex_vulkan_backend_create(void) { return NULL; }
void aex_vulkan_backend_destroy(struct aex_backend *backend) { (void) backend; }
int aex_vulkan_backend_describe(struct aex_backend *backend,
                                char *device_name, size_t device_name_size,
                                int *pdevice_type, uint32_t *papi_version) {
  (void) backend; (void) device_name; (void) device_name_size;
  (void) pdevice_type; (void) papi_version;
  return 0;
}
int aex_vulkan_backend_probe_clear(struct aex_backend *backend,
                                   unsigned int width, unsigned int height,
                                   unsigned char r, unsigned char g,
                                   unsigned char b, unsigned char a) {
  (void) backend; (void) width; (void) height; (void) r; (void) g; (void) b; (void) a;
  return 1;
}

#endif /* AEX_HAVE_VULKAN */
