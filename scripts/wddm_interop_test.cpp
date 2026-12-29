/* Two logical devices on one Turnip adapter. Link to the Vulkan loader. */
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <vulkan/vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define VK_OK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { \
   fprintf(stderr, "line %d: %s returned %d\n", __LINE__, #x, r_); exit(1); } } while (0)

constexpr auto opaque = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr auto host = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
constexpr auto format = VK_FORMAT_R8G8B8A8_UNORM;
static unsigned width = 130, height = 89, bytes = width * height * 4;
constexpr VkBufferUsageFlags transfers = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
constexpr VkImageUsageFlags imageUsage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
constexpr VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
static VkPhysicalDevice physical;
static VkPhysicalDeviceMemoryProperties memory;
static uint32_t family;

static unsigned choose(uint32_t bits, VkMemoryPropertyFlags props = 0)
{
   for (unsigned i = 0; i < memory.memoryTypeCount; ++i)
      if ((bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & props) == props)
         return i;
   CHECK(false);
}

struct Resource {
   VkDevice dev;
   VkBuffer buf{};
   VkImage img{};
   VkDeviceMemory mem{};
   VkMemoryRequirements req{};

   Resource(VkDevice d, VkExternalMemoryHandleTypeFlags type = 0, int tiling = -1) : dev(d)
   {
      if (tiling < 0) {
         VkExternalMemoryBufferCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, nullptr, type};
         VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, type ? &ext : nullptr, 0, bytes, transfers};
         VK_OK(vkCreateBuffer(dev, &ci, nullptr, &buf));
         vkGetBufferMemoryRequirements(dev, buf, &req);
      } else {
         VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, type};
         VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, type ? &ext : nullptr, 0, VK_IMAGE_TYPE_2D, format,
                              {width, height, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VkImageTiling(tiling), imageUsage};
         VK_OK(vkCreateImage(dev, &ci, nullptr, &img));
         vkGetImageMemoryRequirements(dev, img, &req);
      }
   }

   void bind(unsigned index, const void *chain = nullptr)
   {
      VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, chain, img};
      VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, img ? &dedicated : chain, req.size, index};
      VK_OK(vkAllocateMemory(dev, &alloc, nullptr, &mem));
      if (img) VK_OK(vkBindImageMemory(dev, img, mem, 0));
      else VK_OK(vkBindBufferMemory(dev, buf, mem, 0));
   }

   ~Resource()
   {
      vkDestroyImage(dev, img, nullptr);
      vkDestroyBuffer(dev, buf, nullptr);
      vkFreeMemory(dev, mem, nullptr);
   }
};

struct Device {
   VkDevice dev{};
   VkQueue queue{};
   VkCommandPool pool{};
   VkCommandBuffer cmd{};
   Device(const char *extension)
   {
      float prio = 1;
      VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, family, 1, &prio};
      VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, nullptr, 0, 1, &qi, 0, nullptr, 1, &extension};
      VK_OK(vkCreateDevice(physical, &ci, nullptr, &dev));
      vkGetDeviceQueue(dev, family, 0, &queue);
      VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, family};
      VK_OK(vkCreateCommandPool(dev, &pi, nullptr, &pool));
      VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
      VK_OK(vkAllocateCommandBuffers(dev, &ai, &cmd));
   }
   void begin()
   {
      VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      VK_OK(vkBeginCommandBuffer(cmd, &bi));
   }
   void finish()
   {
      VkMemoryBarrier done{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                           VK_ACCESS_HOST_READ_BIT};
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                           0, 1, &done, 0, nullptr, 0, nullptr);
      VK_OK(vkEndCommandBuffer(cmd));
      VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cmd};
      VK_OK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
      VK_OK(vkQueueWaitIdle(queue));
   }
   ~Device()
   {
      vkDestroyCommandPool(dev, pool, nullptr);
      vkDestroyDevice(dev, nullptr);
   }
};

