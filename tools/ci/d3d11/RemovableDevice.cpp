// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A d3d11.dll for the folder of one game (tools/ci/device_loss.py builds it and puts it there): the
// game's first Direct3D 11 devices run on a Direct3D 12 one, which Windows removes for real when
// asked (ID3D12Device5::RemoveDevice), in this process alone. No driver restarts and no other
// program notices, but the game sees what a driver restart shows it.
//
//   JASPER_LOSE_DEVICE_AT=<n>     a device goes at its nth frame (none: no device is removable)
//   JASPER_LOSE_DEVICE_TIMES=<n>  how many devices in a row go (1); the next is the system's own
//   JASPER_NO_DEVICE_MS=<ms>      no device can be made for that long after a loss, as while a
//                                 driver is being installed (0)

// the interfaces as C sees them: a frame is counted in a hooked ID3D11DeviceContext::Flush
#define CINTERFACE
#define COBJMACROS
// d3d11.h's C++ helper structs call the interfaces as C++ sees them
#define D3D11_NO_HELPERS
#include <windows.h>
#include <d3d11.h>
#include <d3d11on12.h>
#include <d3d12.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

using FlushProc = void (STDMETHODCALLTYPE*)(ID3D11DeviceContext*);

// all of it is used by the game's render thread alone
FlushProc systemFlush = nullptr;
ID3D11DeviceContext* removableContext = nullptr;
ID3D12Device* removable = nullptr;
ID3D12CommandQueue* removableQueue = nullptr;
int framesDrawn = 0;
int devicesLost = 0;
ULONGLONG lostAt = 0;

int numberFrom(const char* name, int otherwise) {
    const char* value = std::getenv(name);
    return value ? std::atoi(value) : otherwise;
}

template <typename T>
T systemProcedure(const wchar_t* library, const char* name) {
    wchar_t directory[MAX_PATH];
    const UINT length = GetSystemDirectoryW(directory, MAX_PATH);
    const HMODULE module = LoadLibraryW((std::wstring(directory, length) + L"\\" + library).c_str());
    return reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}

void say(const char* what, HRESULT result) {
    std::fprintf(stderr, "[removable device] %s (0x%08lx)\n", what, static_cast<unsigned long>(result));
    std::fflush(stderr);
}

// The software renderer (a runner has no other) goes on with a removed device's last frame while the
// layer already frees what that frame reads: nothing may be left to draw when the device goes
void waitUntilIdle() {
    ID3D12Fence* fence = nullptr;
    if (FAILED(ID3D12Device_CreateFence(removable, 0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, reinterpret_cast<void**>(&fence)))) return;
    // (without an event the call returns when the value is reached)
    if (SUCCEEDED(ID3D12CommandQueue_Signal(removableQueue, fence, 1))) ID3D12Fence_SetEventOnCompletion(fence, 1, nullptr);
    ID3D12Fence_Release(fence);
}

void loseDevice() {
    if (!numberFrom("JASPER_ON12_NO_WAIT", 0)) waitUntilIdle();
    ID3D12Device5* device = nullptr;
    const HRESULT result = ID3D12Device_QueryInterface(removable, IID_ID3D12Device5, reinterpret_cast<void**>(&device));
    if (SUCCEEDED(result)) {
        ID3D12Device5_RemoveDevice(device);
        say("removed", ID3D12Device_GetDeviceRemovedReason(removable));
        ID3D12Device5_Release(device);
        lostAt = GetTickCount64();
        devicesLost++;
    } else {
        say("this Windows cannot remove a device", result);
    }
    ID3D12CommandQueue_Release(removableQueue);
    removableQueue = nullptr;
    ID3D12Device_Release(removable);
    removable = nullptr;
    removableContext = nullptr;
}

void STDMETHODCALLTYPE countedFlush(ID3D11DeviceContext* context) {
    systemFlush(context);
    if (context == removableContext && ++framesDrawn == numberFrom("JASPER_LOSE_DEVICE_AT", 0)) loseDevice();
}

