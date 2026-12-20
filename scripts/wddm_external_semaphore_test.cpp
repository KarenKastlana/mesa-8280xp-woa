/* Build with the Windows SDK, Vulkan headers, and Vulkan loader import lib. */
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <vulkan/vulkan.h>
#include <cstdio>
#include <cstring>
#include <vector>

#define REQUIRE(condition) do { \
   if (!(condition)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); return 1; } \
} while (0)
#define VK_OK(call) do { \
   VkResult result = (call); \
   if (result != VK_SUCCESS) { std::fprintf(stderr, "Line %d: %s = %d\n", __LINE__, #call, result); return 1; } \
} while (0)

int main()
{
   VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
   app.apiVersion = VK_API_VERSION_1_3;
   VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &app};
   VkInstance instance;
   VK_OK(vkCreateInstance(&instance_info, nullptr, &instance));
   uint32_t count = 1;
   VkPhysicalDevice physical;
   VK_OK(vkEnumeratePhysicalDevices(instance, &count, &physical));
   REQUIRE(count == 1);
   VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
   vkGetPhysicalDeviceProperties2(physical, &props);
   std::printf("%s\n", props.properties.deviceName);
   REQUIRE(std::strstr(props.properties.deviceName, "Turnip"));

   VkSemaphoreTypeCreateInfo timeline{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                      nullptr, VK_SEMAPHORE_TYPE_TIMELINE, 0};
   const auto opaque = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
   const auto d3d_fence = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT;
   for (auto type : {opaque, d3d_fence}) {
      VkPhysicalDeviceExternalSemaphoreInfo query{
         VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO, nullptr, type};
      VkExternalSemaphoreProperties caps{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
      vkGetPhysicalDeviceExternalSemaphoreProperties(physical, &query, &caps);
      REQUIRE(caps.externalSemaphoreFeatures == 0);
      query.pNext = &timeline;
      vkGetPhysicalDeviceExternalSemaphoreProperties(physical, &query, &caps);
      const VkExternalSemaphoreFeatureFlags expected = type == opaque ?
         VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT |
         VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT : 0;
      REQUIRE(caps.externalSemaphoreFeatures == expected);
      REQUIRE(caps.compatibleHandleTypes == (type == opaque ? opaque : 0));
   }

   vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
   std::vector<VkQueueFamilyProperties> families(count);
   vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
   uint32_t family = 0;
   while (family < count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
      ++family;
   REQUIRE(family < count);
   const float priority = 1;
   VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                      nullptr, 0, family, 1, &priority};
   VkPhysicalDeviceTimelineSemaphoreFeatures feature{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, nullptr, VK_TRUE};
   const char *extension = VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME;
   VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &feature,
                                   0, 1, &queue_info, 0, nullptr, 1, &extension};
   VkDevice producer, consumer;
   VK_OK(vkCreateDevice(physical, &device_info, nullptr, &producer));
   VK_OK(vkCreateDevice(physical, &device_info, nullptr, &consumer));
   auto export_handle = reinterpret_cast<PFN_vkGetSemaphoreWin32HandleKHR>(
      vkGetDeviceProcAddr(producer, "vkGetSemaphoreWin32HandleKHR"));
   auto import_handle = reinterpret_cast<PFN_vkImportSemaphoreWin32HandleKHR>(
      vkGetDeviceProcAddr(consumer, "vkImportSemaphoreWin32HandleKHR"));
   REQUIRE(export_handle && import_handle);

   VkQueue queue;
   vkGetDeviceQueue(producer, family, 0, &queue);
   VkExportSemaphoreCreateInfo export_info{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
                                            &timeline, opaque};
   VkSemaphoreCreateInfo create{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &export_info};
   VkSemaphore source, destination;
   VK_OK(vkCreateSemaphore(producer, &create, nullptr, &source));
   create.pNext = &timeline;
   VK_OK(vkCreateSemaphore(consumer, &create, nullptr, &destination));
   VkSemaphoreGetWin32HandleInfoKHR get{VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR,
                                       nullptr, source, opaque};
   HANDLE shared;
   VK_OK(export_handle(producer, &get, &shared));
   VkImportSemaphoreWin32HandleInfoKHR import{
      VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR,
      nullptr, destination, 0, opaque, shared, nullptr};
   VK_OK(import_handle(consumer, &import));
   REQUIRE(CloseHandle(shared));
   const uint64_t one = 1;
   VkSemaphoreWaitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                             nullptr, 0, 1, &destination, &one};
   REQUIRE(vkWaitSemaphores(consumer, &wait, 0) == VK_TIMEOUT);

   VkTimelineSemaphoreSubmitInfo values{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
                                         nullptr, 0, nullptr, 1, &one};
   VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, &values,
                        0, nullptr, nullptr, 0, nullptr, 1, &source};
   VK_OK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   VK_OK(vkWaitSemaphores(consumer, &wait, 5000000000ULL));
   std::puts("Vulkan to Vulkan GPU signal, timeout, and closed import handle passed");

   HANDLE wrong_type = CreateEventW(nullptr, FALSE, FALSE, nullptr);
   REQUIRE(wrong_type);
   import.handle = wrong_type;
   REQUIRE(import_handle(consumer, &import) == VK_ERROR_INVALID_EXTERNAL_HANDLE);
   REQUIRE(CloseHandle(wrong_type));
   uint64_t value;
   VK_OK(vkGetSemaphoreCounterValue(consumer, destination, &value));
   REQUIRE(value == one);

   auto reexport_handle = reinterpret_cast<PFN_vkGetSemaphoreWin32HandleKHR>(
      vkGetDeviceProcAddr(consumer, "vkGetSemaphoreWin32HandleKHR"));
   REQUIRE(reexport_handle);
   get.semaphore = destination;
   VK_OK(reexport_handle(consumer, &get, &shared));
   VkSemaphore third;
   VK_OK(vkCreateSemaphore(consumer, &create, nullptr, &third));
   import.handle = shared;
   import.semaphore = third;
   VK_OK(import_handle(consumer, &import));
   REQUIRE(CloseHandle(shared));
   VkSemaphoreSignalInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, nullptr, third, 2};
   VK_OK(vkSignalSemaphore(consumer, &signal));
   VK_OK(vkGetSemaphoreCounterValue(producer, source, &value));
   REQUIRE(value == 2);
   std::puts("Invalid-handle rollback, re-export, and reverse CPU signal passed");

   VK_OK(vkQueueWaitIdle(queue));
   vkDestroySemaphore(consumer, third, nullptr);
   vkDestroySemaphore(consumer, destination, nullptr);
   vkDestroySemaphore(producer, source, nullptr);
   vkDestroyDevice(consumer, nullptr);
   vkDestroyDevice(producer, nullptr);
   vkDestroyInstance(instance, nullptr);
}
