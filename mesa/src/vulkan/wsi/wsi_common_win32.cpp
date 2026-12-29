/*
 * Copyright © 2015 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "util/cnd_monotonic.h"
#include "util/timespec.h"
#include "util/u_thread.h"
#include "vk_device.h"
#include "vk_format.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_util.h"
#include "wsi_common_entrypoints.h"
#include "wsi_common_private.h"

#include <dxgi1_5.h>
#include <d3d11.h>
#include <directx/d3d12.h>
#include <dxguids/dxguids.h>

#include <dcomp.h>
#include <d3d11_1.h>
#include <Presentation.h>
#include <wrl/client.h>
#include <new>

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"      // warning: cast to pointer from integer of different size
#endif

/* Inline COM IIDs to avoid static link dependencies on dxguid/d3d11 */
static const GUID TU_IID_IDXGIDevice     = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
static const GUID TU_IID_IDXGIAdapter    = { 0x2411e7e1, 0x12ac, 0x4ccf, { 0xbd, 0x14, 0x97, 0x98, 0xe8, 0x53, 0x4d, 0xc0 } };
static const GUID TU_IID_IDXGIFactory2   = { 0x50c83a1c, 0xe072, 0x4c48, { 0x87, 0xb0, 0x36, 0x30, 0xfa, 0x36, 0xa6, 0xd0 } };
static const GUID TU_IID_IDXGIFactory5   = { 0x7632e1f5, 0xee65, 0x4dca, { 0x87, 0xfd, 0x84, 0xcd, 0x75, 0xf8, 0x83, 0x8d } };
static const GUID TU_IID_ID3D11Texture2D = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };

struct wsi_win32;

struct wsi_win32 {
   struct wsi_interface                     base;

   struct wsi_device *wsi;

   const VkAllocationCallbacks *alloc;
   VkPhysicalDevice physical_device;
   struct {
      IDXGIFactory4 *factory;
      IDCompositionDevice *dcomp;
   } dxgi;
   struct {
      mtx_t mutex;
      bool mutex_init;
      bool initialized;
      bool available;
      bool allow_tearing;
      HMODULE d3d11_mod;
      ID3D11Device *device;
      ID3D11DeviceContext *context;
      IDXGIFactory2 *factory;
   } d3d11;
};

enum wsi_win32_image_state {
   WSI_IMAGE_IDLE,
   WSI_IMAGE_DRAWING,
   WSI_IMAGE_QUEUED,
   WSI_IMAGE_PRESENTED,
};

struct wsi_win32_image {
   struct wsi_image base;
   uint64_t present_id;
   struct wsi_win32_image *next_present;
   enum wsi_win32_image_state state;
   struct wsi_win32_swapchain *chain;
   struct {
      ID3D12Resource *swapchain_res;
   } dxgi;
   struct {
      HDC dc;
      HBITMAP bmp;
      int bmp_row_pitch;
      void *ppvBits;
   } sw;
};

struct wsi_win32_surface {
   VkIcdSurfaceWin32 base;

   /* The first time a swapchain is created against this surface, a DComp
    * target/visual will be created for it and that swapchain will be bound.
    * When a new swapchain is created, we delay changing the visual's content
    * until that swapchain has completed its first present once, otherwise the
    * window will flash white. When the currently-bound swapchain is destroyed,
    * the visual's content is unset.
    */
   IDCompositionTarget *target;
   IDCompositionVisual *visual;
   struct wsi_win32_swapchain *current_swapchain;
   volatile LONG pm_failed;
};

struct wsi_win32_swapchain {
   struct wsi_swapchain         base;
   IDXGISwapChain3            *dxgi;
   struct wsi_win32           *wsi;
   wsi_win32_surface          *surface;
   mtx_t                      acquire_mutex;
   struct u_cnd_monotonic     acquire_cond;
   uint64_t                   completed_present_id; /* acquire_mutex */
   VkResult                     status;
   VkExtent2D                 extent;
   VkFormat                   image_format;
   uint32_t                   created_client_w;
   uint32_t                   created_client_h;
   HWND wnd;
   HDC chain_dc;
   struct wsi_win32_pm *pm;
   struct {
      IDXGISwapChain1        *swapchain;
      bool                    enabled;
      bool                    allow_tearing;
   } d3d11;
   struct {
      bool                    enabled;
      bool                    stop;
      thrd_t                  thread;
      mtx_t                   mutex;
      cnd_t                   cond;
      struct wsi_win32_image *head;
      struct wsi_win32_image *tail;
   } present_worker;
   struct wsi_win32_image     images[0];
};

