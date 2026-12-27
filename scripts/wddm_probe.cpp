// SC8280XP WDDM bring-up. Context and allocation layouts adapted from
// strongtz/mesa 16f87fbcc8e1 src/freedreno/vulkan/tu_knl_wddm.cc.
#include <windows.h>
#include <winternl.h>
#include <d3dkmthk.h>
#include <dxgi1_4.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
using Microsoft::WRL::ComPtr;

static bool check(const char *op, LONG status) {
    printf("%s 0x%08lx\n", op, (unsigned long)status);
    return status >= 0;
}
#define TRY(call) if (!check(#call, (call))) return 1

struct Session {
    D3DKMT_OPENADAPTERFROMLUID adapter{};
    D3DKMT_CREATEDEVICE device{};
    D3DKMT_CREATEPAGINGQUEUE paging{};
    D3DKMT_CREATECONTEXTVIRTUAL context{};
    D3DDDI_ALLOCATIONINFO2 info{};
    D3DDDI_MAPGPUVIRTUALADDRESS map{};
    D3DKMT_CREATESYNCHRONIZATIONOBJECT2 fence{};
    bool locked = false;
    D3DDDI_ALLOCATIONINFO2 host_info{};
    D3DDDI_MAPGPUVIRTUALADDRESS host_map{};
    void *host = nullptr;
    bool close() {
        bool ok = true;
        if (fence.hSyncObject) {
            D3DKMT_DESTROYSYNCHRONIZATIONOBJECT d{fence.hSyncObject};
            ok &= check("destroy fence", D3DKMTDestroySynchronizationObject(&d));
            fence.hSyncObject = 0;
        }
        if (locked) {
            D3DKMT_UNLOCK2 u{};
            u.hDevice = device.hDevice;
            u.hAllocation = info.hAllocation;
            ok &= check("unlock", D3DKMTUnlock2(&u));
            locked = false;
        }
        if (map.VirtualAddress) {
            D3DKMT_FREEGPUVIRTUALADDRESS f{};
            f.hAdapter = adapter.hAdapter;
            f.BaseAddress = map.VirtualAddress;
            f.Size = map.SizeInPages * 4096;
            ok &= check("free VA", D3DKMTFreeGpuVirtualAddress(&f));
            map.VirtualAddress = 0;
        }
        if (info.hAllocation) {
            D3DKMT_DESTROYALLOCATION2 d{};
            d.hDevice = device.hDevice;
            d.phAllocationList = &info.hAllocation;
            d.AllocationCount = 1;
            ok &= check("destroy allocation", D3DKMTDestroyAllocation2(&d));
            info.hAllocation = 0;
        }
        if (host_map.VirtualAddress) {
            D3DKMT_FREEGPUVIRTUALADDRESS f{};
            f.hAdapter = adapter.hAdapter;
            f.BaseAddress = host_map.VirtualAddress;
            f.Size = host_map.SizeInPages * 4096;
            ok &= check("free host VA", D3DKMTFreeGpuVirtualAddress(&f));
            host_map.VirtualAddress = 0;
        }
        if (host_info.hAllocation) {
            D3DKMT_DESTROYALLOCATION2 d{};
            d.hDevice = device.hDevice;
            d.phAllocationList = &host_info.hAllocation;
            d.AllocationCount = 1;
            d.Flags.SynchronousDestroy = 1;
            ok &= check("destroy host allocation", D3DKMTDestroyAllocation2(&d));
            host_info.hAllocation = 0;
        }
        if (context.hContext) {
            D3DKMT_DESTROYCONTEXT c{context.hContext};
            ok &= check("destroy context", D3DKMTDestroyContext(&c));
            context.hContext = 0;
        }
        if (paging.hPagingQueue) {
            D3DDDI_DESTROYPAGINGQUEUE q{paging.hPagingQueue};
            ok &= check("destroy paging", D3DKMTDestroyPagingQueue(&q));
            paging.hPagingQueue = 0;
        }
        if (device.hDevice) {
            D3DKMT_DESTROYDEVICE d{device.hDevice};
            ok &= check("destroy device", D3DKMTDestroyDevice(&d));
            device.hDevice = 0;
        }
        if (host) {
            ok &= !!VirtualFree(host, 0, MEM_RELEASE);
            host = nullptr;
        }
        if (adapter.hAdapter) {
            D3DKMT_CLOSEADAPTER a{adapter.hAdapter};
            ok &= check("close adapter", D3DKMTCloseAdapter(&a));
            adapter.hAdapter = 0;
        }
        return ok;
    }
    ~Session() { close(); }
    bool wait(UINT64 value) {
        if (!value) return true;
        auto p = static_cast<volatile UINT64 *>(paging.FenceValueCPUVirtualAddress);
        if (!p) return false;
        for (int i = 0; i < 5000; i++) {
            UINT64 v = *p;
            if (v == UINT64_MAX) return false;
            if (v >= value) return true;
            Sleep(1);
        }
        return false;
    }
};

