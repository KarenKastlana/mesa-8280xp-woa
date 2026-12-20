/* SC8280XP D3D12/Vulkan buffer sharing and texture transfers. */
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <vulkan/vulkan.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

#define REQUIRE(condition) do { \
   if (!(condition)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); return 1; } \
} while (0)
#define VK_OK(call) do { \
   VkResult result = (call); \
   if (result != VK_SUCCESS) { std::fprintf(stderr, "Line %d: %s = %d\n", __LINE__, #call, result); return 1; } \
} while (0)

struct ScopedHandle {
   HANDLE value = nullptr;
   ~ScopedHandle() { if (value) CloseHandle(value); }
   void close() {
      if (value) CloseHandle(value);
      value = nullptr;
   }
};

static uint32_t pattern(uint32_t index)
{
   return 0x690000ffu ^ (index * 0x9e3779b9u) ^ (index >> 5);
}

static int run_direct_texture(ID3D12Device *d3d, VkPhysicalDevice physical,
                              VkDevice device, uint32_t family,
                              PFN_vkGetMemoryWin32HandlePropertiesKHR properties,
                              uint32_t width, uint32_t height)
{
   const auto handle_type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT;
   D3D12_HEAP_PROPERTIES heap{};
   heap.Type = D3D12_HEAP_TYPE_DEFAULT;
   heap.CreationNodeMask = heap.VisibleNodeMask = 1;
   D3D12_RESOURCE_DESC desc{};
   desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc.Width = width;
   desc.Height = height;
   desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
   desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER |
                D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
   ComPtr<ID3D12Resource> shared;
   REQUIRE(SUCCEEDED(d3d->CreateCommittedResource(&heap,
      D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER,
      &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&shared))));
   ScopedHandle handle;
   REQUIRE(SUCCEEDED(d3d->CreateSharedHandle(shared.Get(), nullptr, GENERIC_ALL,
                                            nullptr, &handle.value)));
   VkMemoryWin32HandlePropertiesKHR handle_props{
      VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
   VK_OK(properties(device, handle_type, handle.value, &handle_props));

   VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
                                            nullptr, handle_type};
   VkImageCreateInfo create{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &external, 0, VK_IMAGE_TYPE_2D,
      VK_FORMAT_R8G8B8A8_UNORM, {width, height, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT,
      VK_IMAGE_TILING_LINEAR, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, VK_IMAGE_LAYOUT_UNDEFINED};
   VkImage image;
   VK_OK(vkCreateImage(device, &create, nullptr, &image));
   const VkImageSubresource subresource{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
   VkSubresourceLayout layout;
   vkGetImageSubresourceLayout(device, image, &subresource, &layout);
   REQUIRE(layout.offset == 0 && layout.rowPitch == ((width * 4 + 127) & ~127u));
   VkMemoryDedicatedRequirements dedicated_req{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
   VkMemoryRequirements2 req{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, &dedicated_req};
   VkImageMemoryRequirementsInfo2 req_info{VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2,
                                           nullptr, image};
   vkGetImageMemoryRequirements2(device, &req_info, &req);
   REQUIRE(dedicated_req.requiresDedicatedAllocation);
   REQUIRE(req.memoryRequirements.memoryTypeBits == handle_props.memoryTypeBits);

   VkPhysicalDeviceMemoryProperties memory_props;
   vkGetPhysicalDeviceMemoryProperties(physical, &memory_props);
   uint32_t import_type = 0;
   while (import_type < memory_props.memoryTypeCount &&
          !(handle_props.memoryTypeBits & (1u << import_type)))
      ++import_type;
   REQUIRE(import_type < memory_props.memoryTypeCount);
   VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
                                           nullptr, image, VK_NULL_HANDLE};
   VkImportMemoryWin32HandleInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
                                           &dedicated, handle_type, handle.value};
   VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &import,
                              req.memoryRequirements.size, import_type};
   VkDeviceMemory imported;
   VK_OK(vkAllocateMemory(device, &alloc, nullptr, &imported));
   VK_OK(vkBindImageMemory(device, image, imported, 0));

   D3D12_RESOURCE_DESC unknown_desc = desc;
   unknown_desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   unknown_desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
   ComPtr<ID3D12Resource> unknown;
   REQUIRE(SUCCEEDED(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED,
      &unknown_desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&unknown))));
   ScopedHandle unknown_handle;
   REQUIRE(SUCCEEDED(d3d->CreateSharedHandle(unknown.Get(), nullptr, GENERIC_ALL,
                                            nullptr, &unknown_handle.value)));
   REQUIRE(properties(device, handle_type, unknown_handle.value, &handle_props) ==
           VK_ERROR_INVALID_EXTERNAL_HANDLE);
   VkDeviceMemory rejected;
   import.handle = unknown_handle.value;
   REQUIRE(vkAllocateMemory(device, &alloc, nullptr, &rejected) == VK_ERROR_INVALID_EXTERNAL_HANDLE);
   import.handle = handle.value;
   for (unsigned mismatch = 0; mismatch < 3; ++mismatch) {
      VkImageCreateInfo wrong = create;
      wrong.extent.width += mismatch == 0;
      wrong.extent.height += mismatch == 1;
      if (mismatch == 2)
         wrong.format = VK_FORMAT_R8G8B8A8_SRGB;
      VK_OK(vkCreateImage(device, &wrong, nullptr, &dedicated.image));
      VkMemoryRequirements wrong_req;
      vkGetImageMemoryRequirements(device, dedicated.image, &wrong_req);
      alloc.allocationSize = wrong_req.size;
      REQUIRE(vkAllocateMemory(device, &alloc, nullptr, &rejected) == VK_ERROR_INVALID_EXTERNAL_HANDLE);
      vkDestroyImage(device, dedicated.image, nullptr);
   }
   VkImage rejected_image;
   create.tiling = VK_IMAGE_TILING_OPTIMAL;
   REQUIRE(vkCreateImage(device, &create, nullptr, &rejected_image) == VK_ERROR_INVALID_EXTERNAL_HANDLE);
   handle.close();
   std::puts("Rejected UNKNOWN layout, mismatched extent/format and optimal Vulkan tiling");

   // Private host endpoints supply and verify pixels. Only the texture is shared.
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
   d3d->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, nullptr);
   const UINT row_pitch = footprint.Footprint.RowPitch;
   const D3D12_RANGE data_range{0, SIZE_T(row_pitch) * height};
   const D3D12_RANGE no_reads{0, 0};
   D3D12_RESOURCE_DESC buffer{};
   buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   buffer.Width = data_range.End;
   buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = buffer.SampleDesc.Count = 1;
   buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   ComPtr<ID3D12Resource> upload, readback;
   heap.Type = D3D12_HEAP_TYPE_UPLOAD;
   REQUIRE(SUCCEEDED(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
      D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload))));
   heap.Type = D3D12_HEAP_TYPE_READBACK;
   REQUIRE(SUCCEEDED(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
      D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback))));
   void *mapped;
   REQUIRE(SUCCEEDED(upload->Map(0, &no_reads, &mapped)));
   auto words = static_cast<uint32_t *>(mapped);
   for (uint32_t y = 0; y < height; ++y)
      for (uint32_t x = 0; x < width; ++x)
         words[y * (row_pitch / 4) + x] = pattern(y * width + x);
   upload->Unmap(0, &data_range);

   ComPtr<ID3D12CommandQueue> d3d_queue;
   ComPtr<ID3D12CommandAllocator> allocator;
   ComPtr<ID3D12GraphicsCommandList> list;
   ComPtr<ID3D12Fence> fence;
   ScopedHandle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
   D3D12_COMMAND_QUEUE_DESC queue_desc{};
   REQUIRE(event.value);
   REQUIRE(SUCCEEDED(d3d->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&d3d_queue))));
   REQUIRE(SUCCEEDED(d3d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                               IID_PPV_ARGS(&allocator))));
   REQUIRE(SUCCEEDED(d3d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(),
                                            nullptr, IID_PPV_ARGS(&list))));
   REQUIRE(SUCCEEDED(d3d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))));
   const auto transition = [&](D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
      D3D12_RESOURCE_BARRIER barrier{};
      barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      barrier.Transition = {shared.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
      list->ResourceBarrier(1, &barrier);
   };
   const auto submit_d3d = [&](uint64_t value) -> int {
      REQUIRE(SUCCEEDED(list->Close()));
      ID3D12CommandList *commands[] = {list.Get()};
      d3d_queue->ExecuteCommandLists(1, commands);
      REQUIRE(SUCCEEDED(d3d_queue->Signal(fence.Get(), value)));
      REQUIRE(SUCCEEDED(fence->SetEventOnCompletion(value, event.value)));
      REQUIRE(WaitForSingleObject(event.value, 5000) == WAIT_OBJECT_0 &&
              fence->GetCompletedValue() == value);
      return 0;
   };
   D3D12_TEXTURE_COPY_LOCATION texture_location{};
   texture_location.pResource = shared.Get();
   texture_location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   D3D12_TEXTURE_COPY_LOCATION buffer_location{};
   buffer_location.pResource = upload.Get();
   buffer_location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   buffer_location.PlacedFootprint = footprint;
   transition(D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
   list->CopyTextureRegion(&texture_location, 0, 0, 0, &buffer_location, nullptr);
   transition(D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
   if (int result = submit_d3d(1))
      return result;

   const VkDeviceSize size = VkDeviceSize(width) * height * 4;
   VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size,
                                   VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE};
   VkBuffer destination;
   VK_OK(vkCreateBuffer(device, &buffer_info, nullptr, &destination));
   VkMemoryRequirements buffer_req;
   vkGetBufferMemoryRequirements(device, destination, &buffer_req);
   const auto cpu_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
   uint32_t cpu_type = 0;
   while (cpu_type < memory_props.memoryTypeCount &&
          (!(buffer_req.memoryTypeBits & (1u << cpu_type)) ||
           (memory_props.memoryTypes[cpu_type].propertyFlags & cpu_flags) != cpu_flags))
      ++cpu_type;
   REQUIRE(cpu_type < memory_props.memoryTypeCount);
   VkMemoryAllocateInfo readback_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr,
                                       buffer_req.size, cpu_type};
   VkDeviceMemory vk_readback;
   VK_OK(vkAllocateMemory(device, &readback_alloc, nullptr, &vk_readback));
   VK_OK(vkBindBufferMemory(device, destination, vk_readback, 0));

   VkCommandPool pool;
   VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, family};
   VK_OK(vkCreateCommandPool(device, &pool_info, nullptr, &pool));
   VkCommandBuffer cb;
   VkCommandBufferAllocateInfo cb_alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                         nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
   VK_OK(vkAllocateCommandBuffers(device, &cb_alloc, &cb));
   VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   VK_OK(vkBeginCommandBuffer(cb, &begin));
   const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
   const auto image_barrier = [&](VkPipelineStageFlags src, VkPipelineStageFlags dst,
                                  VkAccessFlags before, VkAccessFlags after,
                                  uint32_t src_family, uint32_t dst_family) {
      VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, before, after,
         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, src_family, dst_family, image, range};
      vkCmdPipelineBarrier(cb, src, dst, 0, 0, nullptr, 0, nullptr, 1, &barrier);
   };
   image_barrier(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                 0, VK_ACCESS_TRANSFER_READ_BIT, VK_QUEUE_FAMILY_EXTERNAL, family);
   const VkBufferImageCopy copy{
      0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {width, height, 1}};
   vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_GENERAL, destination, 1, &copy);
   image_barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                 VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                 VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED);
   const VkClearColorValue color{{0.2f, 0.4f, 0.6f, 1.0f}};
   vkCmdClearColorImage(cb, image, VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
   image_barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                 VK_ACCESS_TRANSFER_WRITE_BIT, 0, family, VK_QUEUE_FAMILY_EXTERNAL);
   VkBufferMemoryBarrier visibility{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
      VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT,
      VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, destination, 0, size};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                        0, 0, nullptr, 1, &visibility, 0, nullptr);
   VK_OK(vkEndCommandBuffer(cb));
   VkQueue queue;
   vkGetDeviceQueue(device, family, 0, &queue);
   VkFence done;
   VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VK_OK(vkCreateFence(device, &fence_info, nullptr, &done));
   VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cb, 0, nullptr};
   VK_OK(vkQueueSubmit(queue, 1, &submit, done));
   VK_OK(vkWaitForFences(device, 1, &done, VK_TRUE, 10000000000ULL));
   VK_OK(vkMapMemory(device, vk_readback, 0, size, 0, &mapped));
   words = static_cast<uint32_t *>(mapped);
   for (uint32_t i = 0; i < width * height; ++i) {
      if (words[i] != pattern(i)) {
         std::fprintf(stderr, "D3D12 to Vulkan mismatch at (%u,%u): %08x expected %08x\n",
                      i % width, i / width, words[i], pattern(i));
         return 1;
      }
   }
   vkUnmapMemory(device, vk_readback);
   std::printf("D3D12 to Vulkan direct PASS: %ux%u, %u pixels, image pitch=%llu\n",
               width, height, width * height, static_cast<unsigned long long>(layout.rowPitch));

   REQUIRE(SUCCEEDED(allocator->Reset()));
   REQUIRE(SUCCEEDED(list->Reset(allocator.Get(), nullptr)));
   buffer_location.pResource = readback.Get();
   transition(D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
   list->CopyTextureRegion(&buffer_location, 0, 0, 0, &texture_location, nullptr);
   transition(D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
   if (int result = submit_d3d(2))
      return result;
   REQUIRE(SUCCEEDED(readback->Map(0, &data_range, &mapped)));
   words = static_cast<uint32_t *>(mapped);
   for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
         const uint32_t actual = words[y * (row_pitch / 4) + x];
         if (actual != 0xff996633u) {
            std::fprintf(stderr, "Vulkan to D3D12 mismatch at (%u,%u): %08x expected ff996633\n",
                         x, y, actual);
            return 1;
         }
      }
   }
   readback->Unmap(0, &no_reads);
   std::printf("Vulkan to D3D12 direct PASS: %ux%u, %u pixels, D3D12 readback pitch=%u\n",
               width, height, width * height, row_pitch);

   vkDestroyFence(device, done, nullptr);
   vkDestroyCommandPool(device, pool, nullptr);
   vkDestroyBuffer(device, destination, nullptr);
   vkFreeMemory(device, vk_readback, nullptr);
   vkDestroyImage(device, image, nullptr);
   vkFreeMemory(device, imported, nullptr);
   return 0;
}