VKAPI_ATTR VkBool32 VKAPI_CALL
wsi_GetPhysicalDeviceWin32PresentationSupportKHR(VkPhysicalDevice physicalDevice,
                                                 uint32_t queueFamilyIndex)
{
   VK_FROM_HANDLE(vk_physical_device, pdevice, physicalDevice);
   struct wsi_device *wsi_device = pdevice->wsi_device;
   return (wsi_device->queue_supports_blit & BITFIELD64_BIT(queueFamilyIndex)) != 0;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_CreateWin32SurfaceKHR(VkInstance _instance,
                          const VkWin32SurfaceCreateInfoKHR *pCreateInfo,
                          const VkAllocationCallbacks *pAllocator,
                          VkSurfaceKHR *pSurface)
{
   VK_FROM_HANDLE(vk_instance, instance, _instance);
   wsi_win32_surface *surface;

   assert(pCreateInfo->sType == VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR);

   surface = (wsi_win32_surface *)vk_zalloc2(&instance->alloc, pAllocator, sizeof(*surface), 8,
                        VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);

   if (surface == NULL)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   surface->base.base.platform = VK_ICD_WSI_PLATFORM_WIN32;

   surface->base.hinstance = pCreateInfo->hinstance;
   surface->base.hwnd = pCreateInfo->hwnd;

   *pSurface = VkIcdSurfaceBase_to_handle(&surface->base.base);

   return VK_SUCCESS;
}

void
wsi_win32_surface_destroy(VkIcdSurfaceBase *icd_surface, VkInstance _instance,
                          const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(vk_instance, instance, _instance);
   wsi_win32_surface *surface = (wsi_win32_surface *)icd_surface;
   if (surface->visual)
      surface->visual->Release();
   if (surface->target)
      surface->target->Release();
   vk_free2(&instance->alloc, pAllocator, icd_surface);
}

static VkResult
wsi_win32_surface_get_support(VkIcdSurfaceBase *surface,
                              struct wsi_device *wsi_device,
                              uint32_t queueFamilyIndex,
                              VkBool32* pSupported)
{
   *pSupported = true;

   return VK_SUCCESS;
}

static VkResult
wsi_win32_surface_get_capabilities(VkIcdSurfaceBase *surf,
                                   struct wsi_device *wsi_device,
                                   VkSurfaceCapabilities2KHR* caps)
{
   VkIcdSurfaceWin32 *surface = (VkIcdSurfaceWin32 *)surf;

   RECT win_rect;
   if (!GetClientRect(surface->hwnd, &win_rect))
      return VK_ERROR_SURFACE_LOST_KHR;

   caps->surfaceCapabilities.minImageCount = 1;

   if (!wsi_device->sw && wsi_device->win32.get_d3d12_command_queue) {
      /* DXGI doesn't support random presenting order (images need to
       * be presented in the order they were acquired), so we can't
       * expose more than two image per swapchain.
       */
      caps->surfaceCapabilities.minImageCount = caps->surfaceCapabilities.maxImageCount = 2;
      /* DXGI CreateSwapChainForComposition does not support
       * DXGI_ALPHA_MODE_STRAIGHT.
       */
      caps->surfaceCapabilities.supportedCompositeAlpha =
         VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR |
         VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
   } else {
      caps->surfaceCapabilities.minImageCount = 1;
      /* Software callbacke, there is no real maximum */
      caps->surfaceCapabilities.maxImageCount = 0;
      /* GDI StretchBlt is opaque-only. */
      caps->surfaceCapabilities.supportedCompositeAlpha =
         VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
   }

   caps->surfaceCapabilities.currentExtent = {
      (uint32_t)win_rect.right - (uint32_t)win_rect.left,
      (uint32_t)win_rect.bottom - (uint32_t)win_rect.top
   };
   caps->surfaceCapabilities.minImageExtent = { 1u, 1u };
   caps->surfaceCapabilities.maxImageExtent = {
      wsi_device->maxImageDimension2D,
      wsi_device->maxImageDimension2D,
   };

   caps->surfaceCapabilities.supportedTransforms = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
   caps->surfaceCapabilities.currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
   caps->surfaceCapabilities.maxImageArrayLayers = 1;

   VkImageUsageFlags image_usage = wsi_caps_get_image_usage();

   VK_FROM_HANDLE(vk_physical_device, pdevice, wsi_device->pdevice);
   if (pdevice->supported_extensions.EXT_attachment_feedback_loop_layout)
      image_usage |= VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT;

   VkImageUsageFlags2CreateInfoKHR *usage2 =
      vk_find_struct(caps->pNext, IMAGE_USAGE_FLAGS_2_CREATE_INFO_KHR);
   if (usage2) {
      usage2->usage = image_usage;
   } else {
      caps->surfaceCapabilities.supportedUsageFlags = image_usage;
   }

   return VK_SUCCESS;
}

static VkResult
wsi_win32_surface_get_capabilities2(VkIcdSurfaceBase *surface,
                                    struct wsi_device *wsi_device,
                                    const void *info_next,
                                    VkSurfaceCapabilities2KHR* caps)
{
   assert(caps->sType == VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR);

   const VkSurfacePresentModeKHR *present_mode =
      (const VkSurfacePresentModeKHR *)vk_find_struct_const(info_next, SURFACE_PRESENT_MODE_KHR);

   VkResult result =
      wsi_win32_surface_get_capabilities(surface, wsi_device,
                                         caps);

   vk_foreach_struct(sType, ext, caps->pNext) {
      switch (sType) {
      case VK_STRUCTURE_TYPE_SURFACE_PROTECTED_CAPABILITIES_KHR: {
         VkSurfaceProtectedCapabilitiesKHR *protected_cap = (VkSurfaceProtectedCapabilitiesKHR *)ext;
         protected_cap->supportsProtected = VK_FALSE;
         break;
      }

      case VK_STRUCTURE_TYPE_SURFACE_PRESENT_SCALING_CAPABILITIES_KHR: {
         /* Unsupported. */
         VkSurfacePresentScalingCapabilitiesEXT *scaling =
            (VkSurfacePresentScalingCapabilitiesEXT *)ext;
         scaling->supportedPresentScaling = 0;
         scaling->supportedPresentGravityX = 0;
         scaling->supportedPresentGravityY = 0;
         scaling->minScaledImageExtent = caps->surfaceCapabilities.minImageExtent;
         scaling->maxScaledImageExtent = caps->surfaceCapabilities.maxImageExtent;
         break;
      }

      case VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_COMPATIBILITY_KHR: {
         /* Unsupported, just report the input present mode. */
         VkSurfacePresentModeCompatibilityKHR *compat =
            (VkSurfacePresentModeCompatibilityKHR *)ext;
         if (compat->pPresentModes) {
            if (compat->presentModeCount) {
               assert(present_mode);
               compat->pPresentModes[0] = present_mode->presentMode;
               compat->presentModeCount = 1;
            }
         } else {
            if (!present_mode)
               wsi_common_vk_warn_once("Use of VkSurfacePresentModeCompatibilityKHR "
                                       "without a VkSurfacePresentModeKHR set. This is an "
                                       "application bug.\n");
            compat->presentModeCount = 1;
         }
         break;
      }

      case VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT: {
         VkPresentTimingSurfaceCapabilitiesEXT *wait = (VkPresentTimingSurfaceCapabilitiesEXT *)ext;

         wait->presentStageQueries = 0;
         wait->presentTimingSupported = VK_FALSE;
         wait->presentAtAbsoluteTimeSupported = VK_FALSE;
         wait->presentAtRelativeTimeSupported = VK_FALSE;
         break;
      }

      case VK_STRUCTURE_TYPE_SWAPCHAIN_FLAGS_SURFACE_CAPABILITIES_EXT: {
         VkSwapchainFlagsSurfaceCapabilitiesEXT *surface_caps = (VkSwapchainFlagsSurfaceCapabilitiesEXT*)ext;
         VK_FROM_HANDLE(vk_physical_device, pdevice, wsi_device->pdevice);

         if (pdevice->supported_extensions.EXT_multisampled_render_to_swapchain)
            surface_caps->swapchainSupportedFlags |= VK_SWAPCHAIN_CREATE_MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED_BIT_EXT;
         if (pdevice->supported_extensions.KHR_bind_memory2)
            surface_caps->swapchainSupportedFlags |= VK_SWAPCHAIN_CREATE_SPLIT_INSTANCE_BIND_REGIONS_BIT_KHR;
         if (pdevice->supported_extensions.KHR_present_id2)
            surface_caps->swapchainSupportedFlags |= VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR;
         if (pdevice->supported_extensions.KHR_present_wait2)
            surface_caps->swapchainSupportedFlags |= VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR;
         if (pdevice->supported_extensions.KHR_swapchain_mutable_format)
            surface_caps->swapchainSupportedFlags |= VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR;
         if (pdevice->supported_extensions.EXT_present_timing)
            surface_caps->swapchainSupportedFlags |= VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT;
         if (pdevice->supported_extensions.KHR_swapchain_maintenance1 ||
             pdevice->supported_extensions.EXT_swapchain_maintenance1)
            surface_caps->swapchainSupportedFlags |= VK_SWAPCHAIN_CREATE_DEFERRED_MEMORY_ALLOCATION_BIT_EXT;
      }
      break;

      default:
         /* Ignored */
         break;
      }
   }

   return result;
}


static const struct {
   VkFormat     format;
} available_surface_formats[] = {
   { VK_FORMAT_B8G8R8A8_UNORM },
   { VK_FORMAT_R8G8B8A8_UNORM },
   { VK_FORMAT_B8G8R8A8_SRGB },
};


static void
get_sorted_vk_formats(struct wsi_device *wsi_device, VkFormat *sorted_formats)
{
   for (unsigned i = 0; i < ARRAY_SIZE(available_surface_formats); i++)
      sorted_formats[i] = available_surface_formats[i].format;

   if (wsi_device->force_bgra8_unorm_first) {
      for (unsigned i = 0; i < ARRAY_SIZE(available_surface_formats); i++) {
         if (sorted_formats[i] == VK_FORMAT_B8G8R8A8_UNORM) {
            sorted_formats[i] = sorted_formats[0];
            sorted_formats[0] = VK_FORMAT_B8G8R8A8_UNORM;
            break;
         }
      }
   }
}

static VkResult
wsi_win32_surface_get_formats(VkIcdSurfaceBase *icd_surface,
                              struct wsi_device *wsi_device,
                              uint32_t* pSurfaceFormatCount,
                              VkSurfaceFormatKHR* pSurfaceFormats)
{
   VK_OUTARRAY_MAKE_TYPED(VkSurfaceFormatKHR, out, pSurfaceFormats, pSurfaceFormatCount);

   VkFormat sorted_formats[ARRAY_SIZE(available_surface_formats)];
   get_sorted_vk_formats(wsi_device, sorted_formats);

   for (unsigned i = 0; i < ARRAY_SIZE(sorted_formats); i++) {
      vk_outarray_append_typed(VkSurfaceFormatKHR, &out, f) {
         f->format = sorted_formats[i];
         f->colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
      }
   }

   return vk_outarray_status(&out);
}

static VkResult
wsi_win32_surface_get_formats2(VkIcdSurfaceBase *icd_surface,
                               struct wsi_device *wsi_device,
                               const void *info_next,
                               uint32_t* pSurfaceFormatCount,
                               VkSurfaceFormat2KHR* pSurfaceFormats)
{
   VK_OUTARRAY_MAKE_TYPED(VkSurfaceFormat2KHR, out, pSurfaceFormats, pSurfaceFormatCount);

   VkFormat sorted_formats[ARRAY_SIZE(available_surface_formats)];
   get_sorted_vk_formats(wsi_device, sorted_formats);

   for (unsigned i = 0; i < ARRAY_SIZE(sorted_formats); i++) {
      vk_outarray_append_typed(VkSurfaceFormat2KHR, &out, f) {
         assert(f->sType == VK_STRUCTURE_TYPE_SURFACE_FORMAT_2_KHR);
         f->surfaceFormat.format = sorted_formats[i];
         f->surfaceFormat.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
      }
   }

   return vk_outarray_status(&out);
}

static const VkPresentModeKHR present_modes_gdi[] = {
   VK_PRESENT_MODE_FIFO_KHR,
};
static const VkPresentModeKHR present_modes_dxgi[] = {
   VK_PRESENT_MODE_IMMEDIATE_KHR,
   VK_PRESENT_MODE_MAILBOX_KHR,
   VK_PRESENT_MODE_FIFO_KHR,
};

static VkResult
wsi_win32_surface_get_present_modes(VkIcdSurfaceBase *surface,
                                    struct wsi_device *wsi_device,
                                    uint32_t* pPresentModeCount,
                                    VkPresentModeKHR* pPresentModes)
{
   /* Expose IMMEDIATE, MAILBOX, and FIFO on both the native D3D11/DXGI
    * Flip-Model path and the direct-DIB fallback path. */
   const VkPresentModeKHR *array = present_modes_dxgi;
   size_t array_size = ARRAY_SIZE(present_modes_dxgi);
   (void)present_modes_gdi;

   if (pPresentModes == NULL) {
      *pPresentModeCount = array_size;
      return VK_SUCCESS;
   }

   *pPresentModeCount = MIN2(*pPresentModeCount, array_size);
   typed_memcpy(pPresentModes, array, *pPresentModeCount);

   if (*pPresentModeCount < array_size)
      return VK_INCOMPLETE;
   else
      return VK_SUCCESS;
}

static VkResult
wsi_win32_surface_get_present_rectangles(VkIcdSurfaceBase *surface,
                                      struct wsi_device *wsi_device,
                                      uint32_t* pRectCount,
                                      VkRect2D* pRects)
{
   VK_OUTARRAY_MAKE_TYPED(VkRect2D, out, pRects, pRectCount);

   vk_outarray_append_typed(VkRect2D, &out, rect) {
      /* We don't know a size so just return the usual "I don't know." */
      *rect = {
         { 0, 0 },
         { UINT32_MAX, UINT32_MAX },
      };
   }

   return vk_outarray_status(&out);
}

static VkResult
wsi_create_dxgi_image_mem(const struct wsi_swapchain *drv_chain,
                          const struct wsi_image_info *info,
                          struct wsi_image *image)
{
   struct wsi_win32_swapchain *chain = (struct wsi_win32_swapchain *)drv_chain;
   const struct wsi_device *wsi = chain->base.wsi;

   assert(chain->base.blit.type != WSI_SWAPCHAIN_BUFFER_BLIT);

   struct wsi_win32_image *win32_image =
      container_of(image, struct wsi_win32_image, base);
   uint32_t image_idx =
      ((uintptr_t)win32_image - (uintptr_t)chain->images) /
      sizeof(*win32_image);
   if (FAILED(chain->dxgi->GetBuffer(image_idx,
                                     IID_PPV_ARGS(&win32_image->dxgi.swapchain_res))))
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;

   VkResult result =
      wsi->win32.create_image_memory(chain->base.device,
                                     win32_image->dxgi.swapchain_res,
                                     &chain->base.alloc,
                                     chain->base.blit.type == WSI_SWAPCHAIN_NO_BLIT ?
                                     &image->memory : &image->blit.memory);
   if (result != VK_SUCCESS)
      return result;

   if (chain->base.blit.type == WSI_SWAPCHAIN_NO_BLIT)
      return VK_SUCCESS;

   VkImageCreateInfo create = info->create;

   create.usage &= ~VK_IMAGE_USAGE_STORAGE_BIT;
   create.initialLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

   result = wsi->CreateImage(chain->base.device, &create,
                             &chain->base.alloc, &image->blit.image);
   if (result != VK_SUCCESS)
      return result;

   result = wsi->BindImageMemory(chain->base.device, image->blit.image,
                                 image->blit.memory, 0);
   if (result != VK_SUCCESS)
      return result;

   VkMemoryRequirements reqs;
   wsi->GetImageMemoryRequirements(chain->base.device, image->image, &reqs);

   const VkMemoryDedicatedAllocateInfo memory_dedicated_info = {
      VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      nullptr,
      image->blit.image,
      VK_NULL_HANDLE,
   };
   const VkMemoryAllocateInfo memory_info = {
      VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      &memory_dedicated_info,
      reqs.size,
      info->select_image_memory_type(wsi, reqs.memoryTypeBits),
   };

   return wsi->AllocateMemory(chain->base.device, &memory_info,
                              &chain->base.alloc, &image->memory);
}

enum wsi_swapchain_blit_type
wsi_dxgi_image_needs_blit(const struct wsi_device *wsi,
                          const struct wsi_dxgi_image_params *params,
                          VkDevice device)
{
   if (wsi->win32.requires_blits && wsi->win32.requires_blits(device))
      return WSI_SWAPCHAIN_IMAGE_BLIT;
   else if (params->storage_image)
      return WSI_SWAPCHAIN_IMAGE_BLIT;
   return WSI_SWAPCHAIN_NO_BLIT;
}

VkResult
wsi_dxgi_configure_image(const struct wsi_swapchain *chain,
                         const VkSwapchainCreateInfoKHR *pCreateInfo,
                         const struct wsi_dxgi_image_params *params,
                         struct wsi_image_info *info)
{
   VkResult result =
      wsi_configure_image(chain, pCreateInfo, 0, info);
   if (result != VK_SUCCESS)
      return result;

   info->create_mem = wsi_create_dxgi_image_mem;

   if (chain->blit.type != WSI_SWAPCHAIN_NO_BLIT) {
      wsi_configure_image_blit_image(chain, info);
      info->select_image_memory_type = wsi_select_device_memory_type;
      info->select_blit_dst_memory_type = wsi_select_device_memory_type;
   }

   return VK_SUCCESS;
}

static bool
wsi_win32_can_use_d3d11_dxgi(bool native = false)
{
   const char *env_gdi = getenv("TU_WSI_GDI");
   if (env_gdi && env_gdi[0] == '1')
      return false;

   /* If dxgi.dll or d3d11.dll is already loaded from outside Windows System32
    * (for example, DXVK or vkd3d-proton in the application directory), do not
    * initialize D3D11/DXGI or we would recurse back into Vulkan. */
   const char *mods[] = { "dxgi.dll", "d3d11.dll", "d3d12.dll", "dcomp.dll" };
   for (unsigned i = 0; i < (native ? ARRAY_SIZE(mods) : 2); i++) {
      HMODULE h = GetModuleHandleA(mods[i]);
      if (!h)
         continue;
      char path[MAX_PATH];
      DWORD n = GetModuleFileNameA(h, path, MAX_PATH);
      if (n == 0 || n >= MAX_PATH)
         return false;
      char lower[MAX_PATH];
      for (DWORD k = 0; k <= n; k++)
         lower[k] = (path[k] >= 'A' && path[k] <= 'Z') ? (char)(path[k] + 32) : path[k];
      if (!strstr(lower, "\\windows\\system32\\") &&
          !strstr(lower, "\\windows\\syswow64\\"))
         return false;
   }
   return true;
}

static bool
wsi_win32_ensure_d3d11_locked(struct wsi_win32 *wsi)
{
   if (wsi->d3d11.initialized)
      return wsi->d3d11.available;

   wsi->d3d11.initialized = true;
   wsi->d3d11.available = false;

   if (!wsi_win32_can_use_d3d11_dxgi())
      return false;

   HMODULE d3d11_mod = LoadLibraryExA("d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
   if (!d3d11_mod)
      d3d11_mod = LoadLibraryA("d3d11.dll");
   if (!d3d11_mod)
      return false;

   typedef HRESULT (WINAPI *PFN_D3D11_CREATE_DEVICE)(
      IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
      const D3D_FEATURE_LEVEL *, UINT, UINT,
      ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);

   PFN_D3D11_CREATE_DEVICE pD3D11CreateDevice =
      (PFN_D3D11_CREATE_DEVICE)GetProcAddress(d3d11_mod, "D3D11CreateDevice");
   if (!pD3D11CreateDevice) {
      FreeLibrary(d3d11_mod);
      return false;
   }

   const D3D_FEATURE_LEVEL levels[] = {
      D3D_FEATURE_LEVEL_11_1,
      D3D_FEATURE_LEVEL_11_0,
      D3D_FEATURE_LEVEL_10_0,
   };
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   HRESULT hr = pD3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   levels, ARRAY_SIZE(levels), D3D11_SDK_VERSION,
                                   &dev, NULL, &ctx);
   if (FAILED(hr) || !dev || !ctx) {
      if (ctx) ctx->Release();
      if (dev) dev->Release();
      FreeLibrary(d3d11_mod);
      return false;
   }

   IDXGIDevice *dxgi_dev = NULL;
   IDXGIAdapter *adapter = NULL;
   IDXGIFactory2 *factory = NULL;
   hr = dev->QueryInterface(TU_IID_IDXGIDevice, (void **)&dxgi_dev);
   if (SUCCEEDED(hr) && dxgi_dev)
      hr = dxgi_dev->GetParent(TU_IID_IDXGIAdapter, (void **)&adapter);
   if (SUCCEEDED(hr) && adapter)
      hr = adapter->GetParent(TU_IID_IDXGIFactory2, (void **)&factory);

   if (adapter) adapter->Release();
   if (dxgi_dev) dxgi_dev->Release();

   if (FAILED(hr) || !factory) {
      if (factory) factory->Release();
      ctx->Release();
      dev->Release();
      FreeLibrary(d3d11_mod);
      return false;
   }

   BOOL allow_tearing = FALSE;
   IDXGIFactory5 *factory5 = NULL;
   if (SUCCEEDED(factory->QueryInterface(TU_IID_IDXGIFactory5, (void **)&factory5)) && factory5) {
      if (FAILED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                                               &allow_tearing, sizeof(allow_tearing))))
         allow_tearing = FALSE;
      factory5->Release();
   }

   wsi->d3d11.d3d11_mod = d3d11_mod;
   wsi->d3d11.device = dev;
   wsi->d3d11.context = ctx;
   wsi->d3d11.factory = factory;
   wsi->d3d11.allow_tearing = (allow_tearing != FALSE);
   wsi->d3d11.available = true;
   return true;
}

