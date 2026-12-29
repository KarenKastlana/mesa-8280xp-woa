using Microsoft::WRL::ComPtr;

struct pm_module {
   HMODULE mod = nullptr;
   ~pm_module() { if (mod) FreeLibrary(mod); }
};

struct pm_handle {
   HANDLE value = nullptr;
   ~pm_handle() { if (value) CloseHandle(value); }
};

struct pm_slot {
   ComPtr<ID3D12Resource> texture;
   ComPtr<ID3D11Texture2D> view;
   ComPtr<IPresentationBuffer> buffer;
   pm_handle available;
};

struct wsi_win32_pm {
   pm_module dcomp, d3d12;
   pm_handle handle, lost, wake;
   ComPtr<ID3D11Device1> device;
   ComPtr<ID3D12Device> allocator;
   ComPtr<IDCompositionDesktopDevice> dc;
   ComPtr<IDCompositionTarget> target;
   ComPtr<IDCompositionVisual2> visual;
   ComPtr<IUnknown> content;
   ComPtr<IPresentationManager> manager;
   ComPtr<IPresentationSurface> surface;
   pm_slot slots[16];
   LUID luid = {};
   uint64_t presents = 0, reuses = 0;
   bool info = false;
};

static bool
wsi_pm_candidate(wsi_win32_surface *surface, wsi_device *wsi,
                 const VkSwapchainCreateInfoKHR *ci)
{
   const char *enabled = getenv("TU_WSI_NATIVE_PM");
   if (!enabled || strcmp(enabled, "1") || !wsi->win32.import_native_image ||
       !wsi->sw || wsi->wants_linear || InterlockedCompareExchange(&surface->pm_failed, 0, 0))
      return false;

   HWND wnd = surface->base.hwnd;
   RECT rect;
   DWORD pid = 0;
   const VkImageUsageFlags2KHR allowed_usage =
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
      VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
      VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
   const auto usage = vk_swapchain_usage_flags(ci);
   if (!IsWindow(wnd) || !GetWindowThreadProcessId(wnd, &pid) ||
       pid != GetCurrentProcessId() ||
       !GetClientRect(wnd, &rect) || !ci->imageExtent.width || !ci->imageExtent.height ||
       ci->imageExtent.width != (UINT)rect.right || ci->imageExtent.height != (UINT)rect.bottom ||
       ci->imageColorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ||
       ci->imageArrayLayers != 1 || ci->flags || ci->minImageCount < 2 ||
       ci->minImageCount > ARRAY_SIZE(((wsi_win32_pm *)0)->slots) ||
       ci->preTransform != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ||
       ci->compositeAlpha != VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ||
       !(usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ||
       (usage & ~allowed_usage) ||
       vk_find_struct_const(ci->pNext, IMAGE_COMPRESSION_CONTROL_EXT))
      return false;

   /* Keep the original top-level policy. The child path was validated
    * with an opaque RGBA surface on a layered, click-through HWND.
    * Attach the visual to that HWND so its parent retains its own tree.
    */
   const DWORD mask = WS_EX_LAYERED | WS_EX_TRANSPARENT;
   const DWORD ex = GetWindowLongPtrW(wnd, GWL_EXSTYLE);
   if (GetWindowLongPtrW(wnd, GWL_STYLE) & WS_CHILD) {
      if ((ex & mask) != mask || ci->imageFormat != VK_FORMAT_R8G8B8A8_UNORM)
         return false;
   } else if (GetAncestor(wnd, GA_ROOT) != wnd || (ex & mask) ||
              (ci->imageFormat != VK_FORMAT_B8G8R8A8_UNORM &&
               ci->imageFormat != VK_FORMAT_B8G8R8A8_SRGB)) {
      return false;
   }

   return wsi_win32_can_use_d3d11_dxgi(true);
}

static bool
wsi_pm_init(wsi_win32_swapchain *chain)
{
   auto pm = chain->pm = new (std::nothrow) wsi_win32_pm{};
   if (!pm)
      return false;
   const char *info = getenv("TU_WSI_INFO");
   pm->info = info && info[0] == '1';
   pm->dcomp.mod = LoadLibraryExW(L"dcomp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
   pm->d3d12.mod = LoadLibraryExW(L"d3d12.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
   if (!pm->dcomp.mod || !pm->d3d12.mod)
      return false;
   auto create_factory = (decltype(&CreatePresentationFactory))
      GetProcAddress(pm->dcomp.mod, "CreatePresentationFactory");
   auto create_dc = (decltype(&DCompositionCreateDevice2))
      GetProcAddress(pm->dcomp.mod, "DCompositionCreateDevice2");
   auto create_handle = (decltype(&DCompositionCreateSurfaceHandle))
      GetProcAddress(pm->dcomp.mod, "DCompositionCreateSurfaceHandle");
   auto create_device = (decltype(&D3D12CreateDevice))
      GetProcAddress(pm->d3d12.mod, "D3D12CreateDevice");
   if (!create_factory || !create_dc || !create_handle || !create_device)
      return false;

   auto wsi = chain->wsi;
   mtx_lock(&wsi->d3d11.mutex);
   bool ready = wsi_win32_ensure_d3d11_locked(wsi);
   mtx_unlock(&wsi->d3d11.mutex);
   if (!ready)
      return false;

   ComPtr<IDXGIDevice> dxgi;
   ComPtr<IDXGIAdapter> adapter;
   ComPtr<IPresentationFactory> factory;
   DXGI_ADAPTER_DESC desc = {};
   if (FAILED(wsi->d3d11.device->QueryInterface(IID_PPV_ARGS(&pm->device))) ||
       FAILED(pm->device.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) ||
       FAILED(adapter->GetDesc(&desc)) ||
       FAILED(create_device(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&pm->allocator))) ||
       FAILED(create_factory(pm->device.Get(), IID_PPV_ARGS(&factory))) ||
       !factory->IsPresentationSupported() ||
       FAILED(factory->CreatePresentationManager(&pm->manager)))
      return false;
   pm->luid = desc.AdapterLuid;

   auto old = chain->surface->current_swapchain;
   if (old && old->pm) {
      pm->dc = old->pm->dc;
      pm->target = old->pm->target;
      pm->visual = old->pm->visual;
   } else if (FAILED(create_dc(pm->device.Get(), IID_PPV_ARGS(&pm->dc))) ||
              FAILED(pm->dc->CreateTargetForHwnd(chain->wnd, TRUE, &pm->target)) ||
              FAILED(pm->dc->CreateVisual(&pm->visual)) ||
              FAILED(pm->target->SetRoot(pm->visual.Get()))) {
      return false;
   }

   pm->wake.value = CreateEventW(nullptr, TRUE, FALSE, nullptr);
   RECT rect = { 0, 0, (LONG)chain->extent.width, (LONG)chain->extent.height };
   PresentationTransform transform = { 1, 0, 0, 1, 0, 0 };
   return pm->wake.value && SUCCEEDED(pm->manager->GetLostEvent(&pm->lost.value)) &&
          SUCCEEDED(create_handle(COMPOSITIONOBJECT_ALL_ACCESS, nullptr, &pm->handle.value)) &&
          SUCCEEDED(pm->manager->CreatePresentationSurface(pm->handle.value, &pm->surface)) &&
          SUCCEEDED(pm->dc->CreateSurfaceFromHandle(pm->handle.value, &pm->content)) &&
          SUCCEEDED(pm->surface->SetSourceRect(&rect)) &&
          SUCCEEDED(pm->surface->SetTransform(&transform)) &&
          SUCCEEDED(pm->surface->SetColorSpace(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)) &&
          SUCCEEDED(pm->surface->SetAlphaMode(DXGI_ALPHA_MODE_IGNORE));
}

static VkResult
wsi_pm_create_memory(const struct wsi_swapchain *base,
                     const struct wsi_image_info *info, struct wsi_image *image)
{
   auto chain = (wsi_win32_swapchain *)base;
   auto pm = chain->pm;
   auto &slot = pm->slots[base->image_count];
   if (base->blit.type != WSI_SWAPCHAIN_NO_BLIT ||
       info->create.tiling != VK_IMAGE_TILING_OPTIMAL)
      return VK_ERROR_FORMAT_NOT_SUPPORTED;

   D3D12_HEAP_PROPERTIES heap = {};
   heap.Type = D3D12_HEAP_TYPE_DEFAULT;
   heap.CreationNodeMask = heap.VisibleNodeMask = 1;
   D3D12_RESOURCE_DESC desc = {};
   desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc.Width = chain->extent.width;
   desc.Height = chain->extent.height;
   desc.MipLevels = desc.DepthOrArraySize = desc.SampleDesc.Count = 1;
   desc.Format = wsi_win32_vk_to_dxgi_format(chain->image_format);
   desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
   auto allocation = pm->allocator->GetResourceAllocationInfo(0, 1, &desc);
   pm_handle nt;
   if (!allocation.SizeInBytes || allocation.SizeInBytes > UINT32_MAX ||
       allocation.Alignment != 65536 ||
       FAILED(pm->allocator->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &desc,
                                                     D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                     IID_PPV_ARGS(&slot.texture))) ||
       FAILED(pm->allocator->CreateSharedHandle(slot.texture.Get(), nullptr, GENERIC_ALL,
                                               nullptr, &nt.value)) ||
       FAILED(pm->device->OpenSharedResource1(nt.value, IID_PPV_ARGS(&slot.view))) ||
       FAILED(pm->manager->AddBufferFromResource(slot.view.Get(), &slot.buffer)) ||
       FAILED(slot.buffer->GetAvailableEvent(&slot.available.value)))
      return VK_ERROR_INITIALIZATION_FAILED;

   return base->wsi->win32.import_native_image(base->device, image->image, nt.value,
                                               &pm->luid, allocation.SizeInBytes,
                                               &base->alloc, &image->memory);
}

static void
wsi_pm_detach(wsi_win32_surface *surface)
{
   auto current = surface->current_swapchain;
   if (current && current->pm) {
      auto pm = current->pm;
      pm->visual->SetContent(nullptr);
      pm->dc->Commit();
      pm->dc->WaitForCommitCompletion();
      surface->current_swapchain = nullptr;
   }
}

static bool
wsi_pm_attach(wsi_win32_swapchain *chain)
{
   auto pm = chain->pm;
   if (FAILED(pm->visual->SetContent(pm->content.Get())) ||
       FAILED(pm->dc->Commit()) || FAILED(pm->dc->WaitForCommitCompletion()))
      return false;
   chain->surface->current_swapchain = chain;
   if (pm->info)
      fprintf(stderr, "[Turnip WSI] %ux%u backend=Native-PM images=%u blit=%u\n",
              chain->extent.width, chain->extent.height, chain->base.image_count,
              (unsigned)chain->base.blit.type);
   return true;
}
