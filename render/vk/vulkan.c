#include <stdlib.h>
#include <vulkan/vulkan.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <assert.h>
#include <drm_fourcc.h>
#include <xf86drm.h>
#include <inttypes.h>

#include "render/types.h"
#include "render/renderer.h"
#include "render/vk/vulkan.h"

#include "util/log.h"
#include "util/helpers.h"

#define vk_error(func, err) chrm_log(CHRM_LOG_ERROR, func " failed: %s", vk_error_to_str(err))

static const uint32_t drm_vk_formats[][2] = {
    { DRM_FORMAT_ARGB8888,      VK_FORMAT_B8G8R8A8_UNORM },
    { DRM_FORMAT_XRGB8888,      VK_FORMAT_B8G8R8A8_UNORM },
    { DRM_FORMAT_ABGR8888,      VK_FORMAT_R8G8B8A8_UNORM },
    { DRM_FORMAT_XBGR8888,      VK_FORMAT_R8G8B8A8_UNORM },
    { DRM_FORMAT_RGB888,        VK_FORMAT_B8G8R8_UNORM },
    { DRM_FORMAT_BGR888,        VK_FORMAT_R8G8B8_UNORM },
    { DRM_FORMAT_RGB565,        VK_FORMAT_R5G6B5_UNORM_PACK16 },
    { DRM_FORMAT_BGR565,        VK_FORMAT_B5G6R5_UNORM_PACK16 },
    { DRM_FORMAT_RGBA4444,      VK_FORMAT_R4G4B4A4_UNORM_PACK16 },
    { DRM_FORMAT_RGBX4444,      VK_FORMAT_R4G4B4A4_UNORM_PACK16 },
    { DRM_FORMAT_BGRA4444,      VK_FORMAT_B4G4R4A4_UNORM_PACK16 },
    { DRM_FORMAT_BGRX4444,      VK_FORMAT_B4G4R4A4_UNORM_PACK16 },
    { DRM_FORMAT_RGBA5551,      VK_FORMAT_R5G5B5A1_UNORM_PACK16 },
    { DRM_FORMAT_RGBX5551,      VK_FORMAT_R5G5B5A1_UNORM_PACK16 },
    { DRM_FORMAT_BGRA5551,      VK_FORMAT_B5G5R5A1_UNORM_PACK16 },
    { DRM_FORMAT_BGRX5551,      VK_FORMAT_B5G5R5A1_UNORM_PACK16 },
    { DRM_FORMAT_ARGB1555,      VK_FORMAT_A1R5G5B5_UNORM_PACK16 },
    { DRM_FORMAT_XRGB1555,      VK_FORMAT_A1R5G5B5_UNORM_PACK16 },
    { DRM_FORMAT_ARGB2101010,   VK_FORMAT_A2R10G10B10_UNORM_PACK32 },
    { DRM_FORMAT_XRGB2101010,   VK_FORMAT_A2R10G10B10_UNORM_PACK32 },
    { DRM_FORMAT_ABGR2101010,   VK_FORMAT_A2B10G10R10_UNORM_PACK32 },
    { DRM_FORMAT_XBGR2101010,   VK_FORMAT_A2B10G10R10_UNORM_PACK32 },
    { DRM_FORMAT_ABGR16161616,  VK_FORMAT_R16G16B16A16_UNORM },
    { DRM_FORMAT_XBGR16161616,  VK_FORMAT_R16G16B16A16_UNORM },
    { DRM_FORMAT_ABGR16161616F, VK_FORMAT_R16G16B16A16_SFLOAT },
    { DRM_FORMAT_XBGR16161616F, VK_FORMAT_R16G16B16A16_SFLOAT },
    { DRM_FORMAT_R8,            VK_FORMAT_R8_UNORM },
    { DRM_FORMAT_GR88,          VK_FORMAT_R8G8_UNORM },
    { DRM_FORMAT_R16,           VK_FORMAT_R16_UNORM },
    { DRM_FORMAT_GR1616,        VK_FORMAT_R16G16_UNORM },
};

