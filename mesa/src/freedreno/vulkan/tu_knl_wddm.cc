/* Experimental SC8280XP backend. Adapted from strongtz/mesa
 * 16f87fbcc8e1aced8b2778e4df639762974f9e34, src/freedreno/vulkan/tu_knl_wddm.cc.
 * Keep the existing Win32 presentation path. QCT 4.49 only.
 */
#include <windows.h>
#include <winternl.h>
#include <d3dkmthk.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <algorithm>
#include <memory>
#include <new>
#include <optional>
#include <stdarg.h>
#include <stdio.h>
#include <string>
#include <vector>

#include "tu_buffer.h"
#include "tu_device.h"
#include "tu_image.h"
#include "tu_knl.h"
#include "tu_cs.h"
#include "util/os_time.h"
#include "util/u_debug.h"
#include "vk_fence.h"
#include "vk_common_entrypoints.h"

using Microsoft::WRL::ComPtr;

struct wddm_retired_bo {
   struct tu_bo *bo;
   std::vector<uint64_t> values;
};

struct wddm_queue_completion {
   struct wddm_sync *sync;
   D3DKMT_HANDLE context;
};

struct wddm_submit_diagnostic {
   uint32_t number;
   D3DKMT_HANDLE context;
   size_t ib_count;
   uint64_t ib_bytes;
   uint64_t fence;
   uint32_t wait_count;
   uint32_t signal_count;
};

static constexpr size_t wddm_pm4_max_submits = 64;
static constexpr size_t wddm_pm4_pinned_submits = 32;
static constexpr size_t wddm_pm4_max_ibs = 16;
static constexpr size_t wddm_pm4_max_ib_bytes = 32 * 1024;
static constexpr size_t wddm_pm4_max_submit_bytes = 64 * 1024;
static constexpr uint32_t wddm_pm4_max_syncs = 8;

struct wddm_pm4_ib {
   uint64_t iova;
   uint32_t full_size;
   size_t copied_bytes;
};

struct wddm_pm4_sync {
   D3DKMT_HANDLE handle;
   bool is_timeline;
   uint64_t cpu_value_before_submit;
   uint64_t value;
};

struct wddm_pm4_submit {
   wddm_submit_diagnostic info;
   const volatile uint64_t *completion_cpu;
   uint64_t completed_before_submit;
   wddm_pm4_sync waits[wddm_pm4_max_syncs];
   wddm_pm4_sync signals[wddm_pm4_max_syncs];
   wddm_pm4_ib ibs[wddm_pm4_max_ibs];
   uint32_t dwords[wddm_pm4_max_submit_bytes / sizeof(uint32_t)];
};

struct wddm_pm4_ring {
   wddm_pm4_ring()
   {
      for (size_t i = 0; i < wddm_pm4_max_submits; i++)
         order[i] = i;
   }

   size_t count = 0;
   /* Reorder slots without moving their PM4 payloads. */
   size_t order[wddm_pm4_max_submits];
   wddm_pm4_submit submits[wddm_pm4_max_submits];
};

struct wddm_profile {
   bool enabled = false;
   uint64_t submits = 0, paging_ns = 0, retire_ns = 0, sync_ns = 0;
   uint64_t retired = 0, reuse_hits = 0, paging_calls = 0, paging_blocks = 0;
   int64_t last_ns = 0;

   void report(bool final)
   {
      const uint64_t n = final ? p_atomic_read(&submits) : p_atomic_add_return(&submits, 1);
      int64_t last = p_atomic_read(&last_ns);
      const int64_t now = os_time_get_nano();
      if (!final && ((n % 512 && now - last < 1000000000) ||
                     p_atomic_cmpxchg(&last_ns, last, now) != last))
         return;
      fprintf(stderr, "[WDDM-PROFILE] %s submits=%llu paging_ms=%.3f "
              "retire_ms=%.3f sync_ms=%.3f retired=%llu paging_calls=%llu "
              "paging_blocks=%llu reuse_hits=%llu\n",
              final ? "final" : "total", (unsigned long long)n,
              p_atomic_read(&paging_ns) / 1e6, p_atomic_read(&retire_ns) / 1e6, p_atomic_read(&sync_ns) / 1e6,
              (unsigned long long)p_atomic_read(&retired), (unsigned long long)p_atomic_read(&paging_calls),
              (unsigned long long)p_atomic_read(&paging_blocks),
              (unsigned long long)p_atomic_read(&reuse_hits));
   }
};

struct wddm_timer {
   uint64_t *counter;
   int64_t start;

   wddm_timer(bool enabled, uint64_t &total)
      : counter(enabled ? &total : nullptr), start(enabled ? os_time_get_nano() : 0) {}
   ~wddm_timer()
   {
      if (counter)
         p_atomic_add(counter, os_time_get_nano() - start);
   }
};

struct wddm_library {
   HMODULE mod = nullptr;
   ~wddm_library() { if (mod) FreeLibrary(mod); }
};

struct tu_wddm_device {
   wddm_profile profile;
   wddm_library dxgi, d3d12;
   D3DKMT_HANDLE handle;
   D3DKMT_CREATEPAGINGQUEUE paging;
   volatile LONG submission_sequence;
   SRWLOCK retire_lock;
   ComPtr<ID3D12Device> external_memory_device;
   std::vector<wddm_queue_completion> completions;
   std::vector<wddm_retired_bo> retired;
   /* Four 64 KiB size classes, at most 3.75 MiB per device.
    * Only completed, mapped, private type-0 BOs enter these lists.
    * Both the lists and their counts are protected by retire_lock.
    */
   struct {
      struct tu_bo *entries[6];
      unsigned count;
   } reuse[4];
   bool reuse_enabled;
   bool log_failures;
   wddm_submit_diagnostic last_submit;
   /* Protected by retire_lock. Ownership passes to the first hang reporter. */
   std::unique_ptr<wddm_pm4_ring> pm4_ring;
   bool hang_dumped = false;
};

struct wddm_sync {
   struct vk_sync base;
   D3DKMT_HANDLE handle;
   volatile uint64_t *cpu;
   uint64_t target;
   HANDLE export_handle;
};

static VkResult wddm_check_status(struct tu_device *dev);

static void
wddm_log_diagnostic(const char *format, ...)
{
   const char *path = getenv("TU_WDDM_FAILURE_LOG");
   if (!path)
      return;
   FILE *file = fopen(path, "a");
   if (!file)
      return;
   va_list args;
   va_start(args, format);
   vfprintf(file, format, args);
   va_end(args);
   fputc('\n', file);
   fclose(file);
}

static void
wddm_log_failure(const char *operation, NTSTATUS status, uint32_t detail)
{
   wddm_log_diagnostic("%s: NTSTATUS 0x%08lx, detail %u",
                       operation, (unsigned long)status, detail);
}

static VkFormat
wddm_d3d12_image_format(DXGI_FORMAT format)
{
   switch (format) {
   case DXGI_FORMAT_R8G8B8A8_UNORM:
      return VK_FORMAT_R8G8B8A8_UNORM;
   case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
      return VK_FORMAT_R8G8B8A8_SRGB;
   case DXGI_FORMAT_B8G8R8A8_UNORM:
      return VK_FORMAT_B8G8R8A8_UNORM;
   case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
      return VK_FORMAT_B8G8R8A8_SRGB;
   default:
      return VK_FORMAT_UNDEFINED;
   }
}

static bool
wddm_d3d12_resource_desc(struct tu_device *dev, HANDLE handle,
                         ComPtr<ID3D12Resource> &resource, D3D12_RESOURCE_DESC *desc)
{
   auto &d3d = dev->wddm->external_memory_device;
   if (!d3d || !handle ||
       FAILED(d3d->OpenSharedHandle(handle, IID_PPV_ARGS(&resource))))
      return false;

   D3D12_HEAP_PROPERTIES heap = {};
   D3D12_HEAP_FLAGS flags = D3D12_HEAP_FLAG_NONE;
   *desc = resource->GetDesc();
   if (desc->Layout != D3D12_TEXTURE_LAYOUT_ROW_MAJOR ||
       FAILED(resource->GetHeapProperties(&heap, &flags)) ||
       heap.Type != D3D12_HEAP_TYPE_DEFAULT || !(flags & D3D12_HEAP_FLAG_SHARED))
      return false;

   const bool cross_adapter = flags & D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER;
   if (desc->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
      return !cross_adapter && desc->Width <= UINT32_MAX - 65535;

   if (desc->Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
       !cross_adapter || !(desc->Flags & D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER) ||
       desc->MipLevels != 1 || desc->DepthOrArraySize != 1 ||
       desc->SampleDesc.Count != 1 || desc->SampleDesc.Quality != 0 ||
       wddm_d3d12_image_format(desc->Format) == VK_FORMAT_UNDEFINED)
      return false;

   /* OpenSharedHandle can also open a cross-adapter resource from another
    * adapter. The imported texture must have been allocated by this KMD.
    */
   D3DKMT_GETSHAREDRESOURCEADAPTERLUID origin = {};
   origin.hNtHandle = handle;
   return D3DKMTGetSharedResourceAdapterLuid(&origin) >= 0 &&
          !memcmp(&origin.AdapterLuid, dev->physical_device->device_luid, VK_LUID_SIZE);
}

static VKAPI_ATTR VkResult VKAPI_CALL
wddm_GetMemoryWin32HandlePropertiesKHR(VkDevice device,
                                      VkExternalMemoryHandleTypeFlagBits type,
                                      HANDLE handle,
                                      VkMemoryWin32HandlePropertiesKHR *properties)
{
   VK_FROM_HANDLE(tu_device, dev, device);
   ComPtr<ID3D12Resource> resource;
   D3D12_RESOURCE_DESC desc;
   /* VUID-00666 excludes opaque handles. Their allocation parameters
    * travel with the exporting application. */
   if (type != VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT ||
       !wddm_d3d12_resource_desc(dev, handle, resource, &desc))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   properties->memoryTypeBits = dev->physical_device->wddm_external_memory_types;
   return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL
wddm_GetMemoryWin32HandleKHR(VkDevice, const VkMemoryGetWin32HandleInfoKHR *info,
                             HANDLE *handle)
{
   VK_FROM_HANDLE(tu_device_memory, mem, info->memory);
   if (info->handleType != VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT ||
       !(mem->vk.export_handle_types & info->handleType) || !mem->bo->wddm_export_handle)
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   HANDLE source = mem->bo->wddm_export_handle;
   DWORD flags;
   if (!GetHandleInformation(source, &flags) ||
       !DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), handle,
                        0, (flags & HANDLE_FLAG_INHERIT) != 0, DUPLICATE_SAME_ACCESS))
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   return VK_SUCCESS;
}

static bool
wddm_host_range(const void *ptr, uint64_t size)
{
   uintptr_t start = reinterpret_cast<uintptr_t>(ptr);
   if (!start || !size || ((start | size) & 4095) || size > UINTPTR_MAX - start)
      return false;
   const uintptr_t end = start + size;
   while (start < end) {
      MEMORY_BASIC_INFORMATION region;
      if (!VirtualQuery(reinterpret_cast<void *>(start), &region, sizeof(region)) ||
          region.State != MEM_COMMIT || region.Protect != PAGE_READWRITE)
         return false;
      start = reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize;
   }
   return true;
}