void countFrames(ID3D11DeviceContext* context) {
    removableContext = context;
    framesDrawn = 0;
    FlushProc& flush = context->lpVtbl->Flush;
    if (flush == countedFlush) return;
    systemFlush = flush;
    DWORD protection = 0;
    VirtualProtect(&flush, sizeof(flush), PAGE_READWRITE, &protection);
    flush = countedFlush;
    VirtualProtect(&flush, sizeof(flush), protection, &protection);
}

bool noDeviceYet() {
    return devicesLost > 0 && GetTickCount64() - lostAt < static_cast<ULONGLONG>(numberFrom("JASPER_NO_DEVICE_MS", 0));
}

HRESULT makeRemovable(UINT flags, const D3D_FEATURE_LEVEL* levels, UINT levelCount, ID3D11Device** device,
                      D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** context) {
    HRESULT result = systemProcedure<PFN_D3D12_CREATE_DEVICE>(L"d3d12.dll", "D3D12CreateDevice")(
        nullptr, D3D_FEATURE_LEVEL_11_0, IID_ID3D12Device, reinterpret_cast<void**>(&removable));
    if (FAILED(result)) {
        say("no Direct3D 12 device", result);
        return result;
    }
    ID3D12CommandQueue* queue = nullptr;
    const D3D12_COMMAND_QUEUE_DESC description{};
    result = ID3D12Device_CreateCommandQueue(removable, &description, IID_ID3D12CommandQueue, reinterpret_cast<void**>(&queue));
    if (SUCCEEDED(result)) {
        IUnknown* queues[] = {reinterpret_cast<IUnknown*>(queue)};
        result = systemProcedure<PFN_D3D11ON12_CREATE_DEVICE>(L"d3d11.dll", "D3D11On12CreateDevice")(
            reinterpret_cast<IUnknown*>(removable), flags | static_cast<UINT>(numberFrom("JASPER_ON12_FLAGS", 0)), levels, levelCount, queues, 1, 0, device, context, level);
        if (SUCCEEDED(result)) removableQueue = queue;
        else ID3D12CommandQueue_Release(queue);
    }
    say("made", result);
    if (SUCCEEDED(result) && numberFrom("JASPER_ON12_KEEP", 0)) {
        // the study of device_loss_study.py: the layer's objects are never destroyed
        ID3D11Device_AddRef(*device);
        ID3D11DeviceContext_AddRef(*context);
        ID3D12Device_AddRef(removable);
    }
    if (SUCCEEDED(result)) {
        if (!numberFrom("JASPER_ON12_NO_HOOK", 0)) countFrames(*context);
    } else {
        ID3D12Device_Release(removable);
        removable = nullptr;
    }
    return result;
}

}

// (exported by RemovableDevice.def: d3d11.h declares both)
extern "C" HRESULT WINAPI D3D11CreateDevice(IDXGIAdapter* adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
                                            const D3D_FEATURE_LEVEL* levels, UINT levelCount, UINT version, ID3D11Device** device,
                                            D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** context) {
    if (noDeviceYet()) return DXGI_ERROR_UNSUPPORTED;
    if (std::getenv("JASPER_LOSE_DEVICE_AT") && devicesLost < numberFrom("JASPER_LOSE_DEVICE_TIMES", 1))
        return makeRemovable(flags, levels, levelCount, device, level, context);
    return systemProcedure<PFN_D3D11_CREATE_DEVICE>(L"d3d11.dll", "D3D11CreateDevice")(
        adapter, type, software, flags, levels, levelCount, version, device, level, context);
}

// The game runs --headless, which draws offscreen where no swapchain can be made: said here on
// every machine, so the test takes the same way everywhere
extern "C" HRESULT WINAPI D3D11CreateDeviceAndSwapChain(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                                        const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D11Device**,
                                                        D3D_FEATURE_LEVEL*, ID3D11DeviceContext**) {
    return noDeviceYet() ? DXGI_ERROR_UNSUPPORTED : DXGI_ERROR_NOT_CURRENTLY_AVAILABLE;
}