static int run_consumer(VkDevice device, uint32_t family, VkSemaphore semaphore,
                        ScopedHandle &memory, HANDLE ready, const wchar_t *path,
                        ComPtr<ID3D12Resource> &resource)
{
   HANDLE exported = nullptr;
   auto get_semaphore_handle = reinterpret_cast<PFN_vkGetSemaphoreWin32HandleKHR>(
      vkGetDeviceProcAddr(device, "vkGetSemaphoreWin32HandleKHR"));
   REQUIRE(get_semaphore_handle);
   VkSemaphoreGetWin32HandleInfoKHR get{VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR,
      nullptr, semaphore, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT};
   VK_OK(get_semaphore_handle(device, &get, &exported));
   ScopedHandle fence_handle{exported};
   ScopedHandle child_memory, child_fence, child_ready;
   auto duplicate = [](HANDLE input, ScopedHandle &out) {
      return DuplicateHandle(GetCurrentProcess(), input, GetCurrentProcess(), &out.value,
                             0, TRUE, DUPLICATE_SAME_ACCESS);
   };
   REQUIRE(duplicate(memory.value, child_memory));
   REQUIRE(duplicate(fence_handle.value, child_fence));
   REQUIRE(duplicate(ready, child_ready));

   wchar_t self[MAX_PATH];
   if (!path) {
      const DWORD length = GetModuleFileNameW(nullptr, self, MAX_PATH);
      REQUIRE(length && length < MAX_PATH);
      path = self;
   }
   std::wstring command = L"\"" + std::wstring(path) + L"\" --child " +
      std::to_wstring(reinterpret_cast<uintptr_t>(child_memory.value)) + L" " +
      std::to_wstring(reinterpret_cast<uintptr_t>(child_fence.value)) + L" " +
      std::to_wstring(reinterpret_cast<uintptr_t>(child_ready.value));
   HANDLE inherited[] = {child_memory.value, child_fence.value, child_ready.value};
   SIZE_T bytes = 0;
   InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
   REQUIRE(bytes);
   std::vector<unsigned char> storage(bytes);
   auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
   REQUIRE(InitializeProcThreadAttributeList(attributes, 1, 0, &bytes));
   STARTUPINFOEXW startup{};
   startup.StartupInfo.cb = sizeof(startup);
   startup.lpAttributeList = attributes;
   PROCESS_INFORMATION process{};
   const BOOL listed = UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                 inherited, sizeof(inherited), nullptr, nullptr);
   const BOOL started = listed &&
      CreateProcessW(path, &command[0], nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT,
                     nullptr, nullptr, &startup.StartupInfo, &process);
   DeleteProcThreadAttributeList(attributes);
   REQUIRE(started);
   ScopedHandle worker{process.hProcess}, thread{process.hThread};
   child_memory.close();
   child_fence.close();
   child_ready.close();
   memory.close();
   fence_handle.close();
   resource.Reset();
   std::printf("Producer PID %lu launched consumer PID %lu and closed its exported handles\n",
               GetCurrentProcessId(), process.dwProcessId);
   HANDLE awaiting[] = {ready, worker.value};
   const auto ready_status = WaitForMultipleObjects(2, awaiting, FALSE, 15000);
   if (ready_status != WAIT_OBJECT_0) {
      DWORD exit_code = STILL_ACTIVE;
      GetExitCodeProcess(worker.value, &exit_code);
      std::fprintf(stderr, "Consumer did not acknowledge imports: wait=%lu exit=%lu\n",
                   ready_status, exit_code);
      if (exit_code == STILL_ACTIVE)
         TerminateProcess(worker.value, 1);
      return 1;
   }
   VkQueue queue;
   vkGetDeviceQueue(device, family, 0, &queue);
   const uint64_t one = 1;
   VkTimelineSemaphoreSubmitInfo values{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
                                         nullptr, 0, nullptr, 1, &one};
   VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, &values,
                        0, nullptr, nullptr, 0, nullptr, 1, &semaphore};
   VK_OK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   if (WaitForSingleObject(worker.value, 15000) != WAIT_OBJECT_0) {
      TerminateProcess(worker.value, 1);
      std::fputs("Consumer timed out after timeline signal\n", stderr);
      return 1;
   }
   DWORD exit_code;
   REQUIRE(GetExitCodeProcess(worker.value, &exit_code) && exit_code == 0);
   VK_OK(vkQueueWaitIdle(queue));
   std::puts("Cross-process imported buffer and GPU timeline wait PASS");
   return 0;
}