static int run(IDXGIAdapter1 *gpu, LUID luid, bool memory, bool submit, bool host, bool standard, bool existing) {
    Session s;
    s.adapter.AdapterLuid = luid;
    TRY(D3DKMTOpenAdapterFromLuid(&s.adapter));
    alignas(8) uint32_t qct[460]{};
    D3DKMT_QUERYADAPTERINFO q{};
    q.hAdapter = s.adapter.hAdapter;
    q.Type = KMTQAITYPE_UMDRIVERPRIVATE;
    q.pPrivateDriverData = qct;
    q.PrivateDriverDataSize = sizeof(qct);
    TRY(D3DKMTQueryAdapterInfo(&q));
    printf("QCT %u.%u chip=%#x GMEM=%u offset960=%u\n",
           qct[1], qct[2], qct[4], qct[100], qct[240]);
    if (qct[1]!=4 || qct[2]!=49 || qct[4]!=0x5002b2 || qct[100]!=4194304)
        return 2;
    ComPtr<ID3D12Device> d3d;
    TRY(D3D12CreateDevice(gpu, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d3d)));
    D3D12_FEATURE_DATA_GPU_VIRTUAL_ADDRESS_SUPPORT caps{};
    TRY(d3d->CheckFeatureSupport(D3D12_FEATURE_GPU_VIRTUAL_ADDRESS_SUPPORT,
                                 &caps, sizeof(caps)));
    UINT bits = caps.MaxGPUVirtualAddressBitsPerProcess;
    printf("VA bits per process=%u per resource=%u\n", bits,
           caps.MaxGPUVirtualAddressBitsPerResource);
    d3d.Reset();
    if (!memory) return s.close() ? 0 : 1;
    if (bits < 33 || bits > 63) return 3;
    s.device.hAdapter = s.adapter.hAdapter;
    TRY(D3DKMTCreateDevice(&s.device));
    s.paging.hDevice = s.device.hDevice;
    TRY(D3DKMTCreatePagingQueue(&s.paging));
    uint32_t ctx[16] = {64, 3, 8, 65536, 0, 0, 0, 65536};
    s.context.hDevice = s.device.hDevice;
    s.context.EngineAffinity = 1;
    s.context.pPrivateDriverData = ctx;
    s.context.PrivateDriverDataSize = sizeof(ctx);
    TRY(D3DKMTCreateContextVirtual(&s.context));
    constexpr uint32_t size = 65536;
    alignas(8) uint32_t data[76]{};
    data[0] = sizeof(data);
    data[4] = data[6] = data[57] = data[59] = data[60] = data[63] = data[65] = size;
    data[14] = data[58] = data[61] = data[62] = 1;
    data[52] = 7;
    s.info.pPrivateDriverData = data;
    s.info.PrivateDriverDataSize = sizeof(data);
    D3DKMT_CREATEALLOCATION a{};
    a.hDevice = s.device.hDevice;
    a.NumAllocations = 1;
    a.pAllocationInfo2 = &s.info;
    TRY(D3DKMTCreateAllocation2(&a));
    s.map.hPagingQueue = s.paging.hPagingQueue;
    s.map.hAllocation = s.info.hAllocation;
    s.map.SizeInPages = size / 4096;
    s.map.MinimumAddress = 1ull << 32;
    s.map.MaximumAddress = (1ull << bits) - 1;
    s.map.Protection.Write = 1;
    TRY(D3DKMTMapGpuVirtualAddress(&s.map));
    if (!s.wait(s.map.PagingFenceValue)) return 4;
    printf("Mapped GPU VA=%#llx\n", s.map.VirtualAddress);
    D3DDDI_MAKERESIDENT resident{};
    resident.hPagingQueue = s.paging.hPagingQueue;
    resident.NumAllocations = 1;
    resident.AllocationList = &s.info.hAllocation;
    TRY(D3DKMTMakeResident(&resident));
    if (!s.wait(resident.PagingFenceValue)) return 4;
    D3DKMT_LOCK2 lock{};
    lock.hDevice = s.device.hDevice;
    lock.hAllocation = s.info.hAllocation;
    TRY(D3DKMTLock2(&lock));
    s.locked = true;
    auto words = static_cast<volatile uint32_t *>(lock.pData);
    if (!words) return 5;
    for (unsigned i=0; i<size/4; ++i) words[i] = 0x69000000u + i;
    MemoryBarrier();
    for (unsigned i=0; i<size/4; ++i) if (words[i] != 0x69000000u + i) return 5;
    puts("CPU 64 KiB write/read PASS");
    if (submit) {
        s.fence.hDevice = s.device.hDevice;
        s.fence.Info.Type = D3DDDI_MONITORED_FENCE;
        TRY(D3DKMTCreateSynchronizationObject2(&s.fence));
        auto counter = static_cast<volatile UINT64 *>(s.fence.Info.MonitoredFence.FenceValueCPUVirtualAddress);
        if (!counter || *counter != 0) return 6;
        const UINT64 va = s.map.VirtualAddress;
        if (va < s.map.MinimumAddress || va > s.map.MaximumAddress - (size-1)) return 6;
        // A6xx CP_MEM_WRITE, three payload words, odd parity (freedreno_pm4.h).
        // Write a marker into the second page of this allocation only.
        constexpr uint32_t marker = 0x69004499;
        words[1024] = 0;
        words[0] = 0x703d8003;
        words[1] = uint32_t(va + 4096);
        words[2] = uint32_t((va + 4096) >> 32);
        words[3] = marker;
        if (host) {
            // Keep the command stream in a normal allocation even if the
            // submitted system pointer turns out not to alias GPU memory.
            s.host = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (!s.host) return 8;
            s.host_info.pSystemMem = s.host;
            D3DKMT_CREATEALLOCATION create{};
            create.hDevice = s.device.hDevice;
            create.NumAllocations = 1;
            create.pAllocationInfo2 = &s.host_info;
            D3DKMT_CREATESTANDARDALLOCATION heap{};
            if (standard) {
                create.Flags.StandardAllocation = 1;
                heap.Type = D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP;
                heap.ExistingHeapData.Size = size;
                create.pStandardAllocation = &heap;
            } else {
                data[15] = 1u << 7; // cached
                s.host_info.pPrivateDriverData = data;
                s.host_info.PrivateDriverDataSize = sizeof(data);
            }
            // Test the explicit flag separately: the SDK marks it kernel-only.
            create.Flags.ExistingSysMem = existing;
            printf("pSystemMem=%p standard=%d existing=%d\n", s.host, standard, existing);
            TRY(D3DKMTCreateAllocation2(&create));
            s.host_map.hPagingQueue = s.paging.hPagingQueue;
            s.host_map.hAllocation = s.host_info.hAllocation;
            s.host_map.SizeInPages = size / 4096;
            s.host_map.MinimumAddress = s.map.MinimumAddress;
            s.host_map.MaximumAddress = s.map.MaximumAddress;
            s.host_map.Protection.Write = 1;
            TRY(D3DKMTMapGpuVirtualAddress(&s.host_map));
            if (!s.wait(s.host_map.PagingFenceValue)) return 4;
            resident.AllocationList = &s.host_info.hAllocation;
            TRY(D3DKMTMakeResident(&resident));
            if (!s.wait(resident.PagingFenceValue)) return 4;
            static_cast<volatile uint32_t *>(s.host)[0] = 0x12346900;
            const UINT64 ptr = s.host_map.VirtualAddress;
            // CP_MEM_TO_MEM control and host read into normal GPU memory.
            auto copy = [&](unsigned i, UINT64 dst, UINT64 src) {
                words[i] = 0x70738005;
                words[i+1] = 0;
                words[i+2] = uint32_t(dst);
                words[i+3] = uint32_t(dst >> 32);
                words[i+4] = uint32_t(src);
                words[i+5] = uint32_t(src >> 32);
            };
            words[2048] = 0x59486900;
            copy(4, va + 12288, va + 8192);
            copy(10, va + 16384, ptr);
            // CP_MEM_WRITE directly into the final host page.
            words[16] = 0x703d8003;
            words[17] = uint32_t(ptr + size - 4);
            words[18] = uint32_t((ptr + size - 4) >> 32);
            words[19] = 0x98766900;
        }
        alignas(8) uint32_t packet[56]{};
        packet[0] = 0xccaabbee;
        packet[2] = sizeof(packet);
        packet[4] = 3;
        packet[13] = 0xfadcab01;
        packet[14] = 52;
        packet[17] = 1;
        packet[26] = 0xfadcab02;
        packet[27] = 112;
        packet[28] = 0xcccc0001;
        packet[29] = 104;
        packet[38] = 1;
        packet[49] = host ? 20 : 4;
        packet[50] = uint32_t(va);
        packet[51] = uint32_t(va >> 32);
        packet[54] = 0xfadcab00;
        packet[55] = 8;
        D3DKMT_SUBMITCOMMAND cmd{};
        cmd.Commands = va;
        cmd.CommandLength = packet[49] * 4;
        cmd.BroadcastContextCount = 1;
        cmd.BroadcastContext[0] = s.context.hContext;
        cmd.pPrivateDriverData = packet;
        cmd.PrivateDriverDataSize = sizeof(packet);
        MemoryBarrier();
        TRY(D3DKMTSubmitCommand(&cmd));
        UINT64 one = 1;
        D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 signal{};
        signal.BroadcastContextCount = 1;
        signal.BroadcastContextArray = &s.context.hContext;
        signal.ObjectCount = 1;
        signal.ObjectHandleArray = &s.fence.hSyncObject;
        signal.MonitoredFenceValueArray = &one;
        TRY(D3DKMTSignalSynchronizationObjectFromGpu2(&signal));
        auto start = GetTickCount64();
        while (!*counter && GetTickCount64() - start < 5000) Sleep(1);
        MemoryBarrier();
        printf("GPU fence=%llu marker=%#x\n", *counter, words[1024]);
        if (*counter != 1 || words[1024] != marker) return 7;
        puts("GPU CP_MEM_WRITE PASS");
        if (host) {
            auto result = static_cast<volatile uint32_t *>(s.host)[size / 4 - 1];
            printf("control=%#x host read=%#x host write=%#x\n", words[3072], words[4096], result);
            if (words[3072] != 0x59486900 || words[4096] != 0x12346900 || result != 0x98766900)
                return 9;
            puts("GPU host read/write PASS");
        }
    }
    return s.close() ? 0 : 1;
}

int main(int argc, char **argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    bool existing = argc == 3 && !strcmp(argv[2], "--existing");
    bool standard = (argc == 2 || existing) && !strcmp(argv[1], "--host-standard");
    bool host = standard || ((argc == 2 || existing) && !strcmp(argv[1], "--host"));
    bool submit = host || (argc == 2 && !strcmp(argv[1], "--submit"));
    bool memory = submit || (argc == 2 && !strcmp(argv[1], "--memory"));
    if (!memory && argc != 1) return 2;
    ComPtr<IDXGIFactory1> factory;
    TRY(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    for (UINT i=0;;++i) {
        ComPtr<IDXGIAdapter1> gpu;
        HRESULT hr = factory->EnumAdapters1(i, &gpu);
        if (hr == DXGI_ERROR_NOT_FOUND) return 2;
        TRY(hr);
        DXGI_ADAPTER_DESC1 desc{};
        TRY(gpu->GetDesc1(&desc));
        printf("%ls vendor=%#x device=%#x\n", desc.Description, desc.VendorId, desc.DeviceId);
        if ((desc.VendorId == 0x5143 || desc.VendorId == 0x4d4f4351) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            return run(gpu.Get(), desc.AdapterLuid, memory, submit, host, standard, existing);
    }
}