static VKAPI_ATTR VkResult VKAPI_CALL
wddm_GetMemoryHostPointerPropertiesEXT(VkDevice device,
                                        VkExternalMemoryHandleTypeFlagBits type,
                                        const void *ptr, VkMemoryHostPointerPropertiesEXT *props)
{
   VK_FROM_HANDLE(tu_device, dev, device);
   if (type != VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT ||
       !wddm_host_range(ptr, 4096))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   props->memoryTypeBits = dev->physical_device->wddm_host_memory_types;
   return VK_SUCCESS;
}

static VkResult
wddm_sync_init(struct vk_device *device, struct vk_sync *sync, uint64_t value)
{
   auto dev = container_of(device, struct tu_device, vk);
   auto s = (struct wddm_sync *)sync;
   D3DKMT_CREATESYNCHRONIZATIONOBJECT2 create = {};
   create.hDevice = dev->wddm->handle;
   create.Info.Type = D3DDDI_MONITORED_FENCE;
   create.Info.Flags.Shared = 1;
   create.Info.Flags.NtSecuritySharing = 1;
   create.Info.MonitoredFence.InitialFenceValue = value;
   create.Info.MonitoredFence.EngineAffinity = 1;
   if (D3DKMTCreateSynchronizationObject2(&create) < 0)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   s->handle = create.hSyncObject;
   s->cpu = (volatile uint64_t *)create.Info.MonitoredFence.FenceValueCPUVirtualAddress;
   s->target = 1;
   s->export_handle = NULL;
   return VK_SUCCESS;
}

static void
wddm_sync_finish(struct vk_device *, struct vk_sync *sync)
{
   auto s = (struct wddm_sync *)sync;
   if (s->export_handle)
      CloseHandle(s->export_handle);
   D3DKMT_DESTROYSYNCHRONIZATIONOBJECT destroy = {};
   destroy.hSyncObject = s->handle;
   D3DKMTDestroySynchronizationObject(&destroy);
}

static VkResult
wddm_sync_signal_value(struct vk_device *device, struct vk_sync *sync, uint64_t value)
{
   auto dev = container_of(device, struct tu_device, vk);
   auto s = (struct wddm_sync *)sync;
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU signal = {};
   signal.hDevice = dev->wddm->handle;
   signal.ObjectCount = 1;
   signal.ObjectHandleArray = &s->handle;
   signal.FenceValueArray = &value;
   signal.Flags.AllowFenceRewind = 1;
   NTSTATUS status = D3DKMTSignalSynchronizationObjectFromCpu(&signal);
   if (status < 0)
      mesa_loge("WDDM CPU signal value %llu failed: 0x%lx", (unsigned long long)value, status);
   return status >= 0 ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}

static VkResult
wddm_sync_signal(struct vk_device *device, struct vk_sync *sync, uint64_t value)
{
   if (!(sync->flags & VK_SYNC_IS_TIMELINE))
      value = ((struct wddm_sync *)sync)->target;
   return wddm_sync_signal_value(device, sync, value);
}

static VkResult
wddm_sync_reset(struct vk_device *device, struct vk_sync *sync)
{
   if (sync->flags & VK_SYNC_IS_SHAREABLE)
      return wddm_sync_signal_value(device, sync, 0);


   ((struct wddm_sync *)sync)->target++;
   return VK_SUCCESS;
}

static VkResult
wddm_sync_get_value(struct vk_device *device, struct vk_sync *sync, uint64_t *value)
{
   *value = *((struct wddm_sync *)sync)->cpu;
   MemoryBarrier();
   return *value == UINT64_MAX ?
      wddm_check_status(container_of(device, struct tu_device, vk)) : VK_SUCCESS;
}

static VkResult
wddm_sync_move(struct vk_device *device, struct vk_sync *dst, struct vk_sync *src)
{
   auto d = (struct wddm_sync *)dst;
   auto s = (struct wddm_sync *)src;
   struct wddm_sync replacement = {};
   VkResult result = wddm_sync_init(device, &replacement.base, 0);
   if (result != VK_SUCCESS)
      return result;
   wddm_sync_finish(device, dst);
   d->handle = s->handle; d->cpu = s->cpu; d->target = s->target;
   d->export_handle = s->export_handle;
   s->handle = replacement.handle; s->cpu = replacement.cpu; s->target = 1;
   s->export_handle = NULL;
   return VK_SUCCESS;
}

struct wddm_tls_event {
   HANDLE handle = NULL;

   ~wddm_tls_event() { discard(); }

   HANDLE get()
   {
      if (!handle)
         handle = CreateEventW(NULL, FALSE, FALSE, NULL);
      return handle;
   }

   void discard()
   {
      if (handle)
         CloseHandle(handle);
      handle = NULL;
   }
};

static thread_local wddm_tls_event wddm_wait_event;

static VkResult
wddm_sync_wait(struct vk_device *device, struct vk_sync *sync, uint64_t value,
                enum vk_sync_wait_flags, uint64_t deadline)
{
   auto dev = container_of(device, struct tu_device, vk);
   auto s = (struct wddm_sync *)sync;
   if (!(sync->flags & VK_SYNC_IS_TIMELINE))
      value = s->target;
   auto &profile = dev->wddm->profile;
   wddm_timer timer(profile.enabled, profile.sync_ns);
   uint64_t now;
   for (unsigned i = 0;; i++) {
      uint64_t current = *s->cpu;
      MemoryBarrier();
      if (current == UINT64_MAX)
         return wddm_check_status(dev);
      if (current >= value)
         return VK_SUCCESS;
      now = os_time_get_nano();
      if (deadline <= now)
         return VK_TIMEOUT;
      if (i == 64)
         break;
      YieldProcessor();
   }
   DWORD timeout = deadline == UINT64_MAX ? INFINITE :
      (DWORD)MIN2(DIV_ROUND_UP(deadline - now, 1000000), INFINITE - 1ULL);
   HANDLE event = wddm_wait_event.get();
   if (!event)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU wait = {};
   wait.hDevice = dev->wddm->handle;
   wait.ObjectCount = 1;
   wait.ObjectHandleArray = &s->handle;
   wait.FenceValueArray = &value;
   wait.hAsyncEvent = event;
   NTSTATUS status = D3DKMTWaitForSynchronizationObjectFromCpu(&wait);
   DWORD result = status >= 0 ? WaitForSingleObject(event, timeout) : WAIT_FAILED;
   /* An abandoned registration can still signal its event. */
   if (result != WAIT_OBJECT_0)
      wddm_wait_event.discard();
   MemoryBarrier();
   if (result == WAIT_FAILED || *s->cpu == UINT64_MAX) {
      VkResult device_status = wddm_check_status(dev);
      if (device_status != VK_SUCCESS || result != WAIT_FAILED)
         return device_status;
   }
   return result == WAIT_OBJECT_0 ? VK_SUCCESS : result == WAIT_TIMEOUT ? VK_TIMEOUT : VK_ERROR_DEVICE_LOST;
}

static const struct vk_sync_type wddm_sync_type = {
   .size = sizeof(struct wddm_sync),
   .features = (enum vk_sync_features)(VK_SYNC_FEATURE_BINARY |
      VK_SYNC_FEATURE_GPU_WAIT | VK_SYNC_FEATURE_GPU_MULTI_WAIT |
      VK_SYNC_FEATURE_CPU_WAIT | VK_SYNC_FEATURE_CPU_RESET | VK_SYNC_FEATURE_CPU_SIGNAL),
   .init = wddm_sync_init,
   .finish = wddm_sync_finish,
   .signal = wddm_sync_signal,
   .get_value = wddm_sync_get_value,
   .reset = wddm_sync_reset,
   .move = wddm_sync_move,
   .wait = wddm_sync_wait,
};

static VkResult
wddm_sync_import_win32_handle(struct vk_device *device, struct vk_sync *sync,
                              HANDLE handle, const wchar_t *name)
{
   if (!handle || name)
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   auto dev = container_of(device, struct tu_device, vk);
   auto s = (struct wddm_sync *)sync;
   HANDLE retained = NULL;
   if (!DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(),
                        &retained, 0, FALSE, DUPLICATE_SAME_ACCESS))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   D3DKMT_OPENSYNCOBJECTFROMNTHANDLE2 open = {};
   open.hNtHandle = retained;
   open.hDevice = dev->wddm->handle;
   NTSTATUS status = D3DKMTOpenSyncObjectFromNtHandle2(&open);
   if (status < 0) {
      mesa_logd("WDDM external sync open failed: 0x%lx", status);
      CloseHandle(retained);
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   }
   if (!open.MonitoredFence.FenceValueCPUVirtualAddress) {
      mesa_logd("WDDM external sync has no mapped fence counter");
      D3DKMT_DESTROYSYNCHRONIZATIONOBJECT destroy = {};
      destroy.hSyncObject = open.hSyncObject;
      D3DKMTDestroySynchronizationObject(&destroy);
      CloseHandle(retained);
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   }

   wddm_sync_finish(device, sync);
   s->handle = open.hSyncObject;
   s->cpu = (volatile uint64_t *)open.MonitoredFence.FenceValueCPUVirtualAddress;
   s->target = 1;
   s->export_handle = retained;
   return VK_SUCCESS;
}