static DXGI_FORMAT
wsi_win32_vk_to_dxgi_format(VkFormat fmt)
{
   switch (fmt) {
   case VK_FORMAT_B8G8R8A8_UNORM:
   case VK_FORMAT_B8G8R8A8_SRGB:
      return DXGI_FORMAT_B8G8R8A8_UNORM;
   case VK_FORMAT_R8G8B8A8_UNORM:
   case VK_FORMAT_R8G8B8A8_SRGB:
      return DXGI_FORMAT_R8G8B8A8_UNORM;
   default:
      return DXGI_FORMAT_UNKNOWN;
   }
}

#include "wsi_win32_pm.h"

static void
wsi_win32_try_create_d3d11_swapchain(wsi_win32_surface *surface,
                                     struct wsi_win32 *wsi,
                                     const VkSwapchainCreateInfoKHR *create_info,
                                     struct wsi_win32_swapchain *chain)
{
   DXGI_FORMAT dxgi_fmt = wsi_win32_vk_to_dxgi_format(create_info->imageFormat);
   if (dxgi_fmt == DXGI_FORMAT_UNKNOWN || !surface->base.hwnd)
      return;

   mtx_lock(&wsi->d3d11.mutex);

   if (!wsi_win32_ensure_d3d11_locked(wsi)) {
      mtx_unlock(&wsi->d3d11.mutex);
      const char *info = getenv("TU_WSI_INFO");
      if (info && info[0] == '1')
         fprintf(stderr, "[Turnip WSI] backend=GDI-DirectDIB\n");
      return;
   }