static void caps(VkExternalMemoryHandleTypeFlagBits type, bool enabled)
{
   VkPhysicalDeviceExternalBufferInfo info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO,
                                           nullptr, 0, transfers, type};
   VkExternalBufferProperties props{VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
   vkGetPhysicalDeviceExternalBufferProperties(physical, &info, &props);
   auto &p = props.externalMemoryProperties;
   unsigned expected = type == host ? VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT :
      VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT | VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT;
   CHECK(p.externalMemoryFeatures == (enabled ? expected : 0));
   CHECK(p.compatibleHandleTypes == (enabled ? type : 0) && !p.exportFromImportedHandleTypes);
   for (auto tile : {VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_TILING_LINEAR}) {
      VkPhysicalDeviceExternalImageFormatInfo ext{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
                                                   nullptr, type};
      VkPhysicalDeviceImageFormatInfo2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
                                              &ext, format, VK_IMAGE_TYPE_2D, tile, imageUsage};
      VkExternalImageFormatProperties out{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
      VkImageFormatProperties2 result{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &out};
      auto status = vkGetPhysicalDeviceImageFormatProperties2(physical, &query, &result);
      if (!enabled || type == host) {
         CHECK(status == VK_ERROR_FORMAT_NOT_SUPPORTED);
         continue;
      }
      VK_OK(status);
      auto &e = out.externalMemoryProperties;
      CHECK(e.externalMemoryFeatures == (expected | VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT));
      CHECK(e.compatibleHandleTypes == type && !e.exportFromImportedHandleTypes);
      CHECK(result.imageFormatProperties.maxMipLevels == 1 && result.imageFormatProperties.maxArrayLayers == 1);
   }
}

static void transfer(Device &d, Resource &obj, Resource &stage, bool write)
{
   unsigned src = write ? family : VK_QUEUE_FAMILY_EXTERNAL;
   unsigned dst = write ? VK_QUEUE_FAMILY_EXTERNAL : family;
   VkAccessFlags before = write ? VK_ACCESS_TRANSFER_WRITE_BIT : 0;
   VkAccessFlags after = write ? 0 : VK_ACCESS_TRANSFER_READ_BIT;
   VkBufferCopy copy{0, 0, bytes};
   VkBufferImageCopy region{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {}, {width, height, 1}};
   d.begin();
   if (write) {
      if (obj.img) {
         VkImageMemoryBarrier init{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, before,
                                   VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, obj.img, range};
         vkCmdPipelineBarrier(d.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                              0, 0, nullptr, 0, nullptr, 1, &init);
         vkCmdCopyBufferToImage(d.cmd, stage.buf, obj.img, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
      } else vkCmdCopyBuffer(d.cmd, stage.buf, obj.buf, 1, &copy);
   }
   VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, before, after,
                              VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, src, dst, obj.img, range};
   VkBufferMemoryBarrier buffer{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr, before, after,
                                src, dst, obj.buf, 0, bytes};
   vkCmdPipelineBarrier(d.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        0, 0, nullptr, obj.buf ? 1 : 0, &buffer, obj.img ? 1 : 0, &image);
   if (!write) {
      if (obj.img) vkCmdCopyImageToBuffer(d.cmd, obj.img, VK_IMAGE_LAYOUT_GENERAL, stage.buf, 1, &region);
      else vkCmdCopyBuffer(d.cmd, obj.buf, stage.buf, 1, &copy);
   }
   d.finish();
}

static uint32_t *mapStage(Resource &obj)
{
   obj.bind(choose(obj.req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT));
   void *ptr;
   VK_OK(vkMapMemory(obj.dev, obj.mem, 0, bytes, 0, &ptr));
   return static_cast<uint32_t *>(ptr);
}