static VkResult
wddm_share(D3DKMT_HANDLE object, const SECURITY_ATTRIBUTES *security,
           uint32_t access, HANDLE *handle)
{
   OBJECT_ATTRIBUTES attributes = {};
   attributes.Length = sizeof(attributes);
   if (security) {
      attributes.SecurityDescriptor = security->lpSecurityDescriptor;
      if (security->bInheritHandle)
         attributes.Attributes = 0x00000002L; /* OBJ_INHERIT */
   }
   return D3DKMTShareObjects(1, &object, &attributes, access, handle) >= 0 ?
      VK_SUCCESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static VkResult
wddm_sync_export_win32_handle(struct vk_device *, struct vk_sync *sync,
                              HANDLE *handle)
{
   auto s = (struct wddm_sync *)sync;
   if (!s->export_handle)
      return wddm_share(s->handle, NULL, GENERIC_ALL, handle);

   DWORD flags;
   if (!GetHandleInformation(s->export_handle, &flags) ||
       !DuplicateHandle(GetCurrentProcess(), s->export_handle,
                        GetCurrentProcess(), handle, 0,
                        (flags & HANDLE_FLAG_INHERIT) != 0, DUPLICATE_SAME_ACCESS))
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   return VK_SUCCESS;
}

static VkResult
wddm_sync_set_win32_export_params(struct vk_device *, struct vk_sync *sync,
                                  const void *security, uint32_t access,
                                  const wchar_t *name)
{
   if (name)
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   auto s = (struct wddm_sync *)sync;
   return wddm_share(s->handle, (const SECURITY_ATTRIBUTES *)security, access,
                     &s->export_handle);
}

static const struct vk_sync_type wddm_timeline_type = [] {
   struct vk_sync_type type = wddm_sync_type;
   type.features = (enum vk_sync_features)(
      VK_SYNC_FEATURE_TIMELINE | VK_SYNC_FEATURE_WAIT_BEFORE_SIGNAL |
      VK_SYNC_FEATURE_GPU_WAIT | VK_SYNC_FEATURE_CPU_WAIT | VK_SYNC_FEATURE_CPU_SIGNAL);
   type.reset = NULL;
   type.move = NULL;
   return type;
}();

static struct vk_sync_type
wddm_external_type(struct vk_sync_type type)
{
   type.features = (enum vk_sync_features)(type.features | VK_SYNC_FEATURE_WIN32_OPAQUE_ONLY);
   type.import_win32_handle = wddm_sync_import_win32_handle;
   type.export_win32_handle = wddm_sync_export_win32_handle;
   type.set_win32_export_params = wddm_sync_set_win32_export_params;
   return type;
}

static const struct vk_sync_type wddm_external_timeline_type =
   wddm_external_type(wddm_timeline_type);

static const struct vk_sync_type wddm_external_fence_type = [] {
   struct vk_sync_type type = wddm_external_type(wddm_sync_type);
   type.features = (enum vk_sync_features)(
      VK_SYNC_FEATURE_BINARY | VK_SYNC_FEATURE_CPU_WAIT |
      VK_SYNC_FEATURE_CPU_RESET | VK_SYNC_FEATURE_CPU_SIGNAL |
      VK_SYNC_FEATURE_WIN32_OPAQUE_ONLY);
   type.move = NULL;
   return type;
}();

static void wddm_bo_release(struct tu_device *dev, struct tu_bo *bo);

static void
wddm_drain_reuse(struct tu_device *dev)
{
   auto w = dev->wddm;
   decltype(w->reuse) pending;
   AcquireSRWLockExclusive(&w->retire_lock);
   memcpy(pending, w->reuse, sizeof(pending));
   memset(w->reuse, 0, sizeof(w->reuse));
   ReleaseSRWLockExclusive(&w->retire_lock);
   for (auto &bin : pending)
      while (bin.count)
         wddm_bo_release(dev, bin.entries[--bin.count]);
}

static struct tu_bo *
wddm_take_reusable(struct tu_device *dev, uint64_t size)
{
   auto w = dev->wddm;
   auto &bin = w->reuse[size / 65536 - 1];
   AcquireSRWLockExclusive(&w->retire_lock);
   auto bo = bin.count ? bin.entries[--bin.count] : nullptr;
   ReleaseSRWLockExclusive(&w->retire_lock);
   if (bo) {
      /* Preserve fresh allocation contents, including zero-initialization.
       * The previous owner is finished on every queue, and type 0 is
       * host coherent. Never clear memory while holding retire_lock.
       */
      if (w->profile.enabled)
         p_atomic_inc(&w->profile.reuse_hits);
      memset(bo->map, 0, size);
      MemoryBarrier();
   }
   return bo;
}

static void
wddm_collect_retired(struct tu_device *dev)
{
   if (vk_device_is_lost_no_report(&dev->vk))
      return;
   auto w = dev->wddm;
   wddm_timer timer(w->profile.enabled, w->profile.retire_ns);
   /* Keep small batches allocation-free. Queue targets and the retirement
    * list share this lock, so never enter KMT while holding it.
    */
   struct tu_bo *ready[16];
   size_t count = 0;
   std::vector<struct tu_bo *> overflow;
   AcquireSRWLockExclusive(&w->retire_lock);
   const size_t before = w->retired.size();
   for (size_t i = 0; i < w->retired.size();) {
      auto &entry = w->retired[i];
      bool complete = true;
      for (size_t q = 0; q < entry.values.size(); q++) {
         const uint64_t value = *w->completions[q].sync->cpu;
         if (value == UINT64_MAX || value < entry.values[q]) {
            complete = false;
            break;
         }
      }
      if (!complete) {
         i++;
         continue;
      }
      auto bo = entry.bo;
      if (bo->wddm_reusable && bo->map) {
         auto &bin = w->reuse[bo->size / 65536 - 1];
         if (bin.count < ARRAY_SIZE(bin.entries)) {
            bo->base = nullptr;
            bo->name = nullptr;
            bin.entries[bin.count++] = bo;
            bo = nullptr;
         }
      }
      if (bo && count < ARRAY_SIZE(ready))
         ready[count++] = bo;
      else if (bo)
         overflow.push_back(bo);
      if (i + 1 != w->retired.size())
         entry = std::move(w->retired.back());
      w->retired.pop_back();
   }
   const size_t completed = before - w->retired.size();
   ReleaseSRWLockExclusive(&w->retire_lock);

   if (completed && w->profile.enabled)
      p_atomic_add(&w->profile.retired, completed);
   if (count) {
      MemoryBarrier();
      for (size_t i = 0; i < count; i++)
         wddm_bo_release(dev, ready[i]);
      for (auto bo : overflow)
         wddm_bo_release(dev, bo);
   }
}

static bool
wddm_wait_paging(struct tu_device *dev, uint64_t value)
{
   auto &profile = dev->wddm->profile;
   wddm_timer timer(profile.enabled, profile.paging_ns);
   if (profile.enabled)
      p_atomic_inc(&profile.paging_calls);
   auto fence = (volatile uint64_t *)dev->wddm->paging.FenceValueCPUVirtualAddress;
   uint64_t current = *fence;
   if (current < value) {
      if (profile.enabled)
         p_atomic_inc(&profile.paging_blocks);
      HANDLE event = wddm_wait_event.get();
      if (!event)
         return false;
      D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU wait = {};
      wait.hDevice = dev->wddm->handle;
      wait.ObjectCount = 1;
      wait.ObjectHandleArray = &dev->wddm->paging.hSyncObject;
      wait.FenceValueArray = &value;
      wait.hAsyncEvent = event;
      NTSTATUS status = D3DKMTWaitForSynchronizationObjectFromCpu(&wait);
      DWORD waited = status >= 0 ? WaitForSingleObject(event, 5000) : WAIT_FAILED;
      if (waited != WAIT_OBJECT_0) {
         wddm_wait_event.discard();
         if (waited == WAIT_FAILED || *fence == UINT64_MAX)
            wddm_check_status(dev);
         return false;
      }
      current = *fence;
   }
   MemoryBarrier();
   if (current == UINT64_MAX)
      wddm_check_status(dev);
   return current != UINT64_MAX && current >= value;
}

static NTSTATUS
wddm_finish_mapping(struct tu_device *dev, struct tu_bo *bo,
                    const D3DDDI_MAPGPUVIRTUALADDRESS &map)
{
   bo->iova = map.VirtualAddress;
   D3DDDI_MAKERESIDENT resident = {};
   resident.hPagingQueue = map.hPagingQueue;
   resident.NumAllocations = 1;
   resident.AllocationList = &bo->gem_handle;
   NTSTATUS status = D3DKMTMakeResident(&resident);
   uint64_t target = map.PagingFenceValue;
   if (status >= 0)
      target = MAX2(target, resident.PagingFenceValue);
   if (!wddm_wait_paging(dev, target))
      return (NTSTATUS)0xc0000001;
   return status;
}

static VkResult
wddm_device_init(struct tu_device *device)
{
   device->fd = -1;
   auto w = new tu_wddm_device{};
   if (!w)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   const char *profile = getenv("TU_WDDM_PROFILE");
   w->profile.enabled = profile && !strcmp(profile, "1");
   w->reuse_enabled = debug_get_bool_option("TU_WDDM_BO_CACHE", true);
   if (w->profile.enabled)
      w->profile.last_ns = os_time_get_nano();
   w->log_failures = getenv("TU_WDDM_FAILURE_LOG") != NULL;
   if (w->log_failures) {
      w->pm4_ring.reset(new (std::nothrow) wddm_pm4_ring);
      if (!w->pm4_ring) {
         delete w;
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }
   }
   if (device->vk.enabled_extensions.KHR_external_fence_win32) {
      device->vk.dispatch_table.GetFenceWin32HandleKHR = vk_common_GetFenceWin32HandleKHR;
      device->vk.dispatch_table.ImportFenceWin32HandleKHR = vk_common_ImportFenceWin32HandleKHR;
   }
   if (device->vk.enabled_extensions.KHR_external_memory_win32) {
      LUID luid;
      memcpy(&luid, device->physical_device->device_luid, sizeof(luid));
      ComPtr<IDXGIFactory4> factory;
      ComPtr<IDXGIAdapter1> adapter;
      w->dxgi.mod = LoadLibraryExW(L"dxgi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
      w->d3d12.mod = LoadLibraryExW(L"d3d12.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
      auto factory_fn = w->dxgi.mod ? (decltype(&CreateDXGIFactory1))
         GetProcAddress(w->dxgi.mod, "CreateDXGIFactory1") : nullptr;
      auto device_fn = w->d3d12.mod ? (decltype(&D3D12CreateDevice))
         GetProcAddress(w->d3d12.mod, "D3D12CreateDevice") : nullptr;
      if (!factory_fn || !device_fn ||
          FAILED(factory_fn(IID_PPV_ARGS(&factory))) ||
          FAILED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter))) ||
          FAILED(device_fn(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                           IID_PPV_ARGS(&w->external_memory_device)))) {
         adapter.Reset();
         factory.Reset();
         delete w;
         return VK_ERROR_INITIALIZATION_FAILED;
      }
      device->vk.dispatch_table.GetMemoryWin32HandlePropertiesKHR =
         wddm_GetMemoryWin32HandlePropertiesKHR;
      device->vk.dispatch_table.GetMemoryWin32HandleKHR = wddm_GetMemoryWin32HandleKHR;
   }
   if (device->vk.enabled_extensions.EXT_external_memory_host)
      device->vk.dispatch_table.GetMemoryHostPointerPropertiesEXT =
         wddm_GetMemoryHostPointerPropertiesEXT;
   if (device->vk.enabled_extensions.EXT_external_memory_host ||
       device->vk.enabled_extensions.KHR_external_memory_win32)
      device->vk.dispatch_table.GetBufferMemoryRequirements2 =
         tu_wddm_GetBufferMemoryRequirements2;
   D3DKMT_CREATEDEVICE create = {};
   create.hAdapter = device->physical_device->wddm_adapter;
   NTSTATUS status = D3DKMTCreateDevice(&create);
   if (status >= 0) {
      w->handle = create.hDevice;
      w->paging.hDevice = w->handle;
      status = D3DKMTCreatePagingQueue(&w->paging);
   }
   if (status < 0) {
      if (w->handle) {
         D3DKMT_DESTROYDEVICE destroy = {};
         destroy.hDevice = w->handle;
         D3DKMTDestroyDevice(&destroy);
      }
      delete w;
      return vk_errorf(device, VK_ERROR_INITIALIZATION_FAILED, "WDDM device/paging creation: 0x%lx", status);
   }
   device->wddm = w;
   return VK_SUCCESS;
}

