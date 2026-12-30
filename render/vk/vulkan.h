#ifndef CHARM_RENDER_VK_VULKAN_H
#define CHARM_RENDER_VK_VULKAN_H

#include <vulkan/vulkan.h>

struct chrm_vulkan_instance {
  VkInstance inst;
  VkDebugUtilsMessengerEXT messanger;

  struct {
    int EXT_debug_utils;
  } suppport;

  struct {
    PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;
  } proc;

};

struct chrm_vulkan_device {
  VkDevice dev;
  VkPhysicalDevice phys_dev;

  VkQueue queue;
  uint32_t queue_family;

  struct {
    int KHR_external_semaphore_fd;
    int KHR_timeline_semaphore;
  } suppport;
};

struct chrm_vulkan {
  int render_fd;

  VkCommandPool cmd_pool;

  struct chrm_vulkan_instance instance;
  struct chrm_vulkan_device device;
};

#endif
