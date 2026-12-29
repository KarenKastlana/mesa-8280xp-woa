// SPDX-License-Identifier: MIT
// Run with the WDDM ICD selected for this process. See docs/PRESENT_WAIT.md.
#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define CHECK(x) do { VkResult r = (x); if (r != VK_SUCCESS) { \
   fprintf(stderr, "line %d: %s returned %d\n", __LINE__, #x, r); exit(1); } } while (0)

int main(int argc, char **argv)
{
   setvbuf(stdout, nullptr, _IONBF, 0);
   const char *mode = argc > 1 ? argv[1] : "";
   const bool child = !strcmp(mode, "--child");
   if (child)
      REQUIRE(SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
   const bool disabled = !strcmp(mode, "--disabled");
   const bool sync = !strcmp(mode, "--sync");
   const bool lost = !strcmp(mode, "--lost");
   const bool burst = !strcmp(mode, "--burst");
   const uint32_t count = burst ? 20 : 3;
   const char *exts[] = {"VK_KHR_surface", "VK_KHR_win32_surface"};
   VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
   app.apiVersion = VK_API_VERSION_1_3;
   VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &app,
                            0, nullptr, 2, exts};
   VkInstance inst;
   CHECK(vkCreateInstance(&ici, nullptr, &inst));
   VkPhysicalDevice pd;
   uint32_t n = 1;
   CHECK(vkEnumeratePhysicalDevices(inst, &n, &pd));
   REQUIRE(n == 1);
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(pd, &props);
   REQUIRE(strstr(props.deviceName, "Turnip Adreno (TM) 690"));
   CHECK(vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, nullptr));
   std::vector<VkExtensionProperties> extensions(n);
   CHECK(vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, extensions.data()));
   auto has = [&](const char *name) {
      for (auto &ext : extensions)
         if (!strcmp(ext.extensionName, name)) return true;
      return false;
   };
   VkPhysicalDevicePresentWaitFeaturesKHR wait{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR};
   VkPhysicalDevicePresentIdFeaturesKHR id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR, &wait};
   VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &id};
   VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
   vkGetPhysicalDeviceFeatures2(pd, &features);
   printf("%s API %u.%u.%u maxBoundDescriptorSets=%u storageBuffer8BitAccess=%u "
          "shaderInt8=%u presentId=%u presentWait=%u\n", props.deviceName,
          VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion),
          VK_VERSION_PATCH(props.apiVersion), props.limits.maxBoundDescriptorSets,
          v12.storageBuffer8BitAccess, v12.shaderInt8, id.presentId, wait.presentWait);
   REQUIRE(props.apiVersion == VK_MAKE_VERSION(1, 3, 363));
   REQUIRE(props.limits.maxBoundDescriptorSets < 7 && !v12.storageBuffer8BitAccess);
   REQUIRE(!has("VK_KHR_8bit_storage") && v12.timelineSemaphore);
   REQUIRE(has("VK_KHR_present_id") == !disabled && has("VK_KHR_present_wait") == !disabled);
   REQUIRE(id.presentId == !disabled && wait.presentWait == !disabled);
   REQUIRE(!has("VK_KHR_present_id2") && !has("VK_KHR_present_wait2"));

   HINSTANCE module = GetModuleHandleW(nullptr);
   HWND hwnd = CreateWindowExW(0, L"STATIC", L"Turnip present wait", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                               48, 48, 384, 272, nullptr, nullptr, module, nullptr);
   REQUIRE(hwnd);
   HWND parent = nullptr;
   if (child) {
      parent = hwnd;
      REQUIRE(SetWindowPos(parent, nullptr, 0, 0, 2360, 1510, SWP_NOZORDER));
      const DWORD ex = WS_EX_LAYERED | WS_EX_TRANSPARENT;
      hwnd = CreateWindowExW(ex, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                             0, 0, 2305, 1441, parent, nullptr, module, nullptr);
      REQUIRE(hwnd && (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ex) == ex);
      REQUIRE(SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA));
   }
   MSG msg;
   while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
      DispatchMessageW(&msg);
   VkWin32SurfaceCreateInfoKHR sci{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR, nullptr, 0, module, hwnd};
   VkSurfaceKHR surface;
   CHECK(vkCreateWin32SurfaceKHR(inst, &sci, nullptr, &surface));
   VkBool32 supported;
   CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(pd, 0, surface, &supported));
   REQUIRE(supported);
   float priority = 1;
   VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &priority};
   const char *dexts[] = {"VK_KHR_swapchain", "VK_KHR_present_id", "VK_KHR_present_wait"};
   VkPhysicalDeviceTimelineSemaphoreFeatures timeline{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, disabled ? nullptr : &id, VK_TRUE};
   VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &timeline, 0, 1, &qci,
                          0, nullptr, disabled ? 1u : 3u, dexts};
   VkDevice dev;
   CHECK(vkCreateDevice(pd, &dci, nullptr, &dev));
   auto waitPresent = reinterpret_cast<PFN_vkWaitForPresentKHR>(vkGetDeviceProcAddr(dev, "vkWaitForPresentKHR"));
   REQUIRE((waitPresent == nullptr) == disabled);
   VkQueue queue;
   vkGetDeviceQueue(dev, 0, 0, &queue);
   VkSurfaceCapabilitiesKHR caps;
   CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, surface, &caps));
   VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
   ci.surface = surface;
   ci.minImageCount = count;
   ci.imageFormat = child ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_B8G8R8A8_UNORM;
   ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
   ci.imageExtent = caps.currentExtent;
   ci.imageArrayLayers = 1;
   ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
   if (child && argc > 2) {
      REQUIRE(argc == 3 && (!strcmp(argv[2], "23") || !strcmp(argv[2], "151")));
      ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
      if (!strcmp(argv[2], "151"))
         ci.imageUsage |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
      REQUIRE((caps.supportedUsageFlags & ci.imageUsage) == ci.imageUsage);
   }
   ci.preTransform = caps.currentTransform;
   ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
   ci.presentMode = burst ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
   ci.clipped = VK_TRUE;
   VkSwapchainKHR sw;
   CHECK(vkCreateSwapchainKHR(dev, &ci, nullptr, &sw));
   CHECK(vkGetSwapchainImagesKHR(dev, sw, &n, nullptr));
   std::vector<VkImage> images(n);
   CHECK(vkGetSwapchainImagesKHR(dev, sw, &n, images.data()));
   VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                               VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0};
   VkCommandPool pool;
   CHECK(vkCreateCommandPool(dev, &pci, nullptr, &pool));
   VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                  pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, n};
   std::vector<VkCommandBuffer> buffers(n);
   CHECK(vkAllocateCommandBuffers(dev, &ai, buffers.data()));
   VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
   std::vector<VkSemaphore> done(n);
   for (auto &s : done)
      CHECK(vkCreateSemaphore(dev, &sem, nullptr, &s));
   VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, nullptr,
                                  VK_SEMAPHORE_TYPE_TIMELINE, 0};
   sem.pNext = &type;
   VkSemaphore gate;
   CHECK(vkCreateSemaphore(dev, &sem, nullptr, &gate));
   VkFence acquired;
   VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   CHECK(vkCreateFence(dev, &fci, nullptr, &acquired));

   auto present = [&](uint64_t value, uint64_t gate_value) {
      uint32_t idx;
      CHECK(vkResetFences(dev, 1, &acquired));
      CHECK(vkAcquireNextImageKHR(dev, sw, 3000000000ull, VK_NULL_HANDLE, acquired, &idx));
      CHECK(vkWaitForFences(dev, 1, &acquired, VK_TRUE, 3000000000ull));
      auto cb = buffers[idx];
      VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      CHECK(vkBeginCommandBuffer(cb, &bi));
      VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
      barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      barrier.image = images[idx];
      barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0, 0, nullptr, 0, nullptr, 1, &barrier);
      VkClearColorValue color{{float(value & 15) / 16, 0.5f, 0.7f, 1}};
      vkCmdClearColorImage(cb, images[idx], barrier.newLayout, &color, 1, &barrier.subresourceRange);
      barrier.oldLayout = barrier.newLayout;
      barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
      barrier.srcAccessMask = barrier.dstAccessMask;
      barrier.dstAccessMask = 0;
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                           0, 0, nullptr, 0, nullptr, 1, &barrier);
      CHECK(vkEndCommandBuffer(cb));
      uint64_t zero = 0;
      VkTimelineSemaphoreSubmitInfo values{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
                                           nullptr, 1, &gate_value, 1, &zero};
      VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
      VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, gate_value ? &values : nullptr,
                          gate_value ? 1u : 0u, &gate, &stage, 1, &cb, 1, &done[idx]};
      CHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
      VkPresentIdKHR ids{VK_STRUCTURE_TYPE_PRESENT_ID_KHR, nullptr, 1, &value};
      VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, disabled ? nullptr : &ids,
                          1, &done[idx], 1, &sw, &idx, nullptr};
      CHECK(vkQueuePresentKHR(queue, &pi));
   };

   using Clock = std::chrono::steady_clock;
   if (disabled) {
      for (int i = 0; i < 6; ++i) present(0, 0);
   } else {
      const uint64_t first = (1ull << 32) + 3;
      const uint64_t last = first + count * 7;
      present(first, sync ? 0 : 1);
      if (burst)
         for (uint32_t i = 1; i < count; ++i) present(first + i * 7, 0);
      const uint64_t target = burst ? last - 7 : first;
      if (!sync) {
         REQUIRE(waitPresent(dev, sw, target, 0) == VK_TIMEOUT);
         auto start = Clock::now();
         VkResult timed = waitPresent(dev, sw, target, 5000000);
         auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
         VkSemaphoreSignalInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, nullptr, gate, 1};
         CHECK(vkSignalSemaphore(dev, &signal));
         REQUIRE(timed == VK_TIMEOUT && us >= 4500 && us < 1000000);
         printf("GPU gate: poll + finite VK_TIMEOUT in %lld us\n", (long long)us);
      }
      CHECK(waitPresent(dev, sw, target, UINT64_MAX));
      CHECK(waitPresent(dev, sw, first, 0));
      present(0, 0);
      CHECK(waitPresent(dev, sw, target, 0));
      REQUIRE(waitPresent(dev, sw, last, 0) == VK_TIMEOUT);
      present(last, 0);
      CHECK(waitPresent(dev, sw, last, 3000000000ull));
      CHECK(waitPresent(dev, sw, last - 1, 0));
      CHECK(waitPresent(dev, sw, first, 0));
      puts("64-bit IDs, zero, gaps, old IDs, infinite + finite success PASS");
      CHECK(vkDeviceWaitIdle(dev));
      // In async mode the target is queued but its image fence cannot
      // complete. The window change must end the wait independently.
      if (!sync)
         present(last + 1, 2);
      VkResult pending = VK_SUCCESS;
      std::thread waiter([&] { pending = waitPresent(dev, sw, last + 1, UINT64_MAX); });
      Sleep(10);
      if (lost) {
         REQUIRE(DestroyWindow(hwnd));
         hwnd = nullptr;
      } else {
         REQUIRE(SetWindowPos(hwnd, nullptr, 0, 0, 420, 300, SWP_NOMOVE | SWP_NOZORDER));
      }
      waiter.join();
      if (!sync) {
         VkSemaphoreSignalInfo release{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, nullptr, gate, 2};
         CHECK(vkSignalSemaphore(dev, &release));
      }
      REQUIRE(pending == (lost ? VK_ERROR_SURFACE_LOST_KHR : VK_ERROR_OUT_OF_DATE_KHR));
      puts(lost ? "surface lost PASS" : "out of date PASS");
   }

   CHECK(vkDeviceWaitIdle(dev));
   vkDestroyFence(dev, acquired, nullptr);
   vkDestroySemaphore(dev, gate, nullptr);
   for (auto s : done) vkDestroySemaphore(dev, s, nullptr);
   vkDestroyCommandPool(dev, pool, nullptr);
   vkDestroySwapchainKHR(dev, sw, nullptr);
   vkDestroyDevice(dev, nullptr);
   vkDestroySurfaceKHR(inst, surface, nullptr);
   vkDestroyInstance(inst, nullptr);
   if (hwnd) DestroyWindow(hwnd);
   if (parent) DestroyWindow(parent);
   puts("present test PASS");
}