static void
wddm_device_finish(struct tu_device *device)
{
   if (!device->wddm)
      return;
   wddm_collect_retired(device);
   wddm_drain_reuse(device);
   /* All queue contexts have been closed. Lost devices may have markers
    * that will never signal. Leave those allocations and mappings to KMT
    * device teardown instead of explicitly releasing unfinished BOs.
    */
   std::vector<wddm_retired_bo> pending;
   AcquireSRWLockExclusive(&device->wddm->retire_lock);
   pending.swap(device->wddm->retired);
   ReleaseSRWLockExclusive(&device->wddm->retire_lock);
   for (const auto &completion : device->wddm->completions) {
      wddm_sync_finish(&device->vk, &completion.sync->base);
      free(completion.sync);
   }
   D3DDDI_DESTROYPAGINGQUEUE paging = {};
   paging.hPagingQueue = device->wddm->paging.hPagingQueue;
   D3DKMTDestroyPagingQueue(&paging);
   D3DKMT_DESTROYDEVICE destroy = {};
   destroy.hDevice = device->wddm->handle;
   D3DKMTDestroyDevice(&destroy);
   for (auto &entry : pending)
      free(entry.bo);
   if (device->wddm->profile.enabled)
      device->wddm->profile.report(true);
   delete device->wddm;
   device->wddm = NULL;
}

static int
wddm_queue_new(struct tu_device *dev, struct tu_queue *queue)
{
   uint32_t data[16] = {64, 3, 8, 65536, 0, 0, 0, 65536};
   D3DKMT_CREATECONTEXTVIRTUAL create = {};
   create.hDevice = dev->wddm->handle;
   create.EngineAffinity = 1;
   create.pPrivateDriverData = data;
   create.PrivateDriverDataSize = sizeof(data);
   NTSTATUS status = D3DKMTCreateContextVirtual(&create);
   if (status < 0) {
      mesa_loge("WDDM context creation: 0x%lx", status);
      return -1;
   }
   queue->msm_queue_id = create.hContext;
   queue->wddm_completion = (struct wddm_sync *)calloc(1, sizeof(struct wddm_sync));
   if (!queue->wddm_completion ||
       wddm_sync_init(&dev->vk, &queue->wddm_completion->base, 0) != VK_SUCCESS) {
      D3DKMT_DESTROYCONTEXT destroy = {};
      destroy.hContext = create.hContext;
      D3DKMTDestroyContext(&destroy);
      free(queue->wddm_completion);
      return -1;
   }
   queue->wddm_completion->base.flags = VK_SYNC_IS_TIMELINE;
   queue->wddm_completion->target = 0;
   dev->wddm->completions.push_back({queue->wddm_completion, create.hContext});
   return 0;
}

static void
wddm_queue_close(struct tu_device *dev, struct tu_queue *queue)
{
   D3DKMT_DESTROYCONTEXT destroy = {};
   destroy.hContext = queue->msm_queue_id;
   D3DKMTDestroyContext(&destroy);
   wddm_collect_retired(dev);
}

static VkResult
wddm_bo_unmap(struct tu_device *dev, struct tu_bo *bo, bool reserve)
{
   if (reserve)
      return VK_ERROR_MEMORY_MAP_FAILED;
   D3DKMT_UNLOCK2 unlock = {};
   unlock.hDevice = dev->wddm->handle;
   unlock.hAllocation = bo->gem_handle;
   if (D3DKMTUnlock2(&unlock) < 0)
      return VK_ERROR_MEMORY_MAP_FAILED;
   bo->map = NULL;
   return VK_SUCCESS;
}

static void
wddm_bo_release(struct tu_device *dev, struct tu_bo *bo)
{
   if (bo->map && !bo->wddm_host_ptr)
      wddm_bo_unmap(dev, bo, false);
   if (bo->iova || bo->wddm_reserved_va) {
      D3DKMT_FREEGPUVIRTUALADDRESS release = {};
      release.hAdapter = dev->physical_device->wddm_adapter;
      release.BaseAddress = bo->wddm_reserved_va ? bo->wddm_reserved_va : bo->iova;
      release.Size = bo->wddm_reserved_va ? bo->wddm_reserved_size : bo->size;
      D3DKMTFreeGpuVirtualAddress(&release);
   }
   if (bo->gem_handle || bo->wddm_shared_resource) {
      D3DKMT_DESTROYALLOCATION2 destroy = {};
      destroy.hDevice = dev->wddm->handle;
      destroy.Flags.SynchronousDestroy = bo->wddm_host_ptr;
      if (bo->wddm_shared_resource) {
         destroy.hResource = bo->wddm_shared_resource;
      } else {
         destroy.phAllocationList = &bo->gem_handle;
         destroy.AllocationCount = 1;
      }
      D3DKMTDestroyAllocation2(&destroy);
   }
   free(bo);
}

static bool
wddm_pm_layout_matches(const tu_image *image, uint64_t size,
                       const D3DDDI_OPENALLOCATIONINFO2 &allocation)
{
   if (!allocation.pPrivateDriverData || allocation.PrivateDriverDataSize != 304)
      return false;
   uint32_t data[76];
   memcpy(data, allocation.pPrivateDriverData, sizeof(data));
   const auto *l = &image->layout[0];
   const uint32_t pitch = fdl_pitch(l, 0);
   const uint32_t color = fdl_surface_offset(l, 0, 0);
   const uint32_t flags = fdl_ubwc_offset(l, 0, 0);
   bool valid = data[0] == sizeof(data) && data[4] == size && data[6] == 65536 &&
      data[15] == 0x200 &&
      data[17] == (image->vk.format == VK_FORMAT_R8G8B8A8_UNORM ?
                   DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM) &&
      data[18] == 2 && data[35] == 0x18 &&
      data[57] == image->vk.extent.width && data[58] == image->vk.extent.height &&
      data[59] == pitch && data[60] * 4ull == pitch && data[61] >= data[58] &&
      uint64_t(data[61]) * pitch == l->slices[0].size0 && data[62] == 1 &&
      data[63] == l->size && data[65] == l->size && flags == 0 &&
      data[68] && data[68] == l->ubwc_slices[0].size0 &&
      data[68] == l->ubwc_layer_size && data[68] == color &&
      data[69] == fdl_ubwc_pitch(l, 0) &&
      uint64_t(color) + l->slices[0].size0 == l->size;
   const char *info = getenv("TU_WSI_INFO");
   if (info && info[0] == '1')
      fprintf(stderr, "[Turnip WSI] QCT4.49 %ux%u UBWC flag=%u/%u color=%u/%u "
              "FDL=%llu allocation=%llu QCT=%u/%u/%u/%u/%u match=%d\n",
              data[57], data[58], flags, fdl_ubwc_pitch(l, 0), color, pitch,
              (unsigned long long)l->size, (unsigned long long)size,
              data[68], data[69], data[59], data[61], data[63], valid);
   return valid;
}

/* KMT preserves the runtime payload across process boundaries. Check the
 * unrounded Vulkan size and type before mapping the page-rounded BO. */
struct wddm_opaque_info {
   uint32_t magic;
   uint32_t type;
   uint64_t size;
};

static VkResult
wddm_open_shared_bo(struct tu_device *dev, struct vk_object_base *base,
                    HANDLE handle, uint64_t size, const struct tu_image *native,
                    const char *name, struct tu_bo **out,
                    const wddm_opaque_info *opaque = nullptr)
{
   D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE query = {};
   query.hDevice = dev->wddm->handle;
   query.hNtHandle = handle;
   if (D3DKMTQueryResourceInfoFromNtHandle(&query) < 0 || query.NumAllocations != 1 ||
       (opaque && (query.PrivateRuntimeDataSize != sizeof(*opaque) ||
                   query.TotalPrivateDriverDataSize != 304)) ||
       (native && query.TotalPrivateDriverDataSize != 304))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   auto runtime = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[query.PrivateRuntimeDataSize]);
   auto resource = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[query.ResourcePrivateDriverDataSize]);
   auto allocations = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[query.TotalPrivateDriverDataSize]);
   if (!runtime || !resource || !allocations)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   auto bo = (struct tu_bo *)calloc(1, sizeof(struct tu_bo));
   if (!bo)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   D3DDDI_OPENALLOCATIONINFO2 allocation = {};
   D3DKMT_OPENRESOURCEFROMNTHANDLE open = {};
   open.hDevice = query.hDevice;
   open.hNtHandle = handle;
   open.NumAllocations = 1;
   open.pOpenAllocationInfo2 = &allocation;
   open.PrivateRuntimeDataSize = query.PrivateRuntimeDataSize;
   open.pPrivateRuntimeData = runtime.get();
   open.ResourcePrivateDriverDataSize = query.ResourcePrivateDriverDataSize;
   open.pResourcePrivateDriverData = resource.get();
   open.TotalPrivateDriverDataBufferSize = query.TotalPrivateDriverDataSize;
   open.pTotalPrivateDriverDataBuffer = allocations.get();
   NTSTATUS status = D3DKMTOpenResourceFromNtHandle(&open);
   if (status < 0 || !open.hResource || !allocation.hAllocation) {
      bo->wddm_shared_resource = open.hResource;
      wddm_bo_release(dev, bo);
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   }
   bo->wddm_shared_resource = open.hResource;
   bo->gem_handle = allocation.hAllocation;
   bo->size = size;
   if (opaque && (open.PrivateRuntimeDataSize != sizeof(*opaque) ||
                  memcmp(runtime.get(), opaque, sizeof(*opaque)) ||
                  allocation.PrivateDriverDataSize != 304 ||
                  !allocation.pPrivateDriverData ||
                  static_cast<const uint32_t *>(allocation.pPrivateDriverData)[4] != size)) {
      wddm_bo_release(dev, bo);
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   }
   if (native && !wddm_pm_layout_matches(native, size, allocation)) {
      wddm_bo_release(dev, bo);
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   }

   D3DDDI_MAPGPUVIRTUALADDRESS map = {};
   map.hPagingQueue = dev->wddm->paging.hPagingQueue;
   map.hAllocation = bo->gem_handle;
   map.SizeInPages = bo->size / 4096;
   map.MinimumAddress = dev->physical_device->va_start;
   map.MaximumAddress = map.MinimumAddress + dev->physical_device->va_size - 1;
   map.Protection.Write = 1;
   status = D3DKMTMapGpuVirtualAddress(&map);
   if (status >= 0)
      status = wddm_finish_mapping(dev, bo, map);
   if (status < 0 || (opaque && (!bo->iova || bo->iova % 65536)) ||
       (native && (!bo->iova || bo->iova % native->layout[0].base_align))) {
      wddm_bo_release(dev, bo);
      if (native || opaque)
         return VK_ERROR_INVALID_EXTERNAL_HANDLE;
      return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY,
                       "WDDM shared resource mapping/residency: 0x%lx", status);
   }

   bo->refcnt = 1;
   bo->base = base;
   bo->name = tu_debug_bos_add(dev, bo->size,
                              name);
   tu_dump_bo_init(dev, bo);
   *out = bo;
   return VK_SUCCESS;
}

