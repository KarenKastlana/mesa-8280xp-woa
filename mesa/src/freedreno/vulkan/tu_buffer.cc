/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 * SPDX-License-Identifier: MIT
 *
 * based in part on anv driver which is:
 * Copyright © 2015 Intel Corporation
 */

#include "tu_buffer.h"

#include "vk_android.h"
#include "vk_common_entrypoints.h"
#include "vk_debug_utils.h"

#include "tu_device.h"
#include "tu_rmv.h"

#ifdef TU_HAS_WDDM
static bool
wddm_external_buffer_supported(const struct tu_physical_device *physical,
                               VkExternalMemoryHandleTypeFlags handles,
                               VkBufferCreateFlags flags, VkBufferUsageFlags2 usage)
{
   const VkBufferUsageFlags2 transfer = VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT |
                                        VK_BUFFER_USAGE_2_TRANSFER_DST_BIT;
   if (flags || !usage)
      return false;
   if (handles == VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT)
      return physical->wddm_host_memory_types != 0;
   if (handles == VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT)
      return physical->wddm_external_memory_types != 0;
   return physical->wddm_external_memory_types &&
          handles == VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT &&
          !(usage & ~transfer);
}

static void
wddm_external_buffer_requirements(const struct tu_physical_device *physical,
                                  VkExternalMemoryHandleTypeFlags type,
                                  VkMemoryRequirements2 *requirements)
{
   auto &req = requirements->memoryRequirements;
   if (type == VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT) {
      req.memoryTypeBits = physical->wddm_host_memory_types;
      req.size = align64(req.size, 4096);
      return;
   }
   req.memoryTypeBits = physical->wddm_external_memory_types;
   if (type != VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT)
      return;
   auto dedicated = vk_find_struct(requirements->pNext, MEMORY_DEDICATED_REQUIREMENTS);
   if (dedicated)
      dedicated->requiresDedicatedAllocation = dedicated->prefersDedicatedAllocation = VK_TRUE;
}

VKAPI_ATTR void VKAPI_CALL
tu_wddm_GetBufferMemoryRequirements2(VkDevice device,
                                    const VkBufferMemoryRequirementsInfo2 *info,
                                    VkMemoryRequirements2 *requirements)
{
   vk_common_GetBufferMemoryRequirements2(device, info, requirements);
   VK_FROM_HANDLE(tu_device, dev, device);
   VK_FROM_HANDLE(tu_buffer, buffer, info->buffer);
   if (buffer->wddm_external)
      wddm_external_buffer_requirements(dev->physical_device, buffer->wddm_external, requirements);
}
#endif

VKAPI_ATTR VkResult VKAPI_CALL
tu_CreateBuffer(VkDevice _device,
                const VkBufferCreateInfo *pCreateInfo,
                const VkAllocationCallbacks *pAllocator,
                VkBuffer *pBuffer)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   struct tu_buffer *buffer;

   buffer = static_cast<struct tu_buffer *>(vk_buffer_create(
      &device->vk, pCreateInfo, pAllocator, sizeof(*buffer)));
   if (buffer == NULL)
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

#ifdef TU_HAS_WDDM
   const auto external = vk_find_struct_const(pCreateInfo->pNext, EXTERNAL_MEMORY_BUFFER_CREATE_INFO);
   if (external && (external->handleTypes & TU_WDDM_MEMORY_HANDLES)) {
      const bool host = external->handleTypes == VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
      if (!(host ? device->vk.enabled_extensions.EXT_external_memory_host :
                   device->vk.enabled_extensions.KHR_external_memory_win32) ||
          !wddm_external_buffer_supported(device->physical_device, external->handleTypes,
                                          pCreateInfo->flags, buffer->vk.usage)) {
         vk_buffer_destroy(&device->vk, pAllocator, &buffer->vk);
         return VK_ERROR_INVALID_EXTERNAL_HANDLE;
      }
      buffer->wddm_external = external->handleTypes;
   }