static const char *vk_error_to_str(VkResult res) {
#define to_str(err) case err: return #err
  switch (res) {
    to_str(VK_SUCCESS);
    to_str(VK_NOT_READY);
    to_str(VK_TIMEOUT);
    to_str(VK_EVENT_SET);
    to_str(VK_EVENT_RESET);
    to_str(VK_INCOMPLETE);
    to_str(VK_ERROR_OUT_OF_HOST_MEMORY);
    to_str(VK_ERROR_OUT_OF_DEVICE_MEMORY);
    to_str(VK_ERROR_INITIALIZATION_FAILED);
    to_str(VK_ERROR_DEVICE_LOST);
    to_str(VK_ERROR_MEMORY_MAP_FAILED);
    to_str(VK_ERROR_LAYER_NOT_PRESENT);
    to_str(VK_ERROR_EXTENSION_NOT_PRESENT);
    to_str(VK_ERROR_FEATURE_NOT_PRESENT);
    to_str(VK_ERROR_INCOMPATIBLE_DRIVER);
    to_str(VK_ERROR_TOO_MANY_OBJECTS);
    to_str(VK_ERROR_FORMAT_NOT_SUPPORTED);
    to_str(VK_ERROR_FRAGMENTED_POOL);
    to_str(VK_ERROR_UNKNOWN);
    to_str(VK_ERROR_OUT_OF_POOL_MEMORY);
    to_str(VK_ERROR_INVALID_EXTERNAL_HANDLE);
    to_str(VK_ERROR_FRAGMENTATION);
    to_str(VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS);
    to_str(VK_PIPELINE_COMPILE_REQUIRED);
    to_str(VK_ERROR_SURFACE_LOST_KHR);
    to_str(VK_ERROR_NATIVE_WINDOW_IN_USE_KHR);
    to_str(VK_SUBOPTIMAL_KHR);
    to_str(VK_ERROR_OUT_OF_DATE_KHR);
    to_str(VK_ERROR_INCOMPATIBLE_DISPLAY_KHR);
    to_str(VK_ERROR_VALIDATION_FAILED_EXT);
    to_str(VK_ERROR_INVALID_DRM_FORMAT_MODIFIER_PLANE_LAYOUT_EXT);
    default: return "UNKNOWN";
  }
}

static VkBool32 vk_debug(VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
         VkDebugUtilsMessageTypeFlagsEXT messageTypes,
         const VkDebugUtilsMessengerCallbackDataEXT *pCallbackData,
         void *pUserData) {

  uint32_t chrm_severity;

  switch (messageSeverity) {
  case VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT:
    chrm_severity = CHRM_LOG_ERROR;
    break;
  case VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT:
    chrm_severity = CHRM_LOG_WARNING;
    break;
  case VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT:
    chrm_severity = CHRM_LOG_INFO;
    break;
  case VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT:
    chrm_severity = CHRM_LOG_DEBUG;
    break;
  default: 
    chrm_severity = 0xff; // unknown
    break;
  }

  chrm_log(chrm_severity, "[vulkan] [msg:%04b] %s", messageTypes, pCallbackData->pMessage);
  return VK_TRUE;
}

static VkPhysicalDevice select_physical_device(VkInstance inst, int render_fd) {
  VkResult result;

  uint32_t dev_count;
  result = vkEnumeratePhysicalDevices(inst, &dev_count, NULL);
  assert(result == VK_SUCCESS);

  VkPhysicalDevice devs[dev_count];
  result = vkEnumeratePhysicalDevices(inst, &dev_count, devs);
  if (result != VK_SUCCESS) {
    vk_error("vkEnumeratePhysicalDevices", result);
    return NULL;
  }

  struct stat st;
  if (fstat(render_fd, &st) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to fstat on render_fd");
    return NULL;
  }

  for (size_t i = 0; i < dev_count; i++) {
    VkPhysicalDeviceDrmPropertiesEXT drm_props = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT
    };
    VkPhysicalDeviceProperties2 props = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
      .pNext = &drm_props
    };

    vkGetPhysicalDeviceProperties2(devs[i], &props);

    if (drm_props.primaryMajor == major(st.st_rdev) &&
        drm_props.primaryMinor == minor(st.st_rdev)) {
      chrm_log(CHRM_LOG_INFO, "device: %s. driver version: %d.%d.%d",
               props.properties.deviceName,
               VK_VERSION_MAJOR(props.properties.driverVersion),
               VK_VERSION_MINOR(props.properties.driverVersion),
               VK_VERSION_PATCH(props.properties.driverVersion));
      return devs[i];
    }
  }

  chrm_log(CHRM_LOG_ERROR, "no matching physical devices found");
  return NULL;
}

static int create_command_pool(struct chrm_vulkan *vk) {
  struct chrm_vulkan_device *dev = &vk->device;
  VkResult result;
  
  VkCommandPoolCreateInfo info = {
    .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
    .queueFamilyIndex = dev->queue_family,
  };
  result = vkCreateCommandPool(dev->dev, &info, NULL, &vk->cmd_pool);
  if (result != VK_TRUE) {
    vk_error("vkCreateCommandPool", result);
    return -1;
  }

  return 0;
}