   /* DXGI allows only one Flip-Model swapchain per HWND at a time. If an old
    * swapchain on this surface still holds one, release it before creating
    * the replacement swapchain. */
   if (surface->current_swapchain && surface->current_swapchain->d3d11.swapchain) {
      wsi->d3d11.context->ClearState();
      wsi->d3d11.context->Flush();
      surface->current_swapchain->d3d11.swapchain->Release();
      surface->current_swapchain->d3d11.swapchain = NULL;
      surface->current_swapchain = NULL;
   }

   DXGI_SWAP_CHAIN_DESC1 desc = {};
   desc.Width = create_info->imageExtent.width;
   desc.Height = create_info->imageExtent.height;
   desc.Format = dxgi_fmt;
   desc.Stereo = FALSE;
   desc.SampleDesc.Count = 1;
   desc.SampleDesc.Quality = 0;
   desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
   desc.BufferCount = MAX2(2u, MIN2(create_info->minImageCount, 3u));
   desc.Scaling = DXGI_SCALING_STRETCH;
   desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
   desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
   desc.Flags = wsi->d3d11.allow_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;

   IDXGISwapChain1 *sc = NULL;
   HRESULT hr = wsi->d3d11.factory->CreateSwapChainForHwnd(
      wsi->d3d11.device, surface->base.hwnd, &desc, NULL, NULL, &sc);
   bool tearing_ok = wsi->d3d11.allow_tearing;
   if (FAILED(hr) && tearing_ok) {
      desc.Flags = 0u;
      tearing_ok = false;
      hr = wsi->d3d11.factory->CreateSwapChainForHwnd(
         wsi->d3d11.device, surface->base.hwnd, &desc, NULL, NULL, &sc);
   }

   if (SUCCEEDED(hr) && sc) {
      wsi->d3d11.factory->MakeWindowAssociation(
         surface->base.hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
      chain->d3d11.swapchain = sc;
      chain->d3d11.enabled = true;
      chain->d3d11.allow_tearing = tearing_ok;
      surface->current_swapchain = chain;
   }

   mtx_unlock(&wsi->d3d11.mutex);

   const char *info_env = getenv("TU_WSI_INFO");
   if (info_env && info_env[0] == '1') {
      fprintf(stderr, "[Turnip WSI] swapchain %ux%u mode=%d backend=%s tearing=%d\n",
              create_info->imageExtent.width, create_info->imageExtent.height,
              (int)chain->base.present_mode,
              chain->d3d11.swapchain ? "D3D11-DXGI-FLIP" : "GDI-DirectDIB",
              (int)chain->d3d11.allow_tearing);
   }
}

static VkResult
wsi_win32_image_init(VkDevice device_h,
                     struct wsi_win32_swapchain *chain,
                     const VkSwapchainCreateInfoKHR *create_info,
                     const VkAllocationCallbacks *allocator,
                     struct wsi_win32_image *image)
{
   VkResult result = wsi_create_image(&chain->base, &chain->base.image_info,
                                      &image->base);
   if (result != VK_SUCCESS)
      return result;

   VkIcdSurfaceWin32 *win32_surface = (VkIcdSurfaceWin32 *)create_info->surface;
   chain->wnd = win32_surface->hwnd;
   image->chain = chain;

   /* Both the D3D11/DXGI Flip-Model path and the direct SetDIBitsToDevice
    * fallback present directly from image->base.cpu_map without allocating
    * intermediate GDI DIB sections. */
   return VK_SUCCESS;
}

static void
wsi_win32_image_finish(struct wsi_win32_swapchain *chain,
                       const VkAllocationCallbacks *allocator,
                       struct wsi_win32_image *image)
{
   if (image->dxgi.swapchain_res)
      image->dxgi.swapchain_res->Release();