#endif
   if (pCreateInfo->flags & VK_BUFFER_CREATE_SPARSE_BINDING_BIT) {
      struct tu_instance *instance = device->physical_device->instance;
      BITMASK_ENUM(tu_sparse_vma_flags) flags = 0;
      uint64_t client_address = 0;

      if (pCreateInfo->flags & VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT)
         flags |= TU_SPARSE_VMA_MAP_ZERO;
      if (pCreateInfo->flags & VK_BUFFER_CREATE_DEVICE_ADDRESS_CAPTURE_REPLAY_BIT)
         flags |= TU_SPARSE_VMA_REPLAYABLE;
      if (pCreateInfo->flags & VK_BUFFER_CREATE_DESCRIPTOR_BUFFER_CAPTURE_REPLAY_BIT_EXT)
         flags |= TU_SPARSE_VMA_REPLAYABLE;

      const VkBufferOpaqueCaptureAddressCreateInfo *replay_info =
         vk_find_struct_const(pCreateInfo->pNext,
                              BUFFER_OPAQUE_CAPTURE_ADDRESS_CREATE_INFO);
      if (replay_info && replay_info->opaqueCaptureAddress) {
         client_address = replay_info->opaqueCaptureAddress;
         flags |= TU_SPARSE_VMA_REPLAYABLE;
      }

      const VkOpaqueCaptureDescriptorDataCreateInfoEXT *descriptor_replay_info =
         vk_find_struct_const(pCreateInfo->pNext, OPAQUE_CAPTURE_DESCRIPTOR_DATA_CREATE_INFO_EXT);
      if (descriptor_replay_info && descriptor_replay_info->opaqueCaptureDescriptorData) {
         client_address = *static_cast<const uint64_t *>(descriptor_replay_info->opaqueCaptureDescriptorData);
         flags |= TU_SPARSE_VMA_REPLAYABLE;
      }

      const VkBufferDeviceAddressAlignmentAllocateInfoVALVE *align_info =
         vk_find_struct_const(pCreateInfo->pNext,
                              BUFFER_DEVICE_ADDRESS_ALIGNMENT_ALLOCATE_INFO_VALVE);
      uint64_t alignment = align_info ? align_info->alignment : 0;

      VkResult result =
         tu_sparse_vma_init(device, &buffer->vk.base, &buffer->vma,
                            &buffer->vk.device_address, flags,
                            pCreateInfo->size, alignment, client_address);

      if (result != VK_SUCCESS) {
         vk_buffer_destroy(&device->vk, pAllocator, &buffer->vk);
         return result;
      }

      vk_address_binding_report(&instance->vk, &buffer->vk.base,
                                buffer->vk.device_address, buffer->vk.size,
                                VK_DEVICE_ADDRESS_BINDING_TYPE_BIND_EXT);
   }

   TU_RMV(buffer_create, device, buffer);

#ifdef HAVE_PERFETTO
   tu_perfetto_log_create_buffer(device, buffer);
#endif

   *pBuffer = tu_buffer_to_handle(buffer);

   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
tu_DestroyBuffer(VkDevice _device,
                 VkBuffer _buffer,
                 const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   VK_FROM_HANDLE(tu_buffer, buffer, _buffer);
   struct tu_instance *instance = device->physical_device->instance;

   if (!buffer)
      return;

   TU_RMV(buffer_destroy, device, buffer);

#ifdef HAVE_PERFETTO
   tu_perfetto_log_destroy_buffer(device, buffer);
#endif

   if (buffer->vk.create_flags & VK_BUFFER_CREATE_SPARSE_BINDING_BIT) {
      vk_address_binding_report(&instance->vk, &buffer->vk.base,
                                buffer->vk.device_address, buffer->vk.size,
                                VK_DEVICE_ADDRESS_BINDING_TYPE_UNBIND_EXT);
      tu_sparse_vma_finish(device, &buffer->vma);
   } else if (buffer->vk.device_address) {
      vk_address_binding_report(&instance->vk, &buffer->vk.base,
                                buffer->vk.device_address, buffer->bo_size,
                                VK_DEVICE_ADDRESS_BINDING_TYPE_UNBIND_EXT);
   }


   vk_buffer_destroy(&device->vk, pAllocator, &buffer->vk);
}

VKAPI_ATTR void VKAPI_CALL
tu_GetDeviceBufferMemoryRequirements(
   VkDevice _device,
   const VkDeviceBufferMemoryRequirements *pInfo,
   VkMemoryRequirements2 *pMemoryRequirements)
{
   VK_FROM_HANDLE(tu_device, device, _device);

   uint64_t size = pInfo->pCreateInfo->size;
   uint32_t alignment =
      (pInfo->pCreateInfo->flags & VK_BUFFER_CREATE_SPARSE_BINDING_BIT) ?
      os_page_size : 64;
   pMemoryRequirements->memoryRequirements = (VkMemoryRequirements) {
      .size = MAX2(align64(size, alignment), size),
      .alignment = alignment,
      .memoryTypeBits = (1 << device->physical_device->memory.non_lazy_type_count) - 1,
   };

   vk_foreach_struct(sType, ext, pMemoryRequirements->pNext) {
      switch (sType) {
      case VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS: {
         VkMemoryDedicatedRequirements *req =
            static_cast<VkMemoryDedicatedRequirements *>(ext);
         req->requiresDedicatedAllocation = false;
         req->prefersDedicatedAllocation = req->requiresDedicatedAllocation;
         break;
      }
      default:
         break;
      }
   }
#ifdef TU_HAS_WDDM
   const auto external = vk_find_struct_const(pInfo->pCreateInfo->pNext,
                                             EXTERNAL_MEMORY_BUFFER_CREATE_INFO);
   const auto usage2 = vk_find_struct_const(pInfo->pCreateInfo->pNext,
                                           BUFFER_USAGE_FLAGS_2_CREATE_INFO_KHR);
   if (external &&
       wddm_external_buffer_supported(device->physical_device, external->handleTypes,
                                      pInfo->pCreateInfo->flags,
                                      usage2 ? usage2->usage : pInfo->pCreateInfo->usage))
      wddm_external_buffer_requirements(device->physical_device, external->handleTypes, pMemoryRequirements);
#endif
}