static int create_device(struct chrm_vulkan_device *dev, VkInstance inst, int render_fd) {
  VkResult result;

  dev->phys_dev = select_physical_device(inst, render_fd);
  if (!dev->phys_dev) {
    chrm_log(CHRM_LOG_ERROR, "failed to select physical device");
    return -1;
  }

  uint32_t ext_count;
  result = vkEnumerateDeviceExtensionProperties(dev->phys_dev, NULL, &ext_count, NULL);
  assert(result == VK_SUCCESS);
  
  VkExtensionProperties exts[ext_count];
  result = vkEnumerateDeviceExtensionProperties(dev->phys_dev, NULL, &ext_count, exts);

  uint32_t enabled_exts_count = 0;
  const char *enabled_exts[16];
  // required
  enabled_exts[enabled_exts_count++] = VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
  enabled_exts[enabled_exts_count++] = VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME;
  enabled_exts[enabled_exts_count++] = VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME;

  chrm_log(CHRM_LOG_DEBUG, "Device extensions:");
  for (size_t i = 0; i < ext_count; i++) {
    chrm_log(CHRM_LOG_DEBUG, "  %s", exts[i].extensionName);
    
    SWITCH_STR(exts[i].extensionName)
    CASE_STR(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME)
      VkExternalSemaphoreProperties props = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES,
      };
      VkPhysicalDeviceExternalSemaphoreInfo s_info = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO,
        .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
        
      };
      vkGetPhysicalDeviceExternalSemaphoreProperties(dev->phys_dev, &s_info, &props);
      // require both since one is useless without the other one
      if (props.externalSemaphoreFeatures &
          (VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT &
           VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT)) {
        enabled_exts[enabled_exts_count++] = VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME;
        dev->suppport.KHR_external_semaphore_fd = 1;
      }

    CASE_STR(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME)
      enabled_exts[enabled_exts_count++] = VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME;
      dev->suppport.KHR_timeline_semaphore = 1;
    SWITCH_STR_END;
  }

  uint32_t queue_count;
  vkGetPhysicalDeviceQueueFamilyProperties2(dev->phys_dev, &queue_count, NULL);
 
  VkQueueFamilyProperties queue_props[queue_count];
  vkGetPhysicalDeviceQueueFamilyProperties(dev->phys_dev, &queue_count, queue_props);

  for (size_t i = 0; i < queue_count; i++) {
    if (queue_props[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
      dev->queue_family = i;
    }
  }
  assert(dev->queue_family >= 0);

  float q_priority = 1.f;
  VkDeviceQueueCreateInfo q_info = {
    .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
    // TODO: apply global priority
    .pNext = NULL,
    .queueCount = 1,
    .queueFamilyIndex = dev->queue_family,
    .pQueuePriorities = &q_priority,
  };

  
  VkPhysicalDeviceTimelineSemaphoreFeatures tl_feat = {
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES,
    .timelineSemaphore = VK_TRUE,
  };

  VkDeviceCreateInfo info = {
    .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
    .queueCreateInfoCount = 1,
    .pQueueCreateInfos = &q_info,
    .enabledExtensionCount = enabled_exts_count,
    .ppEnabledExtensionNames = enabled_exts,
  };

  if (dev->suppport.KHR_timeline_semaphore) info.pNext = &tl_feat;

  result = vkCreateDevice(dev->phys_dev, &info, NULL, &dev->dev);
  if (result != VK_SUCCESS) {
    vk_error("vkCreateDevice", result);
    return -1;
  }

  vkGetDeviceQueue(dev->dev, dev->queue_family, 0, &dev->queue);

  return 0;
}

static void destroy_instance(struct chrm_vulkan_instance *inst) {
  if (inst->suppport.EXT_debug_utils)
    inst->proc.vkDestroyDebugUtilsMessengerEXT(inst->inst, inst->messanger, NULL);
  if (inst->inst) vkDestroyInstance(inst->inst, NULL);
}

static void destroy_device(struct chrm_vulkan_device *dev) {
  if (dev->dev) vkDestroyDevice(dev->dev, NULL);
}