   if (image->sw.dc)
      DeleteDC(image->sw.dc);
   if(image->sw.bmp)
      DeleteObject(image->sw.bmp);
   wsi_destroy_image(&chain->base, &image->base);
}

static VkResult
wsi_win32_swapchain_destroy(struct wsi_swapchain *drv_chain,
                            const VkAllocationCallbacks *allocator)
{
   struct wsi_win32_swapchain *chain =
      (struct wsi_win32_swapchain *) drv_chain;

   /* Stop presenting, but drain queued fence waits before freeing images. */
   mtx_lock(&chain->acquire_mutex);
   if (chain->status == VK_SUCCESS)
      chain->status = VK_ERROR_OUT_OF_DATE_KHR;
   if (chain->pm && chain->pm->wake.value)
      SetEvent(chain->pm->wake.value);
   u_cnd_monotonic_broadcast(&chain->acquire_cond);
   mtx_unlock(&chain->acquire_mutex);

   if (chain->present_worker.enabled) {
      mtx_lock(&chain->present_worker.mutex);
      chain->present_worker.stop = true;
      cnd_broadcast(&chain->present_worker.cond);
      mtx_unlock(&chain->present_worker.mutex);
      thrd_join(chain->present_worker.thread, NULL);
      cnd_destroy(&chain->present_worker.cond);
      mtx_destroy(&chain->present_worker.mutex);
      chain->present_worker.enabled = false;
   }

   if (chain->pm) {
      if (chain->surface->current_swapchain == chain)
         wsi_pm_detach(chain->surface);
      if (chain->pm->info)
         fprintf(stderr, "[Turnip WSI] PM presents=%llu reuses=%llu\n",
                 (unsigned long long)chain->pm->presents,
                 (unsigned long long)chain->pm->reuses);
      delete chain->pm;
      chain->pm = nullptr;
   }

   for (uint32_t i = 0; i < chain->base.image_count; i++)
      wsi_win32_image_finish(chain, allocator, &chain->images[i]);

   if (chain->chain_dc)
      ReleaseDC(chain->wnd, chain->chain_dc);

   if (chain->d3d11.swapchain) {
      mtx_lock(&chain->wsi->d3d11.mutex);
      if (chain->wsi->d3d11.context) {
         chain->wsi->d3d11.context->ClearState();
         chain->wsi->d3d11.context->Flush();
      }
      chain->d3d11.swapchain->Release();
      chain->d3d11.swapchain = NULL;
      mtx_unlock(&chain->wsi->d3d11.mutex);
   }

   if (chain->surface->current_swapchain == chain)
      chain->surface->current_swapchain = NULL;

   if (chain->dxgi)
      chain->dxgi->Release();

   wsi_swapchain_finish(&chain->base);

   u_cnd_monotonic_destroy(&chain->acquire_cond);
   mtx_destroy(&chain->acquire_mutex);

   vk_free(allocator, chain);
   return VK_SUCCESS;
}

static struct wsi_image *
wsi_win32_get_wsi_image(struct wsi_swapchain *drv_chain,
                        uint32_t image_index)
{
   struct wsi_win32_swapchain *chain =
      (struct wsi_win32_swapchain *) drv_chain;

   return &chain->images[image_index].base;
}

static VkResult
wsi_win32_status(struct wsi_win32_swapchain *chain)
{
   mtx_lock(&chain->acquire_mutex);
   VkResult result = chain->status;
   mtx_unlock(&chain->acquire_mutex);
   return result;
}

static VkResult
wsi_win32_complete_image(struct wsi_win32_swapchain *chain,
                         struct wsi_win32_image *image, VkResult result,
                         enum wsi_win32_image_state state, uint64_t present_id)
{
   mtx_lock(&chain->acquire_mutex);
   /* Publish the first failure before waking any thread that could reuse
    * the image. A successful later frame must never clear the error.
    */
   if (chain->status == VK_SUCCESS)
      chain->status = result;
   result = chain->status;
   /* The image fence alone only covers rendering and the WSI blit.
    * Publish an ID together with image release, after the native present.
    * A release without presentation, a zero ID or a failure cannot advance it.
    */
   if (result == VK_SUCCESS && present_id > chain->completed_present_id)
      chain->completed_present_id = present_id;
   image->state = state;
   if (chain->pm && state == WSI_IMAGE_PRESENTED)
      chain->pm->presents++;
   if (chain->pm)
      SetEvent(chain->pm->wake.value);
   u_cnd_monotonic_broadcast(&chain->acquire_cond);
   mtx_unlock(&chain->acquire_mutex);
   return result;
}

static VkResult
wsi_win32_release_images(struct wsi_swapchain *drv_chain,
                         uint32_t count, const uint32_t *indices)
{
   struct wsi_win32_swapchain *chain =
      (struct wsi_win32_swapchain *)drv_chain;

   VkResult result = wsi_win32_status(chain);
   if (result == VK_ERROR_SURFACE_LOST_KHR)
      return result;

   for (uint32_t i = 0; i < count; i++) {
      uint32_t index = indices[i];
      assert(index < chain->base.image_count);
      assert(chain->images[index].state == WSI_IMAGE_DRAWING);
      wsi_win32_complete_image(chain, &chain->images[index], VK_SUCCESS,
                               WSI_IMAGE_IDLE, 0);
   }

   return VK_SUCCESS;
}

static bool
wsi_win32_find_idle_image(struct wsi_win32_swapchain *chain,
                          uint32_t *out_image_index)
{
   for (uint32_t i = 0; i < chain->base.image_count; i++) {
      if (chain->images[i].state == WSI_IMAGE_IDLE) {
         *out_image_index = i;
         chain->images[i].state = WSI_IMAGE_DRAWING;
         return true;
      }
   }
   return false;
}

static VkResult
wsi_win32_acquire_idle_cpu_image_locked(struct wsi_win32_swapchain *chain,
                                        const VkAcquireNextImageInfoKHR *info,
                                        uint32_t *out_image_index)
{
   if (chain->status != VK_SUCCESS)
      return chain->status;
   if (wsi_win32_find_idle_image(chain, out_image_index))
      return VK_SUCCESS;

   if (info->timeout == 0)
      return VK_NOT_READY;

   const uint64_t abs_timeout = os_time_get_absolute_timeout(info->timeout);
   struct timespec abs_timespec;
   timespec_from_nsec(&abs_timespec, abs_timeout);
   do {
      int ret = u_cnd_monotonic_timedwait(
         &chain->acquire_cond, &chain->acquire_mutex, &abs_timespec);
      if (chain->status != VK_SUCCESS)
         return chain->status;
      if (ret == thrd_timedout)
         return VK_TIMEOUT;
      else if (ret != thrd_success)
         return VK_ERROR_OUT_OF_DATE_KHR;
   } while (!wsi_win32_find_idle_image(chain, out_image_index));

   return VK_SUCCESS;
}

static inline VkResult
wsi_win32_acquire_idle_cpu_image(struct wsi_win32_swapchain *chain,
                                 const VkAcquireNextImageInfoKHR *info,
                                 uint32_t *out_image_index)
{
   mtx_lock(&chain->acquire_mutex);
   VkResult result = wsi_win32_acquire_idle_cpu_image_locked(chain, info,
                                                             out_image_index);
   mtx_unlock(&chain->acquire_mutex);
   return result;
}

static VkResult
wsi_win32_window_status(struct wsi_win32_swapchain *chain)
{
   RECT rc;
   if (!GetClientRect(chain->wnd, &rc))
      return VK_ERROR_SURFACE_LOST_KHR;
   uint32_t cur_w = (uint32_t)(rc.right - rc.left);
   uint32_t cur_h = (uint32_t)(rc.bottom - rc.top);
   if (cur_w == 0 || cur_h == 0)
      return chain->pm ? VK_ERROR_OUT_OF_DATE_KHR : VK_SUCCESS;
   if (cur_w != chain->created_client_w || cur_h != chain->created_client_h)
      return VK_ERROR_OUT_OF_DATE_KHR;
   return VK_SUCCESS;
}

static VkResult
wsi_win32_wait_for_present(struct wsi_swapchain *base,
                           uint64_t present_id, uint64_t timeout)
{
   auto chain = (struct wsi_win32_swapchain *)base;
   VK_FROM_HANDLE(vk_device, device, base->device);
   const uint64_t deadline = os_time_get_absolute_timeout(timeout);
   VkResult result = VK_SUCCESS;

   mtx_lock(&chain->acquire_mutex);
   while (chain->completed_present_id < present_id) {
      result = chain->status;
      if (result != VK_SUCCESS)
         break;
      if (vk_device_is_lost_no_report(device)) {
         result = VK_ERROR_DEVICE_LOST;
         break;
      }

      result = wsi_win32_window_status(chain);
      if (result != VK_SUCCESS)
         break;
      if (chain->pm && WaitForSingleObject(chain->pm->lost.value, 0) != WAIT_TIMEOUT) {
         InterlockedExchange(&chain->surface->pm_failed, 1);
         result = VK_ERROR_OUT_OF_DATE_KHR;
         break;
      }

      const uint64_t now = os_time_get_nano();
      if (!timeout || now >= deadline) {
         result = VK_TIMEOUT;
         break;
      }

      /* HWND changes and manager loss do not signal acquire_cond. Bound
       * each sleep even for infinite waits. Round up to Win32 milliseconds
       * and recheck the original deadline after every wakeup.
       */
      const uint64_t wake = MIN2(deadline, now + 50000000ull);
      struct timespec ts;
      timespec_from_nsec(&ts, DIV_ROUND_UP(wake, 1000000ull) * 1000000ull);
      int ret = u_cnd_monotonic_timedwait(&chain->acquire_cond,
                                          &chain->acquire_mutex, &ts);
      if (ret != thrd_success && ret != thrd_timedout) {
         result = VK_ERROR_OUT_OF_DATE_KHR;
         break;
      }
   }
   mtx_unlock(&chain->acquire_mutex);
   return result;
}

static VkResult
wsi_pm_acquire(wsi_win32_swapchain *chain, uint64_t timeout, uint32_t *index)
{
   auto pm = chain->pm;
   const uint64_t deadline = os_time_get_absolute_timeout(timeout);
   for (;;) {
      HANDLE events[2 + ARRAY_SIZE(pm->slots)] = { pm->lost.value, pm->wake.value };
      DWORD count = 2;
      mtx_lock(&chain->acquire_mutex);
      if (WaitForSingleObject(pm->lost.value, 0) != WAIT_TIMEOUT) {
         InterlockedExchange(&chain->surface->pm_failed, 1);
         if (chain->status == VK_SUCCESS)
            chain->status = VK_ERROR_OUT_OF_DATE_KHR;
      }
      if (chain->status != VK_SUCCESS) {
         VkResult status = chain->status;
         mtx_unlock(&chain->acquire_mutex);
         return status;
      }
      if (wsi_win32_find_idle_image(chain, index)) {
         mtx_unlock(&chain->acquire_mutex);
         return VK_SUCCESS;
      }
      for (uint32_t i = 0; i < chain->base.image_count; i++) {
         if (chain->images[i].state != WSI_IMAGE_PRESENTED)
            continue;
         auto event = pm->slots[i].available.value;
         if (WaitForSingleObject(event, 0) == WAIT_OBJECT_0) {
            chain->images[i].state = WSI_IMAGE_DRAWING;
            pm->reuses++;
            *index = i;
            mtx_unlock(&chain->acquire_mutex);
            return VK_SUCCESS;
         }
         events[count++] = event;
      }
      ResetEvent(pm->wake.value);
      mtx_unlock(&chain->acquire_mutex);
      if (!timeout)
         return VK_NOT_READY;
      uint64_t now = os_time_get_nano();
      if (now >= deadline)
         return VK_TIMEOUT;
      DWORD ms = (DWORD)DIV_ROUND_UP(MIN2(deadline - now, 50000000ull), 1000000);
      DWORD result = WaitForMultipleObjects(count, events, FALSE, ms);
      if (result == WAIT_FAILED) {
         InterlockedExchange(&chain->surface->pm_failed, 1);
         return VK_ERROR_OUT_OF_DATE_KHR;
      }
      VkResult status = wsi_win32_window_status(chain);
      if (status != VK_SUCCESS)
         return status;
   }
}

static VkResult
wsi_win32_acquire_next_image(struct wsi_swapchain *drv_chain,
                             const VkAcquireNextImageInfoKHR *info,
                             uint32_t *image_index)
{
   struct wsi_win32_swapchain *chain =
      (struct wsi_win32_swapchain *)drv_chain;

   VkResult status = wsi_win32_status(chain);
   if (status != VK_SUCCESS)
      return status;

   if (!chain->dxgi) {
      status = wsi_win32_window_status(chain);
      if (status != VK_SUCCESS)
         return status;
   }

   if (chain->pm)
      return wsi_pm_acquire(chain, info->timeout, image_index);

   /* acquire timeout has to be explicitly handled for sw wsi */
   if (!chain->dxgi)
      return wsi_win32_acquire_idle_cpu_image(chain, info, image_index);

   if (wsi_win32_find_idle_image(chain, image_index))
      return VK_SUCCESS;

   assert(chain->dxgi);
   uint32_t index = chain->dxgi->GetCurrentBackBufferIndex();
   if (chain->images[index].state == WSI_IMAGE_DRAWING) {
      index = (index + 1) % chain->base.image_count;
      assert(chain->images[index].state == WSI_IMAGE_QUEUED);
   }
   if (chain->wsi->wsi->WaitForFences(chain->base.device, 1,
                                      &chain->base.fences[index],
                                      false, info->timeout) != VK_SUCCESS)
      return VK_TIMEOUT;

   *image_index = index;
   chain->images[index].state = WSI_IMAGE_DRAWING;
   return VK_SUCCESS;
}

static VkResult
wsi_win32_queue_present_dxgi(struct wsi_win32_swapchain *chain,
                             struct wsi_win32_image *image,
                             const VkPresentRegionKHR *damage)
{
   uint32_t rect_count = damage ? damage->rectangleCount : 0;
   STACK_ARRAY(RECT, rects, rect_count);

   for (uint32_t r = 0; r < rect_count; r++) {
      rects[r].left = damage->pRectangles[r].offset.x;
      rects[r].top = damage->pRectangles[r].offset.y;
      rects[r].right = damage->pRectangles[r].offset.x + damage->pRectangles[r].extent.width;
      rects[r].bottom = damage->pRectangles[r].offset.y + damage->pRectangles[r].extent.height;
   }

   DXGI_PRESENT_PARAMETERS params = {
      rect_count,
      rects,
   };

   image->state = WSI_IMAGE_QUEUED;
   UINT sync_interval = chain->base.present_mode == VK_PRESENT_MODE_FIFO_KHR ? 1 : 0;
   UINT present_flags = chain->base.present_mode == VK_PRESENT_MODE_IMMEDIATE_KHR ?
      DXGI_PRESENT_ALLOW_TEARING : 0;

   HRESULT hres = chain->dxgi->Present1(sync_interval, present_flags, &params);
   switch (hres) {
   case DXGI_ERROR_DEVICE_REMOVED: return VK_ERROR_DEVICE_LOST;
   case E_OUTOFMEMORY: return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   default:
      if (FAILED(hres))
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      break;
   }

   if (chain->surface->current_swapchain != chain) {
      chain->surface->visual->SetContent(chain->dxgi);
      chain->wsi->dxgi.dcomp->Commit();
      chain->surface->current_swapchain = chain;
   }

   return VK_SUCCESS;
}

static VkResult
wsi_win32_present_image_d3d11(struct wsi_win32_swapchain *chain,
                              struct wsi_win32_image *image)
{
   struct wsi_win32 *wsi = chain->wsi;
   VkResult result = VK_SUCCESS;