VkResult
tu_wddm_import_native_bo(struct tu_device *dev, struct vk_object_base *base,
                         HANDLE handle, const struct tu_image *image,
                         uint64_t size, struct tu_bo **out)
{
   const auto &config = dev->physical_device->ubwc_config;
   if (config.highest_bank_bit != 16 || config.bank_swizzle_levels != 6 ||
       config.macrotile_mode != FDL_MACROTILE_8_CHANNEL ||
       (image->vk.format != VK_FORMAT_B8G8R8A8_UNORM &&
        image->vk.format != VK_FORMAT_B8G8R8A8_SRGB &&
        image->vk.format != VK_FORMAT_R8G8B8A8_UNORM) ||
       image->vk.tiling != VK_IMAGE_TILING_OPTIMAL ||
       !fdl_ubwc_enabled(&image->layout[0], 0) || !fdl_tile_mode(&image->layout[0], 0) ||
       size != align64(image->total_size, 65536) || size > UINT32_MAX)
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   return wddm_open_shared_bo(dev, base, handle, size, image, "Native UBWC", out);
}

VkResult
tu_wddm_import_resource(struct tu_device *dev, struct vk_object_base *base,
                        HANDLE handle, const struct tu_buffer *buffer,
                        const struct tu_image *image, struct tu_bo **out)
{
   ComPtr<ID3D12Resource> d3d_resource;
   D3D12_RESOURCE_DESC desc;
   if (!wddm_d3d12_resource_desc(dev, handle, d3d_resource, &desc))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   uint64_t required_size;
   if (image) {
      if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
          desc.Width != image->vk.extent.width || desc.Height != image->vk.extent.height ||
          wddm_d3d12_image_format(desc.Format) != image->vk.format)
         return VK_ERROR_INVALID_EXTERNAL_HANDLE;

      required_size = align64(image->total_size, image->layout[0].base_align);
   } else {
      if (desc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER || desc.Width != buffer->vk.size)
         return VK_ERROR_INVALID_EXTERNAL_HANDLE;

      required_size = buffer->vk.size;
   }

   auto allocation_info =
      dev->wddm->external_memory_device->GetResourceAllocationInfo(0, 1, &desc);
   if (allocation_info.SizeInBytes < required_size || allocation_info.SizeInBytes > UINT32_MAX ||
       (allocation_info.SizeInBytes & 4095))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   return wddm_open_shared_bo(dev, base, handle, allocation_info.SizeInBytes, NULL,
                              image ? "D3D12 shared image" : "D3D12 shared buffer", out);
}

static VkResult
wddm_create_bo(struct tu_device *dev, struct vk_object_base *base,
             struct tu_bo **out, uint64_t size, uint64_t alignment,
             uint64_t requested_va, VkMemoryPropertyFlags properties,
             enum tu_bo_alloc_flags flags, struct tu_sparse_vma *lazy,
             const char *name, void *host, const wddm_opaque_info *opaque)
{
   wddm_collect_retired(dev);
   if (lazy || size > UINT32_MAX - 65535)
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   alignment = MAX2(alignment, 65536);
   if (alignment & (alignment - 1))
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   if (requested_va && (requested_va & (MAX2(alignment, 4096) - 1)))
      return VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS;
   auto w = dev->wddm;
   if (requested_va && w->reuse_enabled)
      wddm_drain_reuse(dev);

   const uint64_t alloc_size = host ? size : align64(size, 65536);
   const bool reusable = w->reuse_enabled && !host && !opaque &&
      !requested_va && alignment == 65536 && flags == TU_BO_ALLOC_NO_FLAGS &&
      base && base->type == VK_OBJECT_TYPE_DEVICE_MEMORY &&
      properties == dev->physical_device->memory.types[0] &&
      alloc_size && alloc_size <= ARRAY_SIZE(w->reuse) * 65536;
   if (reusable) {
      if (auto cached = wddm_take_reusable(dev, alloc_size)) {
         cached->refcnt = 1;
         cached->base = base;
         cached->name = tu_debug_bos_add(dev, cached->size, name);
         tu_dump_bo_init(dev, cached);
         *out = cached;
         return VK_SUCCESS;
      }
   }

   auto bo = (struct tu_bo *)calloc(1, sizeof(struct tu_bo));
   if (!bo)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   bo->size = alloc_size;
   bo->wddm_reusable = reusable;
   alignas(8) uint32_t data[304 / 4] = {};
   data[0] = sizeof(data);
   data[4] = bo->size;
   data[6] = MAX2(alignment, 4096);
   data[14] = 1;
   data[52] = 7;
   if ((properties & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ||
       debug_get_bool_option("TU_WDDM_CACHED", false))
      data[15] = 1u << 7;
   data[57] = bo->size;
   data[58] = 1;
   data[59] = bo->size;
   data[60] = bo->size;
   data[61] = 1;
   data[62] = 1;
   data[63] = bo->size;
   data[65] = bo->size;
   D3DDDI_ALLOCATIONINFO2 info = {};
   info.pPrivateDriverData = data;
   info.PrivateDriverDataSize = sizeof(data);
   D3DKMT_CREATEALLOCATION create = {};
   create.hDevice = dev->wddm->handle;
   create.NumAllocations = 1;
   create.pAllocationInfo2 = &info;
   D3DKMT_CREATESTANDARDALLOCATION heap = {};
   if (host) {
      /* QCT private allocations silently ignore pSystemMem. Use the
       * WDDM existing heap path, with no private allocation descriptor. */
      info = {};
      info.pSystemMem = host;
      heap.Type = D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP;
      heap.ExistingHeapData.Size = size;
      create.Flags.StandardAllocation = 1;
      create.Flags.ExistingSysMem = 1;
      create.pStandardAllocation = &heap;
   } else if (opaque) {
      create.Flags.CreateResource = 1;
      create.Flags.CreateShared = 1;
      create.Flags.NtSecuritySharing = 1;
      create.pPrivateRuntimeData = opaque;
      create.PrivateRuntimeDataSize = sizeof(*opaque);
   }
   NTSTATUS status = D3DKMTCreateAllocation2(&create);
   if (status < 0 && host) {
      free(bo);
      return vk_errorf(dev, VK_ERROR_INVALID_EXTERNAL_HANDLE,
                       "WDDM existing heap: 0x%lx", status);
   }
   bo->gem_handle = info.hAllocation;
   bo->wddm_shared_resource = create.hResource;
   bo->wddm_host_ptr = host != nullptr;
   bo->map = host;
   bool address_failed = false;
   if (status >= 0) {
      D3DDDI_MAPGPUVIRTUALADDRESS map = {};
      map.hPagingQueue = dev->wddm->paging.hPagingQueue;
      map.hAllocation = bo->gem_handle;
      map.SizeInPages = bo->size / 4096;
      map.BaseAddress = requested_va;
      map.MinimumAddress = dev->physical_device->va_start;
      map.MaximumAddress = dev->physical_device->va_start + dev->physical_device->va_size - 1;
      map.Protection.Write = 1;
      uint64_t va_alignment = alignment;
      if (flags & TU_BO_ALLOC_NO_32B_ROLLOVER)
         va_alignment = MAX2(va_alignment, util_next_power_of_two64(bo->size));
      if (requested_va || va_alignment > 4096) {
         D3DDDI_RESERVEGPUVIRTUALADDRESS reserve = {};
         reserve.hAdapter = dev->physical_device->wddm_adapter;
         reserve.BaseAddress = requested_va;
         reserve.MinimumAddress = align64(map.MinimumAddress, 65536);
         reserve.MaximumAddress = (map.MaximumAddress + 1) & ~65535ULL;
         reserve.Size = requested_va ? bo->size : align64(bo->size, 65536) + va_alignment - 65536;
         status = D3DKMTReserveGpuVirtualAddress(&reserve);
         if (status >= 0) {
            bo->wddm_reserved_va = reserve.VirtualAddress;
            bo->wddm_reserved_size = reserve.Size;
            map.BaseAddress = requested_va ? requested_va : align64(reserve.VirtualAddress, va_alignment);
         }
      }
      if (status >= 0)
         status = D3DKMTMapGpuVirtualAddress(&map);
      address_failed = status < 0;
      if (status >= 0)
         status = wddm_finish_mapping(dev, bo, map);
   }
   if (status < 0) {
      mesa_loge("WDDM allocation %s size=%llu VA=0x%llx handle=%u VA-end=0x%llx mapping=%u failed: 0x%lx", name,
                (unsigned long long)size, (unsigned long long)bo->iova, bo->gem_handle,
                (unsigned long long)(dev->physical_device->va_start + dev->physical_device->va_size),
                address_failed, status);
      wddm_bo_release(dev, bo);
      if (requested_va && address_failed)
         return VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS;
      return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY, "WDDM allocation %s: 0x%lx", name, status);
   }
   /* Mesa 26.3.1 has no KMD unmap callback. Keep Lock2 paired with
    * Unlock2 at final allocation release, including repeated Vulkan maps. */
   bo->never_unmap = true;
   bo->refcnt = 1;
   bo->base = base;
   bo->name = tu_debug_bos_add(dev, bo->size, name);
   tu_dump_bo_init(dev, bo);
   *out = bo;
   return VK_SUCCESS;
}

static VkResult
wddm_bo_init(struct tu_device *dev, struct vk_object_base *base,
             struct tu_bo **out, uint64_t size, uint64_t alignment,
             uint64_t requested_va, VkMemoryPropertyFlags properties,
             enum tu_bo_alloc_flags flags, struct tu_sparse_vma *lazy,
             const char *name)
{
   return wddm_create_bo(dev, base, out, size, alignment, requested_va, properties,
                         flags, lazy, name, nullptr, nullptr);
}

VkResult
tu_wddm_allocate_external(struct tu_device *dev, struct tu_device_memory *mem,
                          const VkMemoryAllocateInfo *info)
{
   const auto type = mem->vk.import_handle_type;
   const auto exports = mem->vk.export_handle_types;
   const auto index = info->memoryTypeIndex;
   const auto size = info->allocationSize;
   const bool host = type == VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
   const auto opaque = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
   const auto *physical = dev->physical_device;
   const uint32_t mask = host ? physical->wddm_host_memory_types :
                                physical->wddm_external_memory_types;
   if (!size || size > UINT32_MAX - 65535 || index >= VK_MAX_MEMORY_TYPES ||
       !(mask & (1u << index)) || (type && exports) ||
       (mem->vk.alloc_flags & VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_CAPTURE_REPLAY_BIT))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   const auto *dedicated = vk_find_struct_const(info->pNext, MEMORY_DEDICATED_ALLOCATE_INFO);
   const auto *image = dedicated ? tu_image_from_handle(dedicated->image) : nullptr;
   const auto *buffer = dedicated ? tu_buffer_from_handle(dedicated->buffer) : nullptr;
   if ((image && (host || buffer || image->vk.external_handle_types != opaque ||
                  image->total_size > size)) ||
       (buffer && (buffer->wddm_external != (host ? type : opaque) || buffer->vk.size > size)))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   if (host) {
      if (!dev->vk.enabled_extensions.EXT_external_memory_host ||
          !wddm_host_range(mem->vk.host_ptr, size))
         return VK_ERROR_INVALID_EXTERNAL_HANDLE;
      return wddm_create_bo(dev, &mem->vk.base, &mem->bo, size, 0, 0,
                            physical->memory.types[index], TU_BO_ALLOC_NO_FLAGS,
                            nullptr, "Host allocation", mem->vk.host_ptr, nullptr);
   }

   if (!dev->vk.enabled_extensions.KHR_external_memory_win32 ||
       (type != opaque && exports != opaque))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   const wddm_opaque_info metadata = {0x31575554, index, size}; /* TUW1 */
   if (type == opaque) {
      const auto *import = vk_find_struct_const(info->pNext, IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR);
      if (!import || !import->handle || import->name)
         return VK_ERROR_INVALID_EXTERNAL_HANDLE;
      return wddm_open_shared_bo(dev, &mem->vk.base, import->handle,
                                 align64(size, 65536), nullptr, "Opaque import",
                                 &mem->bo, &metadata);
   }

   const auto *params = vk_find_struct_const(info->pNext, EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR);
   if (params && params->name)
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   VkResult result = wddm_create_bo(dev, &mem->vk.base, &mem->bo, size, 0, 0,
                                    physical->memory.types[index], TU_BO_ALLOC_SHAREABLE,
                                    nullptr, "Opaque export", nullptr, &metadata);
   if (result != VK_SUCCESS)
      return result;

   /* Consume optional security attributes now, while they are valid. */
   result = wddm_share(mem->bo->wddm_shared_resource,
                       params ? params->pAttributes : nullptr,
                       params ? params->dwAccess : GENERIC_ALL,
                       &mem->bo->wddm_export_handle);
   if (result != VK_SUCCESS) {
      tu_debug_bos_del(dev, mem->bo);
      tu_dump_bo_del(dev, mem->bo);
      wddm_bo_release(dev, mem->bo);
      mem->bo = nullptr;
   }
   return result;
}

