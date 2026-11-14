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

struct aex_vulkan_backend {
  VkInstance instance_;
  VkPhysicalDevice physical_;
  VkDevice device_;
  VkQueue queue_;
  uint32_t queue_family_;
  int device_type_;
  uint32_t api_version_;
  char device_name_[256];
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
  app.apiVersion = VK_API_VERSION_1_0;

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
    memset(&dci, 0, sizeof(dci));
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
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
  backend->draw_ = NULL;  /* draw path lands in a later commit */
  backend->flush_ = NULL;

  return backend;
}

void aex_vulkan_backend_destroy(struct aex_backend *backend) {
  struct aex_vulkan_backend *b;
  if (!backend) return;
  b = vk_data(backend);
  if (b) {
    if (b->device_) vkDeviceWaitIdle(b->device_);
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