   mtx_lock(&wsi->d3d11.mutex);

   if (!chain->d3d11.swapchain || !wsi->d3d11.context) {
      mtx_unlock(&wsi->d3d11.mutex);
      return VK_ERROR_OUT_OF_DATE_KHR;
   }

   ID3D11Texture2D *backbuf = NULL;
   static int stats_on = -1;
   if (stats_on < 0) {
      const char *e = getenv("TU_FRAME_STATS");
      stats_on = (e && e[0] == '1') ? 1 : 0;
   }
   LARGE_INTEGER qf = {}, qt0 = {}, qt1 = {}, qt2 = {};
   if (stats_on) {
      QueryPerformanceFrequency(&qf);
      QueryPerformanceCounter(&qt0);
   }
   HRESULT hr = chain->d3d11.swapchain->GetBuffer(
      0, TU_IID_ID3D11Texture2D, (void **)&backbuf);
   if (FAILED(hr) || !backbuf) {
      if (backbuf)
         backbuf->Release();
      mtx_unlock(&wsi->d3d11.mutex);
      return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET
                ? VK_ERROR_DEVICE_LOST : VK_ERROR_OUT_OF_DATE_KHR;
   }
   wsi->d3d11.context->UpdateSubresource(
      backbuf, 0, NULL, image->base.cpu_map,
      (UINT)image->base.row_pitches[0], 0);
   backbuf->Release();
   if (stats_on) QueryPerformanceCounter(&qt1);

   UINT sync_interval = 0;
   UINT present_flags = 0;
   if (chain->base.present_mode == VK_PRESENT_MODE_FIFO_KHR) {
      sync_interval = 1;
   } else if (chain->base.present_mode == VK_PRESENT_MODE_IMMEDIATE_KHR &&
              chain->d3d11.allow_tearing) {
      present_flags = DXGI_PRESENT_ALLOW_TEARING;
   }

   hr = chain->d3d11.swapchain->Present(sync_interval, present_flags);
   if (hr == DXGI_ERROR_INVALID_CALL && (present_flags & DXGI_PRESENT_ALLOW_TEARING)) {
      hr = chain->d3d11.swapchain->Present(0, 0);
   }
   if (stats_on) {
      QueryPerformanceCounter(&qt2);
      static double sum_up = 0, sum_pr = 0;
      static int cnt = 0;
      sum_up += (double)(qt1.QuadPart - qt0.QuadPart) * 1000.0 / qf.QuadPart;
      sum_pr += (double)(qt2.QuadPart - qt1.QuadPart) * 1000.0 / qf.QuadPart;
      cnt++;
      if (cnt % 30 == 0) {
         fprintf(stderr, "[WSI-STAT] n=%d avg_upload=%.2fms avg_present=%.2fms\n",
                 cnt, sum_up / 30.0, sum_pr / 30.0);
         fflush(stderr);
         sum_up = 0; sum_pr = 0;
      }
   }

   if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
      result = VK_ERROR_DEVICE_LOST;
   else if (FAILED(hr))
      result = VK_ERROR_OUT_OF_DATE_KHR;

   mtx_unlock(&wsi->d3d11.mutex);
   return result;
}

static VkResult
wsi_win32_present_image_now(struct wsi_win32_swapchain *chain,
                            struct wsi_win32_image *image)
{
   /* A replacement chain can detach the old DXGI object. Check its
    * pointer only under the D3D11 lock, never fall back mid-present.
    */
   if (chain->d3d11.enabled)
      return wsi_win32_present_image_d3d11(chain, image);

   /* Zero-intermediate-copy direct GDI presentation (used when DXGI is
    * overridden by DXVK/vkd3d-proton or TU_WSI_GDI=1 is requested). */
   int copied = 0;
   HDC dst_dc = GetDC(chain->wnd);
   if (dst_dc) {
      const uint32_t pitch = image->base.row_pitches[0];
      if (image->base.cpu_map && (pitch & 3u) == 0 && pitch >= chain->extent.width * 4u) {
         RECT rc = { 0, 0, (LONG)chain->extent.width, (LONG)chain->extent.height };
         int dst_w = (int)chain->extent.width;
         int dst_h = (int)chain->extent.height;
         if (GetClientRect(chain->wnd, &rc) && rc.right > rc.left && rc.bottom > rc.top) {
            dst_w = rc.right - rc.left;
            dst_h = rc.bottom - rc.top;
         }

         struct {
            BITMAPINFOHEADER hdr;
            DWORD masks[3];
         } bmi = {};
         bmi.hdr.biSize = sizeof(BITMAPINFOHEADER);
         bmi.hdr.biWidth = (LONG)(pitch / 4u);
         bmi.hdr.biHeight = -(LONG)chain->extent.height;
         bmi.hdr.biPlanes = 1;
         bmi.hdr.biBitCount = 32;
         if (chain->image_format == VK_FORMAT_R8G8B8A8_UNORM ||
             chain->image_format == VK_FORMAT_R8G8B8A8_SRGB) {
            bmi.hdr.biCompression = BI_BITFIELDS;
            bmi.masks[0] = 0x000000FFu;
            bmi.masks[1] = 0x0000FF00u;
            bmi.masks[2] = 0x00FF0000u;
         } else {
            bmi.hdr.biCompression = BI_RGB;
         }

         if (dst_w == (int)chain->extent.width && dst_h == (int)chain->extent.height) {
            copied = SetDIBitsToDevice(dst_dc,
                              0, 0, chain->extent.width, chain->extent.height,
                              0, 0, 0, chain->extent.height,
                              image->base.cpu_map, (const BITMAPINFO *)&bmi,
                              DIB_RGB_COLORS);
         } else {
            SetStretchBltMode(dst_dc, COLORONCOLOR);
            copied = StretchDIBits(dst_dc,
                          0, 0, dst_w, dst_h,
                          0, 0, (int)chain->extent.width, (int)chain->extent.height,
                          image->base.cpu_map, (const BITMAPINFO *)&bmi,
                          DIB_RGB_COLORS, SRCCOPY);
         }
      }
      ReleaseDC(chain->wnd, dst_dc);
   }