static VkResult
wddm_bo_map(struct tu_device *dev, struct tu_bo *bo, void *address)
{
   if (address || bo->wddm_shared_resource)
      return VK_ERROR_MEMORY_MAP_FAILED;
   D3DKMT_LOCK2 lock = {};
   lock.hDevice = dev->wddm->handle;
   lock.hAllocation = bo->gem_handle;
   NTSTATUS status = D3DKMTLock2(&lock);
   if (status < 0)
      return vk_errorf(dev, VK_ERROR_MEMORY_MAP_FAILED, "WDDM Lock2: 0x%lx", status);
   bo->map = lock.pData;
   return VK_SUCCESS;
}

static void
wddm_bo_finish(struct tu_device *dev, struct tu_bo *bo)
{
   if (!p_atomic_dec_zero(&bo->refcnt))
      return;
   tu_debug_bos_del(dev, bo);
   tu_dump_bo_del(dev, bo);
   /* vkFreeMemory ends the borrow of the application's pages. Vulkan
    * requires the application to finish all uses before freeing them. */
   if (bo->wddm_host_ptr) {
      wddm_bo_release(dev, bo);
      return;
   }
   if (bo->wddm_export_handle) {
      CloseHandle(bo->wddm_export_handle);
      bo->wddm_export_handle = nullptr;
   }
   AcquireSRWLockExclusive(&dev->wddm->retire_lock);
   wddm_retired_bo entry = {bo, {}};
   for (const auto &completion : dev->wddm->completions)
      entry.values.push_back(completion.sync->target);
   dev->wddm->retired.push_back(std::move(entry));
   ReleaseSRWLockExclusive(&dev->wddm->retire_lock);
   wddm_collect_retired(dev);
}

static void wddm_bo_allow_dump(struct tu_device *, struct tu_bo *) {}
static int
wddm_timestamp_sample(struct tu_device *dev, uint64_t *value,
                      uint64_t *cpu_value, uint64_t *deviation)
{
   struct tu_bo *bo = NULL;
   if (wddm_bo_init(dev, &dev->vk.base, &bo, 65536, 65536, 0,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     TU_BO_ALLOC_NO_FLAGS, NULL, "timestamp calibration") != VK_SUCCESS)
      return -1;
   D3DKMT_CREATECONTEXTVIRTUAL context = {};
   struct wddm_sync sync = {};
   bool sync_created = false;
   int result = -1;
   uint32_t context_data[16] = {64, 3, 8, 65536, 0, 0, 0, 65536};
   context.hDevice = dev->wddm->handle;
   context.EngineAffinity = 1;
   context.pPrivateDriverData = context_data;
   context.PrivateDriverDataSize = sizeof(context_data);
   if (wddm_bo_map(dev, bo, NULL) == VK_SUCCESS &&
       D3DKMTCreateContextVirtual(&context) >= 0 &&
       wddm_sync_init(&dev->vk, &sync.base, 0) == VK_SUCCESS) {
      sync_created = true;
      auto words = (uint32_t *)bo->map;
      auto timestamp = (volatile uint64_t *)(words + 1024);
      *timestamp = 0;
      struct tu_cs cs;
      tu_cs_init_external(&cs, dev, words, words + 4, bo->iova, true);
      tu_cs_begin(&cs);
      tu_cs_reserve_space(&cs, 4);
      cs.reg_to_mem(bo->iova + 4096, CP_ALWAYS_ON_COUNTER(A6XX));
      tu_cs_end(&cs);
      uint32_t data[56] = {};
      data[0] = 0xccaabbee; data[2] = sizeof(data); data[4] = 3;
      data[13] = 0xfadcab01; data[14] = 52; data[17] = 1;
      data[26] = 0xfadcab02; data[27] = 112;
      data[28] = 0xcccc0001; data[29] = 104; data[38] = 1;
      data[49] = cs.cur - cs.start;
      data[50] = bo->iova; data[51] = bo->iova >> 32;
      data[54] = 0xfadcab00; data[55] = 8;
      D3DKMT_SUBMITCOMMAND submit = {};
      submit.Commands = bo->iova;
      submit.CommandLength = data[49] * 4;
      submit.BroadcastContextCount = 1;
      submit.BroadcastContext[0] = context.hContext;
      submit.pPrivateDriverData = data;
      submit.PrivateDriverDataSize = sizeof(data);
      MemoryBarrier();
      UINT64 one = 1;
      D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 signal = {};
      signal.BroadcastContextCount = 1;
      signal.BroadcastContextArray = &context.hContext;
      signal.ObjectCount = 1;
      signal.ObjectHandleArray = &sync.handle;
      signal.MonitoredFenceValueArray = &one;
      LARGE_INTEGER before, after, frequency;
      QueryPerformanceFrequency(&frequency);
      QueryPerformanceCounter(&before);
      if (D3DKMTSubmitCommand(&submit) >= 0 &&
          D3DKMTSignalSynchronizationObjectFromGpu2(&signal) >= 0 &&
          wddm_sync_wait(&dev->vk, &sync.base, 1, VK_SYNC_WAIT_COMPLETE,
                          os_time_get_absolute_timeout(5000000000ULL)) == VK_SUCCESS) {
         MemoryBarrier();
         *value = *timestamp;
         QueryPerformanceCounter(&after);
         if (cpu_value)
            *cpu_value = after.QuadPart;
         if (deviation)
            *deviation = (after.QuadPart - before.QuadPart) * 1000000000ULL / frequency.QuadPart + 53;
         result = 0;
      }
   }
   if (context.hContext) {
      D3DKMT_DESTROYCONTEXT destroy = {};
      destroy.hContext = context.hContext;
      D3DKMTDestroyContext(&destroy);
   }
   if (sync_created)
      wddm_sync_finish(&dev->vk, &sync.base);
   tu_debug_bos_del(dev, bo);
   tu_dump_bo_del(dev, bo);
   wddm_bo_release(dev, bo);
   return result;
}

static int
wddm_timestamp(struct tu_device *dev, uint64_t *value)
{
   return wddm_timestamp_sample(dev, value, NULL, NULL);
}

static int wddm_suspend_count(struct tu_device *, uint64_t *value) { *value = 0; return 0; }

static void
wddm_dump_pm4_syncs(FILE *file, const char *kind, const wddm_pm4_sync *syncs,
                   uint32_t count)
{
   for (uint32_t i = 0; i < MIN2(count, wddm_pm4_max_syncs); i++) {
      const auto &sync = syncs[i];
      fprintf(file, "  %s[%u] handle=%u is_timeline=%u cpu_value_before_submit=%llu "
                    "%s_value=%llu\n",
              kind, i, sync.handle, (unsigned)sync.is_timeline,
              (unsigned long long)sync.cpu_value_before_submit, kind,
              (unsigned long long)sync.value);
   }
}

static void
wddm_dump_pm4(const wddm_pm4_ring &ring, D3DKMT_HANDLE device)
{
   const char *path = getenv("TU_WDDM_FAILURE_LOG");
   if (!path)
      return;
   const std::string dump_path = std::string(path) + ".pm4.txt";
   FILE *file = fopen(dump_path.c_str(), "a");
   if (!file)
      return;

   fprintf(file, "device=%u submissions=%zu\n", device, ring.count);
   for (size_t i = 0; i < ring.count; i++) {
      const auto &submit = ring.submits[ring.order[i]];
      const auto &info = submit.info;
      const size_t captured_ibs = MIN2(info.ib_count, wddm_pm4_max_ibs);
      fprintf(file, "submit_number=%u context=%u fence=%llu completed_before_submit=%llu "
                    "wait_count=%u signal_count=%u ib_count=%zu total_bytes=%llu captured_ibs=%zu\n",
              info.number, info.context, (unsigned long long)info.fence,
              (unsigned long long)submit.completed_before_submit, info.wait_count,
              info.signal_count, info.ib_count, (unsigned long long)info.ib_bytes,
              captured_ibs);
      wddm_dump_pm4_syncs(file, "wait", submit.waits, info.wait_count);
      wddm_dump_pm4_syncs(file, "signal", submit.signals, info.signal_count);
      const uint32_t *dwords = submit.dwords;
      for (size_t j = 0; j < captured_ibs; j++) {
         const auto &ib = submit.ibs[j];
         fprintf(file, "  IB[%zu] iova=0x%llx full_size=%u copied_bytes=%zu\n",
                 j, (unsigned long long)ib.iova, ib.full_size, ib.copied_bytes);
         const size_t count = ib.copied_bytes / sizeof(*dwords);
         for (size_t k = 0; k < count; k++)
            fprintf(file, "%s0x%08x%c", k % 8 == 0 ? "    " : "", *dwords++,
                    k % 8 == 7 || k + 1 == count ? '\n' : ' ');
      }
   }
   fclose(file);
}