// Use a padded row with the first pixel displaced within its cache line.
static void offsetUpload(Device &d)
{
   Resource image(d.dev, 0, VK_IMAGE_TILING_OPTIMAL);
   image.bind(choose(image.req.memoryTypeBits));
   const unsigned pitch = width & ~15u;
   const unsigned rows = height - 4;
   for (unsigned x : {1u, 15u}) {
      Resource upload(d.dev), download(d.dev);
      auto src = mapStage(upload), dst = mapStage(download);
      for (unsigned i = 0; i < pitch * rows; ++i)
         src[i] = i * 2654435761u + x;
      memset(dst, 0, bytes);

      d.begin();
      VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0,
         VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
         VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image.img, range};
      vkCmdPipelineBarrier(d.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0, 0, nullptr, 0, nullptr, 1, &barrier);
      VkBufferImageCopy region{4 * x, pitch, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                               {1, 2, 0}, {pitch - x, rows, 1}};
      vkCmdCopyBufferToImage(d.cmd, upload.buf, image.img, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
      barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
      barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      vkCmdPipelineBarrier(d.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0, 0, nullptr, 0, nullptr, 1, &barrier);
      region.bufferOffset = 0;
      vkCmdCopyImageToBuffer(d.cmd, image.img, VK_IMAGE_LAYOUT_GENERAL, download.buf, 1, &region);
      d.finish();
      for (unsigned y = 0; y < rows; ++y)
         CHECK(!memcmp(src + y * pitch + x, dst + y * pitch, (pitch - x) * 4));
      vkUnmapMemory(d.dev, upload.mem);
      vkUnmapMemory(d.dev, download.mem);
      printf("offset upload PASS pitch=%u offset=%u\n", pitch, x * 4);
   }
}

static void roundtrip(Device &a, Device &b, int tile, bool reverse)
{
   Resource x(a.dev, opaque, tile), y(b.dev, opaque, tile);
   CHECK(x.req.size == y.req.size && x.req.memoryTypeBits == y.req.memoryTypeBits);
   unsigned index = choose(x.req.memoryTypeBits);
   SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
   VkExportMemoryWin32HandleInfoKHR options{VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
                                            nullptr, &security, GENERIC_ALL};
   VkExportMemoryAllocateInfo exp{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, reverse ? &options : nullptr, opaque};
   x.bind(index, &exp);
   auto get = reinterpret_cast<PFN_vkGetMemoryWin32HandleKHR>(vkGetDeviceProcAddr(a.dev, "vkGetMemoryWin32HandleKHR"));
   CHECK(get);
   VkMemoryGetWin32HandleInfoKHR info{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR, nullptr, x.mem, opaque};
   HANDLE h;
   VK_OK(get(a.dev, &info, &h));
   DWORD flags;
   CHECK(GetHandleInformation(h, &flags) && !!(flags & HANDLE_FLAG_INHERIT) == reverse);
   VkImportMemoryWin32HandleInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, nullptr, opaque, h};
   y.bind(index, &imp);
   CHECK(CloseHandle(h));
   Device &writer = reverse ? b : a, &reader = reverse ? a : b;
   Resource upload(writer.dev), download(reader.dev);
   auto in = mapStage(upload), out = mapStage(download);
   for (unsigned i = 0; i < bytes / 4; ++i) in[i] = (i * 0x9e3779b9u) ^ (reverse ? 0x690a : 0x690b);
   memset(out, 0xcc, bytes);
   transfer(writer, reverse ? y : x, upload, true);
   transfer(reader, reverse ? x : y, download, false);
   CHECK(!memcmp(in, out, bytes));
   vkUnmapMemory(writer.dev, upload.mem);
   vkUnmapMemory(reader.dev, download.mem);
   printf("opaque %s %s PASS bytes=%u\n", tile < 0 ? "buffer" : tile ? "linear" : "optimal",
          reverse ? "B->A" : "A->B", bytes);
}

