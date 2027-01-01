// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A d3d11.dll for the folder of one game (tools/ci/device_loss.py builds it and puts it there): the
// game's devices are the system's own, and from a frame on one of them answers as a device that
// Windows removed: that it is removed, and that it makes nothing any more. No driver
// restarts and no other program notices. (ID3D12Device5::RemoveDevice removes one for real, but the
// Direct3D 11 on 12 layer it needs crashes by itself on the software renderer of a runner.)
//
//   JASPER_LOSE_DEVICE_AT=<n>     a device goes at its nth frame (none: no device goes)
//   JASPER_LOSE_DEVICE_TIMES=<n>  how many devices in a row go (1); the next stays
//   JASPER_NO_DEVICE_MS=<ms>      no device can be made for that long after a loss, as while a
//                                 driver is being installed (0)

// the interfaces as C sees them: their calls are replaced in the tables of the system's objects
#define CINTERFACE
#define COBJMACROS
// d3d11.h's C++ helper structs call the interfaces as C++ sees them
#define D3D11_NO_HELPERS
#include <windows.h>
#include <d3d11.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

// the device that goes at a frame, its context, and the device that is gone. The game's shader
// threads call the device too; the rest is used by its render thread alone
ID3D11Device* device = nullptr;
ID3D11DeviceContext* context = nullptr;
std::atomic<ID3D11Device*> goneDevice{nullptr};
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

// Objects of one kind share a table: every replaced call looks whose it is
template <typename Proc>
void replace(Proc& entry, Proc& original, Proc replacement) {
    if (entry == replacement) return;
    original = entry;
    DWORD protection = 0;
    VirtualProtect(&entry, sizeof(entry), PAGE_READWRITE, &protection);
    entry = replacement;
    VirtualProtect(&entry, sizeof(entry), protection, &protection);
}

// A call of the device that fails once it is gone
template <auto Entry, typename... Args>
struct Refused {
    static inline HRESULT (STDMETHODCALLTYPE* original)(ID3D11Device*, Args...) = nullptr;
    static HRESULT STDMETHODCALLTYPE call(ID3D11Device* self, Args... args) {
        return self == goneDevice.load() ? DXGI_ERROR_DEVICE_REMOVED : original(self, args...);
    }
};

template <auto Entry, typename... Args>
void refuseWhenGone(ID3D11DeviceVtbl& table, HRESULT (STDMETHODCALLTYPE* ID3D11DeviceVtbl::*)(ID3D11Device*, Args...)) {
    replace(table.*Entry, Refused<Entry, Args...>::original, &Refused<Entry, Args...>::call);
}

template <auto... Entries>
void refuseAllWhenGone(ID3D11DeviceVtbl& table) {
    (refuseWhenGone<Entries>(table, Entries), ...);
}

using FlushProc = void (STDMETHODCALLTYPE*)(ID3D11DeviceContext*);
FlushProc systemFlush = nullptr;

void countFrame() {
    if (++framesDrawn != numberFrom("JASPER_LOSE_DEVICE_AT", 0)) return;
    goneDevice = device;
    say("removed", ID3D11Device_GetDeviceRemovedReason(device));
    device = nullptr;
    context = nullptr;
    lostAt = GetTickCount64();
    devicesLost++;
}

void STDMETHODCALLTYPE countedFlush(ID3D11DeviceContext* self) {
    systemFlush(self);
    if (context && self == context) countFrame();
}

// the study's game in a window (JASPER_IN_WINDOW): it presents and asks this after every frame
HRESULT (STDMETHODCALLTYPE* reasonBefore)(ID3D11Device*) = nullptr;
HRESULT STDMETHODCALLTYPE countedReason(ID3D11Device* self) {
    if (device && self == device) countFrame();
    return reasonBefore(self);
}

void makeRemovable(ID3D11Device* made, ID3D11DeviceContext* immediate) {
    using Device = ID3D11DeviceVtbl;
    refuseAllWhenGone<&Device::GetDeviceRemovedReason, &Device::CreateBuffer, &Device::CreateTexture1D, &Device::CreateTexture2D,
                      &Device::CreateTexture3D, &Device::CreateShaderResourceView, &Device::CreateUnorderedAccessView,
                      &Device::CreateRenderTargetView, &Device::CreateDepthStencilView, &Device::CreateInputLayout,
                      &Device::CreateVertexShader, &Device::CreatePixelShader, &Device::CreateComputeShader, &Device::CreateBlendState,
                      &Device::CreateDepthStencilState, &Device::CreateRasterizerState, &Device::CreateSamplerState,
                      &Device::CreateQuery>(*made->lpVtbl);
    replace(immediate->lpVtbl->Flush, systemFlush, &countedFlush);
    if (numberFrom("JASPER_IN_WINDOW", 0)) replace(made->lpVtbl->GetDeviceRemovedReason, reasonBefore, &countedReason);
    device = made;
    context = immediate;
    framesDrawn = 0;
}

bool noDeviceYet() {
    return devicesLost > 0 && GetTickCount64() - lostAt < static_cast<ULONGLONG>(numberFrom("JASPER_NO_DEVICE_MS", 0));
}

}

// (exported by RemovableDevice.def: d3d11.h declares both)
extern "C" HRESULT WINAPI D3D11CreateDevice(IDXGIAdapter* adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
                                            const D3D_FEATURE_LEVEL* levels, UINT levelCount, UINT version, ID3D11Device** made,
                                            D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** immediate) {
    if (noDeviceYet()) return DXGI_ERROR_UNSUPPORTED;
    // The game has released the device that is gone: the new one can get its address, and the system
    // uses it before it hands it over
    if (!numberFrom("JASPER_LATE_RESET", 0)) goneDevice = nullptr;
    const HRESULT result = systemProcedure<PFN_D3D11_CREATE_DEVICE>(L"d3d11.dll", "D3D11CreateDevice")(
        adapter, type, software, flags, levels, levelCount, version, made, level, immediate);
    if (!std::getenv("JASPER_LOSE_DEVICE_AT")) return result;
    if (SUCCEEDED(result)) goneDevice = nullptr;
    say(SUCCEEDED(result) ? "made" : "not made", result);
    if (FAILED(result)) return result;
    if (devicesLost < numberFrom("JASPER_LOSE_DEVICE_TIMES", 1)) makeRemovable(*made, *immediate);
    return result;
}

// The game runs --headless, which draws offscreen where no swapchain can be made: said here on
// every machine, so the test takes the same way everywhere
extern "C" HRESULT WINAPI D3D11CreateDeviceAndSwapChain(IDXGIAdapter* adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
                                                        const D3D_FEATURE_LEVEL* levels, UINT levelCount, UINT version,
                                                        const DXGI_SWAP_CHAIN_DESC* description, IDXGISwapChain** swapChain,
                                                        ID3D11Device** made, D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** immediate) {
    if (noDeviceYet()) return DXGI_ERROR_UNSUPPORTED;
    if (!numberFrom("JASPER_IN_WINDOW", 0)) return DXGI_ERROR_NOT_CURRENTLY_AVAILABLE;
    goneDevice = nullptr;
    const HRESULT result = systemProcedure<PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN>(L"d3d11.dll", "D3D11CreateDeviceAndSwapChain")(
        adapter, type, software, flags, levels, levelCount, version, description, swapChain, made, level, immediate);
    say(SUCCEEDED(result) ? "made with a swapchain" : "not made with a swapchain", result);
    if (SUCCEEDED(result)) makeRemovable(*made, *immediate);
    return result;
}