static int create_instance(struct chrm_vulkan_instance *inst) {
  uint32_t api_version;
  vkEnumerateInstanceVersion(&api_version);

  uint32_t major = VK_API_VERSION_MAJOR(api_version);
  uint32_t minor = VK_API_VERSION_MINOR(api_version);
  uint32_t patch = VK_API_VERSION_PATCH(api_version);

  if (api_version < VK_API_VERSION_1_3) {
    chrm_log(CHRM_LOG_ERROR, "Vulkan version is too old (%d.%d). at least 1.3 is required", major, minor);
    return -1;
  }

  chrm_log(CHRM_LOG_INFO, "Vulkan version %d.%d.%d", major, minor, patch);

  uint32_t ext_count;
  VkResult result;
  result = vkEnumerateInstanceExtensionProperties(NULL, &ext_count, NULL);
  assert(result == VK_SUCCESS);

  VkExtensionProperties exts[ext_count];
  result = vkEnumerateInstanceExtensionProperties(NULL, &ext_count, exts);

  size_t enabled_exts_count = 0;
  const char *enabled_exts[1] = {0};

  chrm_log(CHRM_LOG_DEBUG, "Instance extensions:");
  for (size_t i = 0; i < ext_count; i++) {
    chrm_log(CHRM_LOG_DEBUG, "  %s", exts[i].extensionName);

    if (STREQ(exts[i].extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
      inst->suppport.EXT_debug_utils = 1;
      enabled_exts[enabled_exts_count++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    }
  }

  VkApplicationInfo app_info = {
    .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
    .pApplicationName = "charm",
    .applicationVersion = VK_MAKE_VERSION(0, 1, 0),
    .apiVersion = api_version,
  };

  VkDebugUtilsMessengerCreateInfoEXT debug_info = {
    .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
    .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT,
    .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
    .pfnUserCallback = vk_debug,
  };

  VkInstanceCreateInfo info = {
    .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
    .pApplicationInfo = &app_info,
    .enabledExtensionCount = enabled_exts_count,
    .ppEnabledExtensionNames = enabled_exts,
  };

  if (inst->suppport.EXT_debug_utils)
    info.pNext = &debug_info;

  result = vkCreateInstance(&info, NULL, &inst->inst);
  if (result != VK_SUCCESS) {
    vk_error("vkCreateInstance", result);
    return -1;
  }
   
  if (inst->suppport.EXT_debug_utils) {
    inst->proc.vkDestroyDebugUtilsMessengerEXT = 
      (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst->inst, "vkDestroyDebugUtilsMessengerEXT");
  }

  return 0;
}

size_t chrm_vulkan_query_formats(void *backend, struct chrm_format *out) {
  struct chrm_vulkan *vk = backend;
  size_t entries = LENGTH(drm_vk_formats);
  if (!out) return entries;

  VkDrmFormatModifierPropertiesList2EXT drm_fmt_props = {
    .sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_2_EXT,
  };

  VkFormatProperties2 dev_props = {
    .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2,
    .pNext = &drm_fmt_props,
  };

  for (size_t i = 0; i < entries; i++) {
    uint32_t drm_format = drm_vk_formats[i][0];
    uint32_t vk_format = drm_vk_formats[i][1];
    vkGetPhysicalDeviceFormatProperties2(vk->device.phys_dev, vk_format, &dev_props);

    struct chrm_format *format = &out[i];
    format->drm_format = drm_format;

    for (size_t j = 0; j < drm_fmt_props.drmFormatModifierCount; j++) {
      VkDrmFormatModifierProperties2EXT drm_mod_props = drm_fmt_props.pDrmFormatModifierProperties[j];
      format->modifiers[j].modifier = drm_mod_props.drmFormatModifier;
      format->modifiers[j].n_planes = drm_mod_props.drmFormatModifierPlaneCount;
    }
  }

  return entries;
}


void chrm_vulkan_destroy(void *backend) {
  struct chrm_vulkan *vk = backend;
  destroy_device(&vk->device);
  destroy_instance(&vk->instance);
}

int chrm_vulkan_init(void **backend, struct chrm_renderer *renderer) {
  struct chrm_vulkan *vk = calloc(1, sizeof(*vk));
  if (!vk) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_vulkan");
    return -1;
  }
  vk->render_fd = renderer->render_fd;
  
  if (create_instance(&vk->instance) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to create chrm_vulkan_instance");
    chrm_vulkan_destroy(vk);
    return -1;
  }

  if (create_device(&vk->device, vk->instance.inst, vk->render_fd) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to create chrm_vulkan_device");
    chrm_vulkan_destroy(vk);
    return -1;
  }

  size_t entries = chrm_vulkan_query_formats(vk, NULL);
  struct chrm_format formats[entries];
  entries = chrm_vulkan_query_formats(vk, formats);

  for (size_t i = 0; i < entries; i++) {
    struct chrm_format *format = &formats[i];

    char *format_name = drmGetFormatName(format->drm_format);
    chrm_log(CHRM_LOG_DEBUG, "format=0x%"PRIX32" %4s", format->drm_format, format_name);
    free(format_name);

    for (size_t j = 0; j < format->n_modifiers; j++) {
      char *modifier_name = drmGetFormatModifierName(format->modifiers[j].modifier);
      chrm_log(CHRM_LOG_DEBUG, "   modifier=0x%"PRIX64" %s", format->modifiers[j], modifier_name);
      free(modifier_name);
    }
  }
  
  *backend = vk;
  return 0;
}

struct chrm_renderer_impl vk_impl = {
  .init_backend = chrm_vulkan_init,
  .free_backend = chrm_vulkan_destroy,
  .query_formats = chrm_vulkan_query_formats,
};