   return copied > 0 ? VK_SUCCESS : VK_ERROR_SURFACE_LOST_KHR;
}

static VkResult
wsi_win32_wait_image(struct wsi_win32_swapchain *chain, uint32_t index)
{
   if (!chain->base.fences || chain->base.fences[index] == VK_NULL_HANDLE)
      return VK_SUCCESS;
   return chain->base.wsi->WaitForFences(chain->base.device, 1,
                                         &chain->base.fences[index], true, UINT64_MAX);
}

static VkResult
wsi_win32_finish_present(struct wsi_win32_swapchain *chain,
                         struct wsi_win32_image *image, VkResult result)
{
   if (result == VK_SUCCESS)
      result = wsi_win32_status(chain);
   if (result == VK_SUCCESS && image->present_id)
      result = wsi_win32_window_status(chain);
   if (result == VK_SUCCESS) {
      if (auto pm = chain->pm) {
         auto &slot = pm->slots[image - chain->images];
         if (FAILED(pm->surface->SetBuffer(slot.buffer.Get())) ||
             FAILED(pm->manager->Present())) {
            InterlockedExchange(&chain->surface->pm_failed, 1);
            result = VK_ERROR_OUT_OF_DATE_KHR;
         } else {
            return wsi_win32_complete_image(chain, image, VK_SUCCESS,
                                             WSI_IMAGE_PRESENTED, image->present_id);
         }
      } else {
         result = wsi_win32_present_image_now(chain, image);
      }
   }
   return wsi_win32_complete_image(chain, image, result,
                                   WSI_IMAGE_IDLE, image->present_id);
}

static int
wsi_win32_present_worker_main(void *arg)
{
   struct wsi_win32_swapchain *chain = (struct wsi_win32_swapchain *)arg;

   for (;;) {
      mtx_lock(&chain->present_worker.mutex);
      while (!chain->present_worker.head && !chain->present_worker.stop) {
         cnd_wait(&chain->present_worker.cond, &chain->present_worker.mutex);
      }
      if (!chain->present_worker.head && chain->present_worker.stop) {
         mtx_unlock(&chain->present_worker.mutex);
         break;
      }
      auto image = chain->present_worker.head;
      chain->present_worker.head = image->next_present;
      if (!chain->present_worker.head)
         chain->present_worker.tail = NULL;
      mtx_unlock(&chain->present_worker.mutex);

      uint32_t image_index = image - chain->images;
      static int wstats = -1;
      if (wstats < 0) {
         const char *e = getenv("TU_FRAME_STATS");
         wstats = (e && e[0] == '1') ? 1 : 0;
      }
      LARGE_INTEGER wf = {}, wt0 = {}, wt1 = {};
      if (wstats) { QueryPerformanceFrequency(&wf); QueryPerformanceCounter(&wt0); }

      VkResult result = wsi_win32_wait_image(chain, image_index);

      if (wstats) {
         QueryPerformanceCounter(&wt1);
         static LARGE_INTEGER prev_t = {};
         static double sum_wait = 0, sum_dt = 0;
         static int wcnt = 0;
         sum_wait += (double)(wt1.QuadPart - wt0.QuadPart) * 1000.0 / wf.QuadPart;
         if (prev_t.QuadPart)
            sum_dt += (double)(wt1.QuadPart - prev_t.QuadPart) * 1000.0 / wf.QuadPart;
         prev_t = wt1;
         wcnt++;
         if (wcnt % 30 == 0) {
            double avg_dt = sum_dt / 30.0;
            fprintf(stderr, "[FRAME-STAT] n=%d avg_frame=%.2fms (%.2f FPS) worker_fence_wait=%.2fms\n",
                    wcnt, avg_dt, avg_dt > 0 ? 1000.0 / avg_dt : 0.0, sum_wait / 30.0);
            fflush(stderr);
            sum_wait = 0; sum_dt = 0;
         }
      }

      wsi_win32_finish_present(chain, image, result);
   }
   return 0;
}

static VkResult
wsi_win32_queue_present(struct wsi_swapchain *drv_chain,
                        uint32_t image_index,
                        uint64_t present_id,
                        const VkPresentRegionKHR *damage)
{
   struct wsi_win32_swapchain *chain = (struct wsi_win32_swapchain *) drv_chain;
   assert(image_index < chain->base.image_count);
   struct wsi_win32_image *image = &chain->images[image_index];

   assert(image->state == WSI_IMAGE_DRAWING);

   if (chain->dxgi)
      return wsi_win32_queue_present_dxgi(chain, image, damage);

   image->present_id = present_id;
   VkResult result;
   if (chain->present_worker.enabled) {
      mtx_lock(&chain->acquire_mutex);
      image->state = WSI_IMAGE_QUEUED;
      mtx_unlock(&chain->acquire_mutex);

      mtx_lock(&chain->present_worker.mutex);
      /* One entry per image. Never bypass queued IDs on large chains. */
      image->next_present = NULL;
      if (chain->present_worker.tail)
         chain->present_worker.tail->next_present = image;
      else
         chain->present_worker.head = image;
      chain->present_worker.tail = image;
      cnd_signal(&chain->present_worker.cond);
      mtx_unlock(&chain->present_worker.mutex);
      result = wsi_win32_status(chain);
   } else {
      result = wsi_win32_finish_present(chain, image,
                                         wsi_win32_wait_image(chain, image_index));
   }

   return result == VK_SUCCESS ? wsi_win32_window_status(chain) : result;
}

static VkResult
wsi_win32_surface_create_swapchain_dxgi(
   wsi_win32_surface *surface,
   VkDevice device,
   struct wsi_win32 *wsi,
   const VkSwapchainCreateInfoKHR *create_info,
   struct wsi_win32_swapchain *chain)
{
   IDXGIFactory4 *factory = wsi->dxgi.factory;
   ID3D12CommandQueue *queue =
      (ID3D12CommandQueue *)wsi->wsi->win32.get_d3d12_command_queue(device);

   DXGI_ALPHA_MODE alpha_mode;
   switch (create_info->compositeAlpha) {
   case VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR:
      alpha_mode = DXGI_ALPHA_MODE_IGNORE;
      break;
   case VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR:
      alpha_mode = DXGI_ALPHA_MODE_PREMULTIPLIED;
      break;
   default:
      alpha_mode = DXGI_ALPHA_MODE_UNSPECIFIED;
      break;
   }

   DXGI_SWAP_CHAIN_DESC1 desc = {
      create_info->imageExtent.width,
      create_info->imageExtent.height,
      DXGI_FORMAT_B8G8R8A8_UNORM,
      create_info->imageArrayLayers > 1,  // Stereo
      { 1 },                              // SampleDesc
      0,                                  // Usage (filled in below)
      create_info->minImageCount,
      DXGI_SCALING_STRETCH,
      DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL,
      alpha_mode,
      chain->base.present_mode == VK_PRESENT_MODE_IMMEDIATE_KHR ?
         DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u
   };

   const VkImageUsageFlags2KHR image_usage = vk_swapchain_usage_flags(create_info);

   if (image_usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT))
      desc.BufferUsage |= DXGI_USAGE_SHADER_INPUT;

   if (image_usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
      desc.BufferUsage |= DXGI_USAGE_RENDER_TARGET_OUTPUT;

   IDXGISwapChain1 *swapchain1;
   if (FAILED(factory->CreateSwapChainForComposition(queue, &desc, NULL, &swapchain1)) ||
       FAILED(swapchain1->QueryInterface(&chain->dxgi)))
      return VK_ERROR_INITIALIZATION_FAILED;

   swapchain1->Release();

   if (!surface->target &&
       FAILED(wsi->dxgi.dcomp->CreateTargetForHwnd(surface->base.hwnd, false, &surface->target)))
      return VK_ERROR_INITIALIZATION_FAILED;

   if (!surface->visual) {
      if (FAILED(wsi->dxgi.dcomp->CreateVisual(&surface->visual)) ||
          FAILED(surface->target->SetRoot(surface->visual)) ||
          FAILED(surface->visual->SetContent(chain->dxgi)) ||
          FAILED(wsi->dxgi.dcomp->Commit()))
         return VK_ERROR_INITIALIZATION_FAILED;

      surface->current_swapchain = chain;
   }
   return VK_SUCCESS;
}

static VkResult
wsi_win32_create_chain(
   VkIcdSurfaceBase *icd_surface,
   VkDevice device,
   struct wsi_device *wsi_device,
   const VkSwapchainCreateInfoKHR *create_info,
   const VkAllocationCallbacks *allocator,
   struct wsi_swapchain **swapchain_out, bool native)
{
   wsi_win32_surface *surface = (wsi_win32_surface *)icd_surface;
   struct wsi_win32 *wsi =
      (struct wsi_win32 *) wsi_device->wsi[VK_ICD_WSI_PLATFORM_WIN32];

   assert(create_info->sType == VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);

   const unsigned num_images = create_info->minImageCount;
   struct wsi_win32_swapchain *chain;
   size_t size = sizeof(*chain) + num_images * sizeof(chain->images[0]);

   chain = (wsi_win32_swapchain *)vk_zalloc(allocator, size,
                     8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);