static VkResult wddm_check_status(struct tu_device *dev)
{
   D3DKMT_GETDEVICESTATE state = {};
   state.hDevice = dev->wddm->handle;
   state.StateType = D3DKMT_DEVICESTATE_EXECUTION;
   NTSTATUS status = D3DKMTGetDeviceState(&state);
   if (status < 0 || state.ExecutionState != D3DKMT_DEVICEEXECUTION_ACTIVE) {
      auto w = dev->wddm;
      if (w->log_failures) {
         std::unique_ptr<wddm_pm4_ring> snapshot;
         AcquireSRWLockExclusive(&w->retire_lock);
         if (!w->hang_dumped) {
            w->hang_dumped = true;
            snapshot = std::move(w->pm4_ring);
         }
         ReleaseSRWLockExclusive(&w->retire_lock);

         wddm_log_failure("GetDeviceState", status, state.ExecutionState);
         D3DKMT_GETDEVICESTATE fault = {};
         fault.hDevice = state.hDevice;
         fault.StateType = D3DKMT_DEVICESTATE_PAGE_FAULT;
         NTSTATUS fault_status = D3DKMTGetDeviceState(&fault);
         AcquireSRWLockShared(&w->retire_lock);
         const auto &last = w->last_submit;
         wddm_log_diagnostic("device=%u submit=%u ctx=%u IBs=%zu bytes=%llu fence=%llu waits=%u signals=%u retired=%zu",
                             state.hDevice, last.number, last.context, last.ib_count,
                             (unsigned long long)last.ib_bytes, (unsigned long long)last.fence,
                             last.wait_count, last.signal_count, w->retired.size());
         for (const auto &completion : w->completions) {
            wddm_log_diagnostic("  ctx=%u fence_handle=%u completed=%llu submitted=%llu",
                                completion.context, completion.sync->handle,
                                (unsigned long long)*completion.sync->cpu,
                                (unsigned long long)completion.sync->target);
         }
         ReleaseSRWLockShared(&w->retire_lock);
         wddm_log_diagnostic("fault status=0x%08lx VA=0x%llx stage=%u seq=%llu",
                             (unsigned long)fault_status,
                            (unsigned long long)fault.PageFaultState.FaultedVirtualAddress,
                            (unsigned)fault.PageFaultState.FaultedPipelineStage,
                            (unsigned long long)fault.PageFaultState.FaultedPrimitiveAPISequenceNumber);
         if (snapshot)
            wddm_dump_pm4(*snapshot, state.hDevice);
      }
      return vk_device_set_lost(&dev->vk, "WDDM device is not active");
   }
   return VK_SUCCESS;
}


using wddm_submit = std::vector<struct tu_cs_entry>;

static void
wddm_record_pm4(wddm_pm4_ring &ring, const wddm_submit_diagnostic &info,
                const wddm_sync &completion, const wddm_submit &entries,
                const struct vk_sync_wait *waits, const struct vk_sync_signal *signals)
{
   const uint64_t completed_before_submit = *completion.cpu;
   size_t pending = 0;
   for (size_t i = 0; i < ring.count; i++) {
      const auto &previous = ring.submits[ring.order[i]];
      /* Completion values are local to a queue. UINT64_MAX indicates loss. */
      const uint64_t completed = previous.completion_cpu == completion.cpu ?
         completed_before_submit : *previous.completion_cpu;
      if (completed != UINT64_MAX && previous.info.fence <= completed)
         continue;
      std::swap(ring.order[pending++], ring.order[i]);
   }
   ring.count = pending;
   if (ring.count == wddm_pm4_max_submits) {
      /* Preserve the first 32 pending submits and roll the remaining slots. */
      std::rotate(ring.order + wddm_pm4_pinned_submits,
                  ring.order + wddm_pm4_pinned_submits + 1,
                  ring.order + ring.count);
      ring.count--;
   }

   auto &submit = ring.submits[ring.order[ring.count++]];
   submit.info = info;
   submit.completion_cpu = completion.cpu;
   submit.completed_before_submit = completed_before_submit;

   for (uint32_t i = 0; i < MIN2(info.wait_count, wddm_pm4_max_syncs); i++) {
      const auto *sync = (const wddm_sync *)waits[i].sync;
      const bool is_timeline = sync->base.flags & VK_SYNC_IS_TIMELINE;
      uint64_t value = is_timeline ? waits[i].wait_value : sync->target;
      if (!is_timeline) {
         for (uint32_t j = 0; j < i; j++)
            value += waits[j].sync == &sync->base;
      }
      submit.waits[i] = {sync->handle, is_timeline, *sync->cpu, value};
   }

   for (uint32_t i = 0; i < MIN2(info.signal_count, wddm_pm4_max_syncs); i++) {
      const auto *sync = (const wddm_sync *)signals[i].sync;
      const bool is_timeline = sync->base.flags & VK_SYNC_IS_TIMELINE;
      uint64_t value = is_timeline ? signals[i].signal_value : sync->target;
      if (!is_timeline) {
         /* Each GPU wait on this binary sync advances its signal target. */
         for (uint32_t j = 0; j < info.wait_count; j++)
            value += waits[j].sync == &sync->base;
      }
      submit.signals[i] = {sync->handle, is_timeline, *sync->cpu, value};
   }

   size_t stored_bytes = 0;
   for (size_t i = 0; i < MIN2(entries.size(), wddm_pm4_max_ibs); i++) {
      const auto &entry = entries[i];
      auto &ib = submit.ibs[i];
      ib = {entry.bo->iova + entry.offset, entry.size, 0};
      const auto *map = static_cast<const uint8_t *>(entry.bo->map);
      if (!map || entry.offset >= entry.bo->size)
         continue;

      size_t bytes = MIN2(entry.size, wddm_pm4_max_ib_bytes);
      bytes = MIN2(bytes, entry.bo->size - entry.offset);
      bytes = MIN2(bytes, wddm_pm4_max_submit_bytes - stored_bytes);
      ib.copied_bytes = bytes - bytes % sizeof(uint32_t);
      if (ib.copied_bytes) {
         memcpy(submit.dwords + stored_bytes / sizeof(uint32_t),
                map + entry.offset, ib.copied_bytes);
         stored_bytes += ib.copied_bytes;
      }
   }
}

static void *wddm_submit_create(struct tu_device *) { return new wddm_submit; }
static void wddm_submit_finish(struct tu_device *, void *submit) { delete (wddm_submit *)submit; }
static void wddm_submit_add(struct tu_device *, void *submit, struct tu_cs_entry *entries, unsigned count)
{
   auto s = (wddm_submit *)submit;
   if (count)
      s->insert(s->end(), entries, entries + count);
}

static VkResult
wddm_queue_submit(struct tu_queue *queue, void *submission,
                   struct vk_sync_wait *waits, uint32_t wait_count,
                   struct vk_sync_signal *signals, uint32_t signal_count,
                   struct tu_u_trace_submission_data *)
{
   auto dev = queue->device;
   auto entries = (wddm_submit *)submission;
   static const auto trace_app = []() -> std::optional<std::string> {
      const char *value = getenv("TU_WDDM_TRACE_APP");
      if (value)
         return std::string(value);
      return std::nullopt;
   }();
   const char *app = dev->instance->vk.app_info.app_name;
   const bool trace = trace_app && app && strstr(app, trace_app->c_str());
   static const bool split = debug_get_bool_option("TU_WDDM_SPLIT_IB", false);
   if (!split && entries->size() > (65536 - 200) / 24)
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   for (const auto &entry : *entries) {
      if (entry.size / 4 >= (1u << 20))
         return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   }

   const uint32_t count = split ? 1 : entries->size();
   const uint32_t size = 200 + count * 24;
   uint32_t stack_data[512];
   std::vector<uint32_t> heap_data;
   uint32_t *data = stack_data;
   if (!entries->empty()) {
      if (size <= sizeof(stack_data)) {
         memset(stack_data, 0, size);
      } else {
         heap_data.resize(size / sizeof(uint32_t));
         data = heap_data.data();
      }
   }

   D3DKMT_HANDLE stack_handles[16];
   UINT64 stack_values[16];
   std::vector<D3DKMT_HANDLE> heap_handles;
   std::vector<UINT64> heap_values;
   auto handles = stack_handles;
   auto values = stack_values;
   const uint32_t sync_count = trace ? 1 : MAX2(wait_count, signal_count + 1);
   if (sync_count > ARRAY_SIZE(stack_handles)) {
      heap_handles.resize(sync_count);
      heap_values.resize(sync_count);
      handles = heap_handles.data();
      values = heap_values.data();
   }

   /* Reserve the final marker before queuing any work. BO retirement can
    * run during submission, including while the GPU signals Vulkan fences.
    * A split trace inserts intermediate markers but still retires against
    * the final one. Any KMT failure after this point loses the device.
    */
   auto w = dev->wddm;
   auto completion = queue->wddm_completion;
   const uint64_t final_fence = queue->gfx_timepoint + 1 +
                                (split && trace ? entries->size() : 0);
   AcquireSRWLockExclusive(&w->retire_lock);
   completion->target = final_fence;
   if (w->log_failures) {
      uint64_t bytes = 0;
      for (const auto &entry : *entries)
         bytes += entry.size;
      w->last_submit = {dev->submit_count + 1, queue->msm_queue_id,
                        entries->size(), bytes, final_fence, wait_count, signal_count};
      if (w->pm4_ring)
         wddm_record_pm4(*w->pm4_ring, w->last_submit, *completion, *entries,
                         waits, signals);
   }
   ReleaseSRWLockExclusive(&w->retire_lock);