static void hostTest()
{
   VkPhysicalDeviceExternalMemoryHostPropertiesEXT alignment{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
   VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &alignment};
   vkGetPhysicalDeviceProperties2(physical, &props);
   CHECK(alignment.minImportedHostPointerAlignment == 4096);
   Device d(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
   auto get = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(
      vkGetDeviceProcAddr(d.dev, "vkGetMemoryHostPointerPropertiesEXT"));
   CHECK(get);
   auto base = static_cast<char *>(VirtualAlloc(nullptr, 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
   CHECK(base);
   auto ptr = reinterpret_cast<uint32_t *>(base + 4096);
   for (unsigned cycle = 0; cycle < 4; ++cycle) {
      Resource imported(d.dev, host), stage(d.dev);
      auto out = mapStage(stage);
      VkMemoryHostPointerPropertiesEXT p{VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
      VK_OK(get(d.dev, host, ptr, &p));
      CHECK(p.memoryTypeBits == imported.req.memoryTypeBits);
      CHECK(imported.req.size % 4096 == 0 && imported.req.size <= 61440);
      VkImportMemoryHostPointerInfoEXT imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT, nullptr, host, ptr};
      imported.bind(choose(p.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                           VK_MEMORY_PROPERTY_HOST_CACHED_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT), &imp);
      void *mapped;
      VK_OK(vkMapMemory(d.dev, imported.mem, 0, bytes, 0, &mapped));
      CHECK(mapped == ptr);
      vkUnmapMemory(d.dev, imported.mem);
      for (unsigned j = 0; j < 16; ++j) {
         const uint32_t seed = 0x69000000u + cycle * 16 + j;
         for (unsigned i = 0; i < bytes / 4; ++i) ptr[i] = seed ^ (i * 0x9e3779b9u);
         VkBufferCopy copy{0, 0, bytes};
         d.begin();
         vkCmdCopyBuffer(d.cmd, imported.buf, stage.buf, 1, &copy);
         VkMemoryBarrier order{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                               VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
         vkCmdPipelineBarrier(d.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                              0, 1, &order, 0, nullptr, 0, nullptr);
         vkCmdFillBuffer(d.cmd, imported.buf, 0, bytes, ~seed);
         d.finish();
         for (unsigned i = 0; i < bytes / 4; ++i) {
            CHECK(out[i] == (seed ^ (i * 0x9e3779b9u)));
            CHECK(ptr[i] == ~seed);
         }
      }
      vkUnmapMemory(d.dev, stage.mem);
   }
   CHECK(VirtualFree(base, 0, MEM_RELEASE));
   puts("host CPU->GPU->CPU PASS 64 iterations, 4 imports, 4096 alignment");
}

int main(int argc, char **argv)
{
   setvbuf(stdout, nullptr, _IONBF, 0);
   VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
   app.apiVersion = VK_API_VERSION_1_3;
   VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &app};
   VkInstance instance;
   VK_OK(vkCreateInstance(&ci, nullptr, &instance));
   uint32_t count = 1;
   VK_OK(vkEnumeratePhysicalDevices(instance, &count, &physical));
   CHECK(count == 1);
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(physical, &props);
   puts(props.deviceName);
   CHECK(strstr(props.deviceName, "Turnip Adreno (TM) 690"));
   vkGetPhysicalDeviceMemoryProperties(physical, &memory);
   vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
   std::vector<VkQueueFamilyProperties> queues(count);
   vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, queues.data());
   while (family < count && !(queues[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
   CHECK(family < count);
   VK_OK(vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr));
   std::vector<VkExtensionProperties> exts(count);
   VK_OK(vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, exts.data()));
   bool win = false, cpu = false;
   for (auto &ext : exts) {
      win |= !strcmp(ext.extensionName, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
      cpu |= !strcmp(ext.extensionName, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
   }
   CHECK(win == !(argc == 2 && !strcmp(argv[1], "--no-win32")));
   CHECK(cpu == !(argc == 2 && !strcmp(argv[1], "--no-host")));
   caps(opaque, win);
   caps(host, cpu);
   puts("capabilities PASS");
   if (cpu) hostTest();
   if (win) {
      Device a(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME), b(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
      for (unsigned pass = 0; pass < 2; ++pass) {
         if (pass) {
            width = 1920;
            height = 1080;
            bytes = width * height * 4;
         }
         offsetUpload(a);
         for (int tile : {-1, int(VK_IMAGE_TILING_LINEAR), int(VK_IMAGE_TILING_OPTIMAL)})
            for (bool reverse : {false, true}) roundtrip(a, b, tile, reverse);
      }
   }
   vkDestroyInstance(instance, nullptr);
   puts("interop PASS");
}