   if (chain == NULL)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   int ret = mtx_init(&chain->acquire_mutex, mtx_plain);
   if (ret != thrd_success) {
      vk_free(allocator, chain);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   ret = u_cnd_monotonic_init(&chain->acquire_cond);
   if (ret != thrd_success) {
      mtx_destroy(&chain->acquire_mutex);
      vk_free(allocator, chain);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   const VkImageUsageFlags2KHR image_usage = vk_swapchain_usage_flags(create_info);

   struct wsi_dxgi_image_params dxgi_image_params = {
      { WSI_IMAGE_TYPE_DXGI },
   };
   dxgi_image_params.storage_image = (image_usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0;

   struct wsi_cpu_image_params cpu_image_params = {
      { WSI_IMAGE_TYPE_CPU },
   };

   bool supports_dxgi = wsi->dxgi.factory &&
                        wsi->dxgi.dcomp &&
                        wsi->wsi->win32.get_d3d12_command_queue;
   struct wsi_base_image_params *image_params = (supports_dxgi || native) ?
      &dxgi_image_params.base : &cpu_image_params.base;

   VkResult result = wsi_swapchain_init(wsi_device, &chain->base, device,
                                        create_info, image_params,
                                        allocator);
   if (result != VK_SUCCESS) {
      u_cnd_monotonic_destroy(&chain->acquire_cond);
      mtx_destroy(&chain->acquire_mutex);
      vk_free(allocator, chain);
      return result;
   }

   chain->base.destroy = wsi_win32_swapchain_destroy;
   chain->base.get_wsi_image = wsi_win32_get_wsi_image;
   chain->base.acquire_next_image = wsi_win32_acquire_next_image;
   chain->base.release_images = wsi_win32_release_images;
   chain->base.queue_present = wsi_win32_queue_present;
   chain->base.present_mode = wsi_swapchain_get_present_mode(wsi_device, create_info);
   chain->extent = create_info->imageExtent;
   chain->image_format = create_info->imageFormat;
   chain->wnd = surface->base.hwnd;
   {
      RECT rc;
      if (surface->base.hwnd && GetClientRect(surface->base.hwnd, &rc) &&
          rc.right > rc.left && rc.bottom > rc.top) {
         chain->created_client_w = (uint32_t)(rc.right - rc.left);
         chain->created_client_h = (uint32_t)(rc.bottom - rc.top);
      } else {
         chain->created_client_w = create_info->imageExtent.width;
         chain->created_client_h = create_info->imageExtent.height;
      }
   }

   chain->wsi = wsi;
   mtx_lock(&chain->acquire_mutex);
   chain->status = VK_SUCCESS;
   mtx_unlock(&chain->acquire_mutex);

   chain->surface = surface;

   if (native) {
      if (!wsi->d3d11.mutex_init || !wsi_pm_init(chain)) {
         result = VK_ERROR_INITIALIZATION_FAILED;
         goto fail;
      }
      chain->base.image_info.create_mem = wsi_pm_create_memory;
   } else if (image_params->image_type == WSI_IMAGE_TYPE_DXGI) {
      result = wsi_win32_surface_create_swapchain_dxgi(surface, device, wsi, create_info, chain);
      if (result != VK_SUCCESS)
         goto fail;
   } else {
      wsi_pm_detach(surface);
      wsi_win32_try_create_d3d11_swapchain(surface, wsi, create_info, chain);
   }

   for (uint32_t image = 0; image < num_images; image++) {
      result = wsi_win32_image_init(device, chain,
                                    create_info, allocator,
                                    &chain->images[image]);
      if (result != VK_SUCCESS)
         goto fail;

      chain->base.image_count++;
   }

   /* Take ownership of the software fence wait even in synchronous mode.
    * The generic software path cannot publish failures to Win32 acquires.
    */
   chain->base.async_present = !chain->dxgi;
   if (chain->base.async_present)
      chain->base.wait_for_present = wsi_win32_wait_for_present;

   /* Enable async present worker for multi-buffered user-mode swapchains so
    * GPU rendering of frame N+1 overlaps with waiting and presenting frame N. */
   {
      const char *sync_env = getenv("TU_WSI_SYNC");
      if (!chain->dxgi && num_images >= 2 && !(sync_env && sync_env[0] == '1')) {
         if (mtx_init(&chain->present_worker.mutex, mtx_plain) == thrd_success) {
            if (cnd_init(&chain->present_worker.cond) == thrd_success) {
               if (thrd_create(&chain->present_worker.thread,
                               wsi_win32_present_worker_main, chain) == thrd_success) {
                  chain->present_worker.enabled = true;
               } else {
                  cnd_destroy(&chain->present_worker.cond);
                  mtx_destroy(&chain->present_worker.mutex);
               }
            } else {
               mtx_destroy(&chain->present_worker.mutex);
            }
         }
      }
   }

   if (native && !wsi_pm_attach(chain)) {
      result = VK_ERROR_INITIALIZATION_FAILED;
      goto fail;
   }

   *swapchain_out = &chain->base;

   return VK_SUCCESS;

fail:
   if (surface->visual) {
      surface->visual->SetContent(NULL);
      surface->current_swapchain = NULL;
      wsi->dxgi.dcomp->Commit();
   }
   wsi_win32_swapchain_destroy(&chain->base, allocator);
   return result;
}

static VkResult
wsi_win32_surface_create_swapchain(
   VkIcdSurfaceBase *icd_surface,
   VkDevice device,
   struct wsi_device *wsi_device,
   const VkSwapchainCreateInfoKHR *create_info,
   const VkAllocationCallbacks *allocator,
   struct wsi_swapchain **swapchain_out)
{
   const bool candidate =
      wsi_pm_candidate((wsi_win32_surface *)icd_surface, wsi_device, create_info);
   const char *info = getenv("TU_WSI_INFO");
   if (info && info[0] == '1') {
      fprintf(stderr, "[Turnip WSI] PM candidate=%d format=%u usage=%llu images=%u "
              "alpha=%u flags=%u\n", candidate, (unsigned)create_info->imageFormat,
              (unsigned long long)vk_swapchain_usage_flags(create_info),
              create_info->minImageCount, (unsigned)create_info->compositeAlpha,
              create_info->flags);
   }
   if (candidate) {
      VkResult result = wsi_win32_create_chain(icd_surface, device, wsi_device,
                                               create_info, allocator, swapchain_out, true);
      if (result == VK_SUCCESS || result == VK_ERROR_DEVICE_LOST)
         return result;
   }
   return wsi_win32_create_chain(icd_surface, device, wsi_device,
                                 create_info, allocator, swapchain_out, false);
}

static IDXGIFactory4 *
dxgi_get_factory(bool debug)
{
   HMODULE dxgi_mod = LoadLibraryA("DXGI.DLL");
   if (!dxgi_mod) {
      return NULL;
   }

   typedef HRESULT(WINAPI *PFN_CREATE_DXGI_FACTORY2)(UINT flags, REFIID riid, void **ppFactory);
   PFN_CREATE_DXGI_FACTORY2 CreateDXGIFactory2;

   CreateDXGIFactory2 = (PFN_CREATE_DXGI_FACTORY2)GetProcAddress(dxgi_mod, "CreateDXGIFactory2");
   if (!CreateDXGIFactory2) {
      return NULL;
   }

   UINT flags = 0;
   if (debug)
      flags |= DXGI_CREATE_FACTORY_DEBUG;

   IDXGIFactory4 *factory;
   HRESULT hr = CreateDXGIFactory2(flags, IID_PPV_ARGS(&factory));
   if (FAILED(hr)) {
      return NULL;
   }

   return factory;
}

static IDCompositionDevice *
dcomp_get_device()
{
   HMODULE dcomp_mod = LoadLibraryA("DComp.DLL");
   if (!dcomp_mod) {
      return NULL;
   }

   typedef HRESULT (STDAPICALLTYPE *PFN_DCOMP_CREATE_DEVICE)(IDXGIDevice *, REFIID, void **);
   PFN_DCOMP_CREATE_DEVICE DCompositionCreateDevice;

   DCompositionCreateDevice = (PFN_DCOMP_CREATE_DEVICE)GetProcAddress(dcomp_mod, "DCompositionCreateDevice");
   if (!DCompositionCreateDevice) {
      return NULL;
   }

   IDCompositionDevice *device;
   HRESULT hr = DCompositionCreateDevice(NULL, IID_PPV_ARGS(&device));
   if (FAILED(hr)) {
      return NULL;
   }

   return device;
}

VkResult
wsi_win32_init_wsi(struct wsi_device *wsi_device,
                   const VkAllocationCallbacks *alloc,
                   VkPhysicalDevice physical_device)
{
   struct wsi_win32 *wsi;
   VkResult result;

   wsi = (wsi_win32 *)vk_zalloc(alloc, sizeof(*wsi), 8,
                   VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE);
   if (!wsi) {
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
      goto fail;
   }

   wsi->physical_device = physical_device;
   wsi->alloc = alloc;
   wsi->wsi = wsi_device;

   if (mtx_init(&wsi->d3d11.mutex, mtx_plain) == thrd_success)
      wsi->d3d11.mutex_init = true;

   if (!wsi_device->sw) {
      wsi->dxgi.factory = dxgi_get_factory(WSI_DEBUG & WSI_DEBUG_DXGI);
      if (!wsi->dxgi.factory) {
         vk_free(alloc, wsi);
         result = VK_ERROR_INITIALIZATION_FAILED;
         goto fail;
      }
      wsi->dxgi.dcomp = dcomp_get_device();
      if (!wsi->dxgi.dcomp) {
         wsi->dxgi.factory->Release();
         vk_free(alloc, wsi);
         result = VK_ERROR_INITIALIZATION_FAILED;
         goto fail;
      }
   }

   wsi->base.get_support = wsi_win32_surface_get_support;
   wsi->base.get_capabilities2 = wsi_win32_surface_get_capabilities2;
   wsi->base.get_formats = wsi_win32_surface_get_formats;
   wsi->base.get_formats2 = wsi_win32_surface_get_formats2;
   wsi->base.get_present_modes = wsi_win32_surface_get_present_modes;
   wsi->base.get_present_rectangles = wsi_win32_surface_get_present_rectangles;
   wsi->base.create_swapchain = wsi_win32_surface_create_swapchain;

   wsi_device->wsi[VK_ICD_WSI_PLATFORM_WIN32] = &wsi->base;

   return VK_SUCCESS;

fail:
   wsi_device->wsi[VK_ICD_WSI_PLATFORM_WIN32] = NULL;

   return result;
}

void
wsi_win32_finish_wsi(struct wsi_device *wsi_device,
                  const VkAllocationCallbacks *alloc)
{
   struct wsi_win32 *wsi =
      (struct wsi_win32 *)wsi_device->wsi[VK_ICD_WSI_PLATFORM_WIN32];
   if (!wsi)
      return;

   if (wsi->dxgi.factory)
      wsi->dxgi.factory->Release();
   if (wsi->dxgi.dcomp)
      wsi->dxgi.dcomp->Release();

   if (wsi->d3d11.factory)
      wsi->d3d11.factory->Release();
   if (wsi->d3d11.context)
      wsi->d3d11.context->Release();
   if (wsi->d3d11.device)
      wsi->d3d11.device->Release();
   if (wsi->d3d11.d3d11_mod)
      FreeLibrary(wsi->d3d11.d3d11_mod);
   if (wsi->d3d11.mutex_init)
      mtx_destroy(&wsi->d3d11.mutex);

   vk_free(alloc, wsi);
}