   if (trace)
      wddm_log_diagnostic("submit=%u ctx=%u IBs=%zu waits=%u signals=%u completion=%llu/%llu",
                         dev->submit_count, queue->msm_queue_id, entries->size(), wait_count,
                         signal_count, (unsigned long long)*queue->wddm_completion->cpu,
                         (unsigned long long)queue->gfx_timepoint);
   for (uint32_t first = 0; first < wait_count;) {
      const uint32_t batch = trace ? 1 : wait_count;
      for (uint32_t i = 0; i < batch; i++) {
         const auto &entry = waits[first + i];
         auto sync = (struct wddm_sync *)entry.sync;
         handles[i] = sync->handle;
         values[i] = (sync->base.flags & VK_SYNC_IS_TIMELINE) ? entry.wait_value : sync->target;
         if (trace)
            wddm_log_diagnostic("  wait handle=%u counter=%llu target=%llu", sync->handle,
                               (unsigned long long)*sync->cpu, (unsigned long long)values[i]);
      }
      D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU wait = {};
      wait.hContext = queue->msm_queue_id;
      wait.ObjectCount = batch;
      wait.ObjectHandleArray = handles;
      wait.MonitoredFenceValueArray = values;
      NTSTATUS status = D3DKMTWaitForSynchronizationObjectFromGpu(&wait);
      if (status < 0) {
         wddm_log_failure("WaitForSynchronizationObjectFromGpu", status, first);
         wddm_check_status(dev);
         return vk_device_set_lost(&dev->vk, "WDDM GPU wait failed");
      }
      for (uint32_t i = 0; i < batch; i++) {
         auto sync = (struct wddm_sync *)waits[first + i].sync;
         if (!(sync->base.flags & VK_SYNC_IS_TIMELINE))
            sync->target++;
      }
      first += batch;
   }
   for (size_t first = 0; first < entries->size();) {
      data[0] = 0xccaabbee;
      data[2] = size;
      data[4] = 3;
      data[13] = 0xfadcab01;
      data[14] = 52;
      data[17] = split ? InterlockedIncrement(&dev->wddm->submission_sequence) :
                         dev->submit_count + 1;
      data[26] = 0xfadcab02;
      data[27] = 88 + count * 24;
      data[28] = 0xcccc0001;
      data[29] = 80 + count * 24;
      data[38] = count;
      for (uint32_t i = 0; i < count; i++) {
         const auto &entry = (*entries)[first + i];
         uint64_t address = entry.bo->iova + entry.offset;
         data[49 + 6 * i] = entry.size / 4;
         data[50 + 6 * i] = address;
         data[51 + 6 * i] = address >> 32;
      }
      data[size / 4 - 2] = 0xfadcab00;
      data[size / 4 - 1] = 8;
      D3DKMT_SUBMITCOMMAND submit = {};
      submit.Commands = (*entries)[first].bo->iova + (*entries)[first].offset;
      submit.CommandLength = (*entries)[first].size;
      submit.BroadcastContextCount = 1;
      submit.BroadcastContext[0] = queue->msm_queue_id;
      submit.pPrivateDriverData = data;
      submit.PrivateDriverDataSize = size;
      MemoryBarrier();
      NTSTATUS status = D3DKMTSubmitCommand(&submit);
      if (status < 0) {
         wddm_log_failure("SubmitCommand", status, count);
         mesa_loge("WDDM submit/fence failed: 0x%lx, IB count=%u", status, count);
         wddm_check_status(dev);
         return vk_device_set_lost(&dev->vk, "WDDM submit/fence failed: 0x%lx", status);
      }
      if (split && trace) {
         uint64_t value = ++queue->gfx_timepoint;
         D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 marker = {};
         marker.BroadcastContextCount = 1;
         marker.BroadcastContextArray = &queue->msm_queue_id;
         marker.ObjectCount = 1;
         marker.ObjectHandleArray = &completion->handle;
         marker.MonitoredFenceValueArray = &value;
         NTSTATUS marker_status = D3DKMTSignalSynchronizationObjectFromGpu2(&marker);
         wddm_log_diagnostic("  IB %zu/%zu VA=%llx dwords=%u marker=%llu status=%08lx",
                            first, entries->size(), (unsigned long long)submit.Commands,
                            submit.CommandLength / 4, (unsigned long long)value,
                            (unsigned long)marker_status);
         if (marker_status < 0) {
            wddm_check_status(dev);
            return vk_device_set_lost(&dev->vk, "WDDM IB diagnostic marker failed");
         }
         const uint64_t deadline = os_time_get_nano() + 8000000000ull;
         VkResult result = wddm_sync_wait(&dev->vk, &completion->base, value,
                                          VK_SYNC_WAIT_COMPLETE, deadline);
         wddm_log_diagnostic("  IB %zu completion counter=%llu status=%d",
                            first, (unsigned long long)*completion->cpu, result);
         if (result != VK_SUCCESS)
            return vk_device_set_lost(&dev->vk, "WDDM IB diagnostic wait failed");
      }
      first += count;
   }
   for (uint32_t first = 0; first <= signal_count;) {
      const uint32_t batch = trace ? 1 : signal_count + 1;
      for (uint32_t i = 0; i < batch; i++) {
         const uint32_t index = first + i;
         auto sync = index < signal_count ? (struct wddm_sync *)signals[index].sync : completion;
         handles[i] = sync->handle;
         values[i] = index < signal_count ?
            ((sync->base.flags & VK_SYNC_IS_TIMELINE) ? signals[index].signal_value : sync->target) :
            final_fence;
         if (trace)
            wddm_log_diagnostic("  signal handle=%u counter=%llu target=%llu", sync->handle,
                               (unsigned long long)*sync->cpu, (unsigned long long)values[i]);
      }
      D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 signal = {};
      signal.BroadcastContextCount = 1;
      signal.BroadcastContextArray = &queue->msm_queue_id;
      signal.Flags.AllowFenceRewind = first < signal_count;
      signal.ObjectCount = batch;
      signal.ObjectHandleArray = handles;
      signal.MonitoredFenceValueArray = values;
      NTSTATUS status = D3DKMTSignalSynchronizationObjectFromGpu2(&signal);
      if (status < 0) {
         wddm_log_failure("SignalSynchronizationObjectFromGpu2", status, first);
         wddm_check_status(dev);
         return vk_device_set_lost(&dev->vk, "WDDM GPU signal failed");
      }
      first += batch;
   }
   queue->gfx_timepoint = final_fence;
   queue->fence = (uint32_t)queue->gfx_timepoint;
   wddm_collect_retired(dev);
   if (w->profile.enabled)
      w->profile.report(false);
   if (unlikely(*completion->cpu == UINT64_MAX))
      return wddm_check_status(dev);
   return VK_SUCCESS;
}

static VkResult wddm_queue_wait(struct tu_queue *queue, uint32_t fence, uint64_t timeout)
{
   if (!queue->gfx_timepoint)
      return wddm_check_status(queue->device);
   uint64_t value = queue->gfx_timepoint - (uint32_t)((uint32_t)queue->gfx_timepoint - fence);
   return wddm_sync_wait(&queue->device->vk, &queue->wddm_completion->base,
                         value, VK_SYNC_WAIT_COMPLETE, os_time_get_absolute_timeout(timeout));
}

static const struct tu_knl wddm_knl = {
   .name = "wddm",
   .device_init = wddm_device_init,
   .device_finish = wddm_device_finish,
   .device_get_gpu_timestamp = wddm_timestamp,
   .device_get_suspend_count = wddm_suspend_count,
   .device_check_status = wddm_check_status,
   .submitqueue_new = wddm_queue_new,
   .submitqueue_close = wddm_queue_close,
   .bo_init = wddm_bo_init,
   .bo_map = wddm_bo_map,
   .bo_allow_dump = wddm_bo_allow_dump,
   .bo_finish = wddm_bo_finish,
   .submit_create = wddm_submit_create,
   .submit_finish = wddm_submit_finish,
   .submit_add_entries = wddm_submit_add,
   .queue_submit = wddm_queue_submit,
   .queue_wait_fence = wddm_queue_wait,
};

void
tu_knl_wddm_physical_finish(struct tu_physical_device *device)
{
   if (device->wddm_adapter) {
      D3DKMT_CLOSEADAPTER close = {};
      close.hAdapter = device->wddm_adapter;
      D3DKMTCloseAdapter(&close);
      device->wddm_adapter = 0;
   }
}

static VkResult
wddm_add_adapter(struct tu_instance *instance, D3DKMT_ADAPTERINFO *adapter)
{
   D3DKMT_ADAPTERREGISTRYINFO registry = {};
   D3DKMT_QUERYADAPTERINFO query = {};
   query.hAdapter = adapter->hAdapter;
   query.Type = KMTQAITYPE_ADAPTERREGISTRYINFO;
   query.pPrivateDriverData = &registry;
   query.PrivateDriverDataSize = sizeof(registry);
   if (D3DKMTQueryAdapterInfo(&query) < 0 ||
       (!wcsstr(registry.AdapterString, L"Qualcomm") &&
        !wcsstr(registry.AdapterString, L"Adreno")))
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   alignas(8) uint32_t data[1840 / 4] = {};
   query.Type = KMTQAITYPE_UMDRIVERPRIVATE;
   query.pPrivateDriverData = data;
   query.PrivateDriverDataSize = sizeof(data);
   if (D3DKMTQueryAdapterInfo(&query) < 0)
      return VK_ERROR_INCOMPATIBLE_DRIVER;
   if (data[1] != 4 || data[2] != 49 || data[4] != 0x5002b2 ||
       data[400 / 4] != 0x400000)
      return vk_errorf(instance, VK_ERROR_INCOMPATIBLE_DRIVER,
                       "Unsupported QCT interface %u.%u chip 0x%x",
                       data[1], data[2], data[4]);

   struct tu_physical_device *device = (struct tu_physical_device *)
      vk_zalloc(&instance->vk.alloc, sizeof(*device), 8,
                VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE);
   if (!device)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   device->instance = instance;
   device->local_fd = -1;
   device->master_fd = -1;
   device->kgsl_dma_fd = -1;
   device->dev_id.chip_id = 0x06090000;
   device->dev_id.gpu_id = 690;
   device->gmem_base = 0;
   device->has_preemption = !debug_get_bool_option("TU_WDDM_DISABLE_PREEMPTION", false);
   device->has_iova_align = true;
   memcpy(device->device_luid, &adapter->AdapterLuid, VK_LUID_SIZE);
   device->has_device_luid = true;
   device->gmem_size = data[400 / 4];
   device->uche_trap_base = 0x1fffffffff000ULL;
   device->submitqueue_priority_count = 1;
   device->has_cached_coherent_memory = true;
   device->heap.size = tu_get_system_heap_size(device);
   device->heap.flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
   /* Offset 960 is zero on QCT 4.49. Keep the existing GSL window
    * within the 48-bit process address space verified by wddm_probe. */
   device->va_start = 1ULL << 32;
   device->va_size = 1ULL << 36;
   device->ubwc_config.highest_bank_bit = 16;
   device->ubwc_config.bank_swizzle_levels = 0x6;
   device->ubwc_config.macrotile_mode = FDL_MACROTILE_8_CHANNEL;
   unsigned sync_type_count = 0;
   if (debug_get_bool_option("TU_WDDM_EXTERNAL_FENCE", true))
      device->sync_types[sync_type_count++] = &wddm_external_fence_type;
   device->sync_types[sync_type_count++] =
      debug_get_bool_option("TU_WDDM_EXTERNAL_SEMAPHORE", true) ?
         &wddm_external_timeline_type : &wddm_timeline_type;
   device->sync_types[sync_type_count++] = &wddm_sync_type;
   device->sync_types[sync_type_count] = NULL;
   instance->knl = &wddm_knl;

   VkResult result = tu_physical_device_init(device, instance);
   if (result != VK_SUCCESS) {
      vk_free(&instance->vk.alloc, device);
      return result;
   }
   device->wsi_device.win32.import_native_image = tu_wddm_import_native_image;
   device->wddm_adapter = adapter->hAdapter;
   adapter->hAdapter = 0;
   list_addtail(&device->vk.link, &instance->vk.physical_devices.list);
   return VK_SUCCESS;
}

VkResult
tu_knl_wddm_load(struct tu_instance *instance)
{
   D3DKMT_ENUMADAPTERS2 enumeration = {};
   if (D3DKMTEnumAdapters2(&enumeration) < 0)
      return VK_ERROR_INITIALIZATION_FAILED;
   std::vector<D3DKMT_ADAPTERINFO> adapters(enumeration.NumAdapters);
   enumeration.pAdapters = adapters.data();
   if (D3DKMTEnumAdapters2(&enumeration) < 0)
      return VK_ERROR_INITIALIZATION_FAILED;

   VkResult result = VK_SUCCESS;
   for (UINT i = 0; i < enumeration.NumAdapters; i++) {
      if (result == VK_SUCCESS) {
         VkResult added = wddm_add_adapter(instance, &adapters[i]);
         if (added != VK_SUCCESS && added != VK_ERROR_INCOMPATIBLE_DRIVER)
            result = added;
      }
      if (adapters[i].hAdapter) {
         D3DKMT_CLOSEADAPTER close = {};
         close.hAdapter = adapters[i].hAdapter;
         D3DKMTCloseAdapter(&close);
      }
   }
   return result;
}