int wmain(int argc, wchar_t **argv)
{
   const bool child = argc == 5 && !std::wcscmp(argv[1], L"--child");
   const bool cross_process = (argc == 2 || argc == 3) &&
                              !std::wcscmp(argv[1], L"--cross-process");
   bool padded = false, texture = false, direct_texture = false;
   for (int i = 1; i < argc && !child && !cross_process; ++i) {
      if (!std::wcscmp(argv[i], L"--padded"))
         padded = true;
      else if (!std::wcscmp(argv[i], L"--texture"))
         texture = true;
      else if (!std::wcscmp(argv[i], L"--direct-texture"))
         direct_texture = true;
      else {
         std::fprintf(stderr, "Unknown argument: %ls\n", argv[i]);
         return 1;
      }
   }
   REQUIRE(!(texture && direct_texture));
   const bool roundtrip = !child && !cross_process && (texture || !padded);
   const uint32_t roundtrip_value = texture ? 0xff996633u : 0xa690bfc3u;
   const uint32_t width = padded ? 130 : 1920;
   const uint32_t height = padded ? 89 : 1080;
   uint32_t row_words = padded ? 192 : 1920;
   VkDeviceSize size = VkDeviceSize(row_words) * height * 4;
   VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
   app.apiVersion = VK_API_VERSION_1_3;
   VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &app};
   VkInstance instance;
   VK_OK(vkCreateInstance(&instance_info, nullptr, &instance));
   uint32_t count = 1;
   VkPhysicalDevice physical;
   VK_OK(vkEnumeratePhysicalDevices(instance, &count, &physical));
   REQUIRE(count == 1);
   VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
   VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
   vkGetPhysicalDeviceProperties2(physical, &props);
   std::printf("%s\n", props.properties.deviceName);
   REQUIRE(std::strstr(props.properties.deviceName, "Turnip") && id.deviceLUIDValid);

   const auto handle_type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT;
   VkPhysicalDeviceExternalBufferInfo query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO,
                                             nullptr, 0, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, handle_type};
   VkExternalBufferProperties caps{VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
   vkGetPhysicalDeviceExternalBufferProperties(physical, &query, &caps);
   REQUIRE(caps.externalMemoryProperties.externalMemoryFeatures ==
           (VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT | VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT));
   REQUIRE(caps.externalMemoryProperties.compatibleHandleTypes == handle_type);
   REQUIRE(caps.externalMemoryProperties.exportFromImportedHandleTypes == 0);
   query.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
   vkGetPhysicalDeviceExternalBufferProperties(physical, &query, &caps);
   REQUIRE(caps.externalMemoryProperties.externalMemoryFeatures == 0);
   VkPhysicalDeviceExternalImageFormatInfo external_image{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO, nullptr, handle_type};
   VkPhysicalDeviceImageFormatInfo2 image_info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
      &external_image, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
      VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0};
   VkExternalImageFormatProperties external_image_caps{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
   VkImageFormatProperties2 image_caps{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &external_image_caps};
   REQUIRE(vkGetPhysicalDeviceImageFormatProperties2(physical, &image_info, &image_caps) ==
           VK_ERROR_FORMAT_NOT_SUPPORTED);
   if (direct_texture) {
      image_info.tiling = VK_IMAGE_TILING_LINEAR;
      image_info.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
      for (VkFormat format : {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB,
                              VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB}) {
         image_info.format = format;
         VK_OK(vkGetPhysicalDeviceImageFormatProperties2(physical, &image_info, &image_caps));
         REQUIRE(external_image_caps.externalMemoryProperties.externalMemoryFeatures ==
                 (VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT | VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT));
         REQUIRE(external_image_caps.externalMemoryProperties.compatibleHandleTypes == handle_type);
         REQUIRE(external_image_caps.externalMemoryProperties.exportFromImportedHandleTypes == 0);
         REQUIRE(image_caps.imageFormatProperties.maxMipLevels == 1 &&
                 image_caps.imageFormatProperties.maxArrayLayers == 1 &&
                 image_caps.imageFormatProperties.sampleCounts == VK_SAMPLE_COUNT_1_BIT);
      }
   }

   vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
   std::vector<VkQueueFamilyProperties> families(count);
   vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
   uint32_t family = 0;
   while (family < count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
      ++family;
   REQUIRE(family < count);
   const float priority = 1;
   VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, family, 1, &priority};
   const char *extensions[] = {VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
                               VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
   VkPhysicalDeviceTimelineSemaphoreFeatures timeline_feature{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, nullptr, VK_TRUE};
   VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      child || cross_process ? &timeline_feature : nullptr, 0, 1, &queue_info, 0, nullptr,
      child || cross_process ? 2u : 1u, extensions};
   VkDevice device;
   VK_OK(vkCreateDevice(physical, &device_info, nullptr, &device));
   auto properties = reinterpret_cast<PFN_vkGetMemoryWin32HandlePropertiesKHR>(
      vkGetDeviceProcAddr(device, "vkGetMemoryWin32HandlePropertiesKHR"));
   REQUIRE(properties && vkGetDeviceProcAddr(device, "vkGetMemoryWin32HandleKHR"));

   ComPtr<ID3D12Device> d3d;
   D3D12_RESOURCE_DESC buffer{};
   D3D12_HEAP_PROPERTIES heap{};
   ComPtr<ID3D12Resource> upload, shared, d3d_texture;
   const D3D12_RANGE no_reads{0, 0};
   D3D12_RANGE written{};
   ComPtr<ID3D12CommandQueue> d3d_queue;
   ComPtr<ID3D12CommandAllocator> allocator;
   ComPtr<ID3D12GraphicsCommandList> list;
   ComPtr<ID3D12Fence> fence;
   D3D12_RESOURCE_BARRIER transition{};
   D3D12_TEXTURE_COPY_LOCATION d3d_image_location{};
   D3D12_TEXTURE_COPY_LOCATION d3d_buffer_location{};
   ScopedHandle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
   ID3D12CommandList *commands[1]{};
   ScopedHandle shared_handle;
   ScopedHandle child_fence, ready;
   if (child) {
      auto parse_handle = [](const wchar_t *text) {
         wchar_t *end = nullptr;
         const auto value = std::wcstoull(text, &end, 10);
         return end != text && !*end && value <= UINTPTR_MAX
            ? reinterpret_cast<HANDLE>(static_cast<uintptr_t>(value)) : nullptr;
      };
      shared_handle.value = parse_handle(argv[2]);
      child_fence.value = parse_handle(argv[3]);
      ready.value = parse_handle(argv[4]);
      REQUIRE(shared_handle.value && child_fence.value && ready.value);
   } else {
      LUID luid;
      std::memcpy(&luid, id.deviceLUID, sizeof(luid));
      ComPtr<IDXGIFactory4> factory;
      ComPtr<IDXGIAdapter1> adapter;
      REQUIRE(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))));
      REQUIRE(SUCCEEDED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter))));
      REQUIRE(SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d3d))));
      if (direct_texture) {
         const int result = run_direct_texture(d3d.Get(), physical, device, family, properties, width, height);
         vkDestroyDevice(device, nullptr);
         vkDestroyInstance(instance, nullptr);
         return result;
      }

      D3D12_RESOURCE_DESC texture_desc{};
      D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
      if (texture) {
         D3D12_FEATURE_DATA_D3D12_OPTIONS capabilities{};
         REQUIRE(SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS,
                                                   &capabilities, sizeof(capabilities))));
         std::printf("D3D12 row-major cross-adapter=%d standard 64 KiB swizzle=%d\n",
                     capabilities.CrossAdapterRowMajorTextureSupported,
                     capabilities.StandardSwizzle64KBSupported);
         texture_desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
         texture_desc.Width = width;
         texture_desc.Height = height;
         texture_desc.DepthOrArraySize = texture_desc.MipLevels = texture_desc.SampleDesc.Count = 1;
         texture_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
         texture_desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
         UINT64 required_bytes = 0;
         d3d->GetCopyableFootprints(&texture_desc, 0, 1, 0, &footprint, nullptr,
                                    nullptr, &required_bytes);
         REQUIRE(footprint.Offset == 0 && footprint.Footprint.RowPitch >= width * 4);
         REQUIRE(footprint.Footprint.RowPitch % 4 == 0);
         row_words = footprint.Footprint.RowPitch / 4;
         size = VkDeviceSize(footprint.Footprint.RowPitch) * height;
         REQUIRE(required_bytes > 0 && required_bytes <= size);
      }

      buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
      buffer.Width = size;
      buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = buffer.SampleDesc.Count = 1;
      buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
      heap.CreationNodeMask = heap.VisibleNodeMask = 1;
      heap.Type = D3D12_HEAP_TYPE_UPLOAD;
      REQUIRE(SUCCEEDED(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
         D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload))));
      heap.Type = D3D12_HEAP_TYPE_DEFAULT;
      REQUIRE(SUCCEEDED(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &buffer,
         D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&shared))));
      if (texture) {
         REQUIRE(SUCCEEDED(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED,
            &texture_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&d3d_texture))));
         ScopedHandle image_handle;
         REQUIRE(SUCCEEDED(d3d->CreateSharedHandle(d3d_texture.Get(), nullptr, GENERIC_ALL,
                                                  nullptr, &image_handle.value)));
         VkMemoryWin32HandlePropertiesKHR image_handle_props{
            VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
         REQUIRE(properties(device, handle_type, image_handle.value, &image_handle_props) ==
                 VK_ERROR_INVALID_EXTERNAL_HANDLE);
      }
      uint32_t *write = nullptr;
      REQUIRE(SUCCEEDED(upload->Map(0, &no_reads, reinterpret_cast<void **>(&write))));
      for (uint32_t i = 0; i < size / 4; ++i)
         write[i] = pattern(i);
      written.End = static_cast<SIZE_T>(size);
      upload->Unmap(0, &written);
      D3D12_COMMAND_QUEUE_DESC queue_desc{};
      REQUIRE(SUCCEEDED(d3d->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&d3d_queue))));
      REQUIRE(SUCCEEDED(d3d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))));
      REQUIRE(SUCCEEDED(d3d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(),
                                               nullptr, IID_PPV_ARGS(&list))));
      transition.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      if (texture) {
         d3d_image_location.pResource = d3d_texture.Get();
         d3d_image_location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         d3d_buffer_location.pResource = upload.Get();
         d3d_buffer_location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         d3d_buffer_location.PlacedFootprint = footprint;
         list->CopyTextureRegion(&d3d_image_location, 0, 0, 0, &d3d_buffer_location, nullptr);
         transition.Transition = {d3d_texture.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                  D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE};
         list->ResourceBarrier(1, &transition);
         d3d_buffer_location.pResource = shared.Get();
         list->CopyTextureRegion(&d3d_buffer_location, 0, 0, 0, &d3d_image_location, nullptr);
      } else {
         list->CopyBufferRegion(shared.Get(), 0, upload.Get(), 0, size);
      }
      transition.Transition = {shared.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                               D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON};
      list->ResourceBarrier(1, &transition);
      REQUIRE(SUCCEEDED(list->Close()));
      REQUIRE(SUCCEEDED(d3d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))));
      REQUIRE(event.value);
      commands[0] = list.Get();
      d3d_queue->ExecuteCommandLists(1, commands);
      REQUIRE(SUCCEEDED(d3d_queue->Signal(fence.Get(), 1)));
      REQUIRE(SUCCEEDED(fence->SetEventOnCompletion(1, event.value)));
      REQUIRE(WaitForSingleObject(event.value, 5000) == WAIT_OBJECT_0 && fence->GetCompletedValue() == 1);

      REQUIRE(SUCCEEDED(d3d->CreateSharedHandle(shared.Get(), nullptr, GENERIC_ALL,
                                               nullptr, &shared_handle.value)));
   }
   VkSemaphore semaphore = VK_NULL_HANDLE;
   if (child || cross_process) {
      VkSemaphoreTypeCreateInfo timeline{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                         nullptr, VK_SEMAPHORE_TYPE_TIMELINE, 0};
      VkExportSemaphoreCreateInfo export_info{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
         &timeline, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT};
      VkSemaphoreCreateInfo semaphore_info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
         cross_process ? static_cast<const void *>(&export_info) : &timeline};
      VK_OK(vkCreateSemaphore(device, &semaphore_info, nullptr, &semaphore));
   }
   if (cross_process) {
      ready.value = CreateEventW(nullptr, FALSE, FALSE, nullptr);
      REQUIRE(ready.value);
      const int result = run_consumer(device, family, semaphore, shared_handle, ready.value,
                                      argc == 3 ? argv[2] : nullptr, shared);
      vkDestroySemaphore(device, semaphore, nullptr);
      vkDestroyDevice(device, nullptr);
      vkDestroyInstance(instance, nullptr);
      return result;
   }
   VkMemoryWin32HandlePropertiesKHR handle_props{VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
   REQUIRE(properties(device, handle_type, event.value, &handle_props) == VK_ERROR_INVALID_EXTERNAL_HANDLE);
   VK_OK(properties(device, handle_type, shared_handle.value, &handle_props));
   VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
                                               nullptr, handle_type};
   VkBufferCreateInfo create{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &external, 0, size,
                              VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_SHARING_MODE_EXCLUSIVE};
   if (roundtrip)
      create.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   VkBuffer source, destination;
   VK_OK(vkCreateBuffer(device, &create, nullptr, &source));
   VkMemoryDedicatedRequirements dedicated_req{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
   VkMemoryRequirements2 reqs{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, &dedicated_req};
   VkBufferMemoryRequirementsInfo2 req_info{VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2, nullptr, source};
   vkGetBufferMemoryRequirements2(device, &req_info, &reqs);
   REQUIRE(dedicated_req.requiresDedicatedAllocation && dedicated_req.prefersDedicatedAllocation);
   const uint32_t type_mask = reqs.memoryRequirements.memoryTypeBits & handle_props.memoryTypeBits;
   REQUIRE(type_mask && type_mask == reqs.memoryRequirements.memoryTypeBits);
   VkPhysicalDeviceMemoryProperties memory_props;
   vkGetPhysicalDeviceMemoryProperties(physical, &memory_props);
   uint32_t import_type = 0;
   while (!(type_mask & (1u << import_type))) ++import_type;
   REQUIRE(memory_props.memoryTypes[import_type].propertyFlags == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
                                             nullptr, VK_NULL_HANDLE, source};
   VkImportMemoryWin32HandleInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
                                            &dedicated, handle_type, shared_handle.value, nullptr};
   VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &import, 0, import_type};
   VkDeviceMemory memory;
   VK_OK(vkAllocateMemory(device, &alloc, nullptr, &memory));
   REQUIRE(CloseHandle(shared_handle.value));
   shared_handle.value = nullptr;
   if (!roundtrip)
      shared.Reset();
   VK_OK(vkBindBufferMemory(device, source, memory, 0));
   const uint64_t wait_value = 1;
   if (child) {
      auto import_semaphore = reinterpret_cast<PFN_vkImportSemaphoreWin32HandleKHR>(
         vkGetDeviceProcAddr(device, "vkImportSemaphoreWin32HandleKHR"));
      REQUIRE(import_semaphore);
      VkImportSemaphoreWin32HandleInfoKHR fence_import{
         VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR, nullptr, semaphore,
         0, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, child_fence.value, nullptr};
      VK_OK(import_semaphore(device, &fence_import));
      child_fence.close();
      VkSemaphoreWaitInfo initial_wait{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
         nullptr, 0, 1, &semaphore, &wait_value};
      REQUIRE(vkWaitSemaphores(device, &initial_wait, 0) == VK_TIMEOUT);
   }

   create.pNext = nullptr;
   create.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   VK_OK(vkCreateBuffer(device, &create, nullptr, &destination));
   VkMemoryRequirements dst_req;
   vkGetBufferMemoryRequirements(device, destination, &dst_req);
   uint32_t cpu_type = 0;
   const auto cpu_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
   while (cpu_type < memory_props.memoryTypeCount &&
          (!(dst_req.memoryTypeBits & (1u << cpu_type)) ||
           (memory_props.memoryTypes[cpu_type].propertyFlags & cpu_flags) != cpu_flags))
      ++cpu_type;
   REQUIRE(cpu_type < memory_props.memoryTypeCount);
   alloc.pNext = nullptr;
   alloc.allocationSize = dst_req.size;
   alloc.memoryTypeIndex = cpu_type;
   VkDeviceMemory readback;
   VK_OK(vkAllocateMemory(device, &alloc, nullptr, &readback));
   VK_OK(vkBindBufferMemory(device, destination, readback, 0));

   VkImage image = VK_NULL_HANDLE;
   VkDeviceMemory image_memory = VK_NULL_HANDLE;
   const VkImageSubresourceRange color_range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
   const VkBufferImageCopy image_copy{
      0, row_words, height, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {width, height, 1}};
   if (texture) {
      VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D,
         VK_FORMAT_R8G8B8A8_UNORM, {width, height, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT,
         VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
         VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, VK_IMAGE_LAYOUT_UNDEFINED};
      VK_OK(vkCreateImage(device, &info, nullptr, &image));
      VkMemoryRequirements image_req;
      vkGetImageMemoryRequirements(device, image, &image_req);
      uint32_t image_type = 0;
      while (image_type < memory_props.memoryTypeCount &&
             (!(image_req.memoryTypeBits & (1u << image_type)) ||
              !(memory_props.memoryTypes[image_type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
         ++image_type;
      REQUIRE(image_type < memory_props.memoryTypeCount);
      VkMemoryAllocateInfo image_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr,
                                        image_req.size, image_type};
      VK_OK(vkAllocateMemory(device, &image_alloc, nullptr, &image_memory));
      VK_OK(vkBindImageMemory(device, image, image_memory, 0));
   }

   VkCommandPool pool;
   VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, family};
   VK_OK(vkCreateCommandPool(device, &pool_info, nullptr, &pool));
   VkCommandBuffer cb;
   VkCommandBufferAllocateInfo cb_alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                          nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
   VK_OK(vkAllocateCommandBuffers(device, &cb_alloc, &cb));
   VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   VK_OK(vkBeginCommandBuffer(cb, &begin));
   VkBufferMemoryBarrier acquire{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
      0, VK_ACCESS_TRANSFER_READ_BIT, VK_QUEUE_FAMILY_EXTERNAL, family, source, 0, size};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        0, 0, nullptr, 1, &acquire, 0, nullptr);
   VkBufferCopy region{0, 0, size};
   const auto image_barrier = [&](VkImageLayout old_layout, VkImageLayout new_layout,
                                  VkAccessFlags before, VkAccessFlags after) {
      VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, before, after,
         old_layout, new_layout, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, color_range};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0, 0, nullptr, 0, nullptr, 1, &barrier);
   };
   if (texture) {
      image_barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    0, VK_ACCESS_TRANSFER_WRITE_BIT);
      vkCmdCopyBufferToImage(cb, source, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &image_copy);
      image_barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
      vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destination, 1, &image_copy);
   } else {
      vkCmdCopyBuffer(cb, source, destination, 1, &region);
   }
   if (roundtrip) {
      VkBufferMemoryBarrier before_write{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
         VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
         VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, source, 0, size};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0, 0, nullptr, 1, &before_write, 0, nullptr);
      if (texture) {
         image_barrier(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
         VkClearColorValue color{{0.2f, 0.4f, 0.6f, 1.0f}};
         vkCmdClearColorImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &color_range);
         image_barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
         vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, source, 1, &image_copy);
      } else {
         vkCmdFillBuffer(cb, source, 0, size, roundtrip_value);
      }
      VkBufferMemoryBarrier release{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
         VK_ACCESS_TRANSFER_WRITE_BIT, 0, family, VK_QUEUE_FAMILY_EXTERNAL, source, 0, size};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                           0, 0, nullptr, 1, &release, 0, nullptr);
   }
   VkBufferMemoryBarrier visibility{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
      VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT,
      VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, destination, 0, size};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                        0, 0, nullptr, 1, &visibility, 0, nullptr);
   VK_OK(vkEndCommandBuffer(cb));
   VkQueue queue;
   vkGetDeviceQueue(device, family, 0, &queue);
   VkFence done;
   VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VK_OK(vkCreateFence(device, &fence_info, nullptr, &done));
   VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr,
                        nullptr, 1, &cb, 0, nullptr};
   const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   VkTimelineSemaphoreSubmitInfo wait_values{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
                                               nullptr, 1, &wait_value, 0, nullptr};
   if (child) {
      submit.pNext = &wait_values;
      submit.waitSemaphoreCount = 1;
      submit.pWaitSemaphores = &semaphore;
      submit.pWaitDstStageMask = &wait_stage;
   }
   VK_OK(vkQueueSubmit(queue, 1, &submit, done));
   if (child) {
      REQUIRE(vkGetFenceStatus(device, done) == VK_NOT_READY);
      REQUIRE(SetEvent(ready.value));
   }
   VK_OK(vkWaitForFences(device, 1, &done, VK_TRUE, 10000000000ULL));
   void *mapped;
   VK_OK(vkMapMemory(device, readback, 0, size, 0, &mapped));
   auto words = static_cast<const uint32_t *>(mapped);
   for (uint32_t i = 0; i < size / 4; ++i) {
      if (texture && i % row_words >= width)
         continue;
      if (words[i] != pattern(i)) {
         std::fprintf(stderr, "Mismatch at word %u: got %08x expected %08x\n",
                      i, words[i], pattern(i));
         return 1;
      }
   }
   if (texture)
      std::printf("D3D12 to Vulkan image readback PASS: %ux%u RGBA8 pitch=%u\n",
                  width, height, row_words * 4);
   else
      std::printf("D3D12 to Vulkan GPU shared-buffer readback PASS: %llu bytes\n",
                  static_cast<unsigned long long>(size));
   vkUnmapMemory(device, readback);

   if (roundtrip) {
      ComPtr<ID3D12Resource> reverse_readback;
      heap.Type = D3D12_HEAP_TYPE_READBACK;
      REQUIRE(SUCCEEDED(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
         D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&reverse_readback))));
      REQUIRE(SUCCEEDED(allocator->Reset()));
      REQUIRE(SUCCEEDED(list->Reset(allocator.Get(), nullptr)));
      if (texture) {
         transition.Transition = {d3d_texture.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                  D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST};
         list->ResourceBarrier(1, &transition);
         d3d_buffer_location.pResource = shared.Get();
         list->CopyTextureRegion(&d3d_image_location, 0, 0, 0, &d3d_buffer_location, nullptr);
         transition.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
         transition.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
         list->ResourceBarrier(1, &transition);
         d3d_buffer_location.pResource = reverse_readback.Get();
         list->CopyTextureRegion(&d3d_buffer_location, 0, 0, 0, &d3d_image_location, nullptr);
      } else {
         list->CopyBufferRegion(reverse_readback.Get(), 0, shared.Get(), 0, size);
      }
      REQUIRE(SUCCEEDED(list->Close()));
      d3d_queue->ExecuteCommandLists(1, commands);
      REQUIRE(SUCCEEDED(d3d_queue->Signal(fence.Get(), 2)));
      REQUIRE(SUCCEEDED(fence->SetEventOnCompletion(2, event.value)));
      REQUIRE(WaitForSingleObject(event.value, 5000) == WAIT_OBJECT_0 &&
              fence->GetCompletedValue() == 2);
      REQUIRE(SUCCEEDED(reverse_readback->Map(0, &written, &mapped)));
      words = static_cast<const uint32_t *>(mapped);
      for (uint32_t i = 0; i < size / 4; ++i) {
         if (texture && i % row_words >= width)
            continue;
         if (words[i] != roundtrip_value) {
            std::fprintf(stderr, "Reverse mismatch at word %u: got %08x expected %08x\n",
                         i, words[i], roundtrip_value);
            return 1;
         }
      }
      reverse_readback->Unmap(0, &no_reads);
      if (texture)
         std::printf("Vulkan to D3D12 texture readback PASS: %ux%u RGBA8 pitch=%u\n",
                     width, height, row_words * 4);
      else
         std::puts("Vulkan to D3D12 GPU shared-buffer readback PASS");
   }
   vkDestroyFence(device, done, nullptr);
   if (semaphore)
      vkDestroySemaphore(device, semaphore, nullptr);
   vkDestroyCommandPool(device, pool, nullptr);
   if (image) {
      vkDestroyImage(device, image, nullptr);
      vkFreeMemory(device, image_memory, nullptr);
   }
   vkDestroyBuffer(device, destination, nullptr);
   vkDestroyBuffer(device, source, nullptr);
   vkFreeMemory(device, readback, nullptr);
   vkFreeMemory(device, memory, nullptr);
   vkDestroyDevice(device, nullptr);
   vkDestroyInstance(instance, nullptr);
}