VKAPI_ATTR void VKAPI_CALL
tu_GetPhysicalDeviceExternalBufferProperties(
   VkPhysicalDevice physicalDevice,
   const VkPhysicalDeviceExternalBufferInfo *pExternalBufferInfo,
   VkExternalBufferProperties *pExternalBufferProperties)
{
   BITMASK_ENUM(VkExternalMemoryFeatureFlagBits) flags = 0;
   VkExternalMemoryHandleTypeFlags export_flags = 0;
   VkExternalMemoryHandleTypeFlags compat_flags = 0;
   switch (pExternalBufferInfo->handleType) {
#ifdef TU_HAS_WDDM
   case VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT:
   case VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT:
   case VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT: {
      VK_FROM_HANDLE(tu_physical_device, physical, physicalDevice);
      const auto usage2 = vk_find_struct_const(pExternalBufferInfo->pNext,
                                              BUFFER_USAGE_FLAGS_2_CREATE_INFO_KHR);
      if (wddm_external_buffer_supported(physical, pExternalBufferInfo->handleType,
                                         pExternalBufferInfo->flags,
                                         usage2 ? usage2->usage : pExternalBufferInfo->usage)) {
         compat_flags = pExternalBufferInfo->handleType;
         flags = VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
         if (compat_flags == VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT)
            flags |= VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT;
         if (compat_flags == VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT)
            flags |= VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT;
      }
      break;
   }
#endif
   case VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT:
   case VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT:
      flags = VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT |
              VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
      compat_flags = export_flags =
         VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT |
         VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
      break;
#ifndef TU_HAS_WDDM
   case VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT:
      flags = VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
      compat_flags = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
      break;
#endif
   case VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID:
      vk_android_get_ahb_buffer_properties(
         physicalDevice, pExternalBufferInfo, pExternalBufferProperties);
      return;
   default:
      break;
   }
   pExternalBufferProperties->externalMemoryProperties =
      (VkExternalMemoryProperties) {
         .externalMemoryFeatures = flags,
         .exportFromImportedHandleTypes = export_flags,
         .compatibleHandleTypes = compat_flags,
      };
}

VKAPI_ATTR VkResult VKAPI_CALL
tu_BindBufferMemory2(VkDevice device,
                     uint32_t bindInfoCount,
                     const VkBindBufferMemoryInfo *pBindInfos)
{
   VK_FROM_HANDLE(tu_device, dev, device);
   struct tu_instance *instance = dev->physical_device->instance;

   for (uint32_t i = 0; i < bindInfoCount; ++i) {
      VK_FROM_HANDLE(tu_device_memory, mem, pBindInfos[i].memory);
      VK_FROM_HANDLE(tu_buffer, buffer, pBindInfos[i].buffer);

      const VkBindMemoryStatusKHR *status =
         vk_find_struct_const(pBindInfos[i].pNext, BIND_MEMORY_STATUS_KHR);
      if (status)
         *status->pResult = VK_SUCCESS;

      if (mem) {
         buffer->bo = mem->bo;
         buffer->vk.device_address = mem->bo->iova + pBindInfos[i].memoryOffset;
         if (buffer->vk.usage &
             (VK_BUFFER_USAGE_2_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT |
              VK_BUFFER_USAGE_2_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT))
            tu_bo_allow_dump(dev, mem->bo);
#ifdef HAVE_PERFETTO
         tu_perfetto_log_bind_buffer(dev, buffer);
#endif
         buffer->bo_size = mem->bo->size;
      } else {
         buffer->bo = NULL;
      }

      TU_RMV(buffer_bind, dev, buffer);

      if (buffer->bo) {
         vk_address_binding_report(&instance->vk, &buffer->vk.base,
                                   buffer->bo->iova, buffer->bo->size,
                                   VK_DEVICE_ADDRESS_BINDING_TYPE_BIND_EXT);
      }
   }
   return VK_SUCCESS;
}

uint64_t tu_GetBufferOpaqueCaptureAddress(
   VkDevice _device,
   const VkBufferDeviceAddressInfo* pInfo)
{
   VK_FROM_HANDLE(tu_buffer, buffer, pInfo->buffer);

   /* Sparse buffers have their own iova allocation, but all others do not so
    * we only care about sparse buffers.
    */
   if (buffer->vk.create_flags & VK_BUFFER_CREATE_SPARSE_BINDING_BIT)
      return buffer->vk.device_address;

   return 0;
}

VkResult VKAPI_CALL
tu_GetBufferOpaqueCaptureDescriptorDataEXT(VkDevice device,
                                                  const VkBufferCaptureDescriptorDataInfoEXT *pInfo,
                                                  void *pData)
{
   VK_FROM_HANDLE(tu_buffer, buffer, pInfo->buffer);

   if (buffer->vk.create_flags & VK_BUFFER_CREATE_SPARSE_BINDING_BIT) {
      /* Save the buffer iova so that when replaying sparse buffers have a
       * consistent iova and therefore consistent descriptor contents.
       */
      memcpy(pData, &buffer->vk.device_address, sizeof(buffer->vk.device_address));
   } else {
      memset(pData, 0, sizeof(buffer->vk.device_address));
   }

   return VK_SUCCESS;
}
