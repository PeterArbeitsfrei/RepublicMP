// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt:
// cl /std:c++20 /EHsc tests\dx11_startup.cpp d3d11.lib && dx11_startup.exe
// A software D3D11 device, no game or window. Only the swap chain is a stub.
#include "../game/dx11_startup.h"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>

using Microsoft::WRL::ComPtr;

struct TestChain
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Texture2D> buffer;
    HWND window = reinterpret_cast<HWND>(1);
    HRESULT descResult = S_OK;

    HRESULT GetDesc(DXGI_SWAP_CHAIN_DESC* desc)
    {
        desc->OutputWindow = window;
        return descResult;
    }

    HRESULT GetDevice(REFIID iid, void** out)
    {
        return device ? device->QueryInterface(iid, out) : E_NOINTERFACE;
    }

    HRESULT GetBuffer(UINT index, REFIID iid, void** out)
    {
        assert(index == 0);
        return buffer ? buffer->QueryInterface(iid, out) : DXGI_ERROR_NOT_FOUND;
    }

    void MakeBuffer(UINT bindFlags)
    {
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = d.Height = 16;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags = bindFlags;
        assert(SUCCEEDED(device->CreateTexture2D(&d, nullptr, buffer.ReleaseAndGetAddressOf())));
    }
};

static ULONG References(IUnknown* object)
{
    if (!object) return 0;
    object->AddRef();
    return object->Release();
}

int main()
{
    TestChain chain;
    const char* step = nullptr;
    DX11OverlayTarget target;
    assert(DX11_OpenTarget(&chain, target, step) == E_NOINTERFACE);
    assert(strcmp(step, "GetDevice") == 0);

    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ComPtr<ID3D11DeviceContext> context;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1,
                                    D3D11_SDK_VERSION, &chain.device, nullptr, &context);
    assert(SUCCEEDED(hr) && chain.device->GetFeatureLevel() == level);

    auto fail = [&](const char* expectedStep) {
        ULONG devices = References(chain.device.Get()), contexts = References(context.Get());
        ULONG textures = References(chain.buffer.Get());
        for (int frame = 0; frame < 3; ++frame) {
            assert(FAILED(DX11_OpenTarget(&chain, target, step)));
            assert(strcmp(step, expectedStep) == 0);
            assert(!target.device && !target.context && !target.view && !target.window);
            assert(References(chain.device.Get()) == devices && References(context.Get()) == contexts);
            assert(References(chain.buffer.Get()) == textures);
        }
    };

    fail("GetBuffer");
    chain.MakeBuffer(D3D11_BIND_SHADER_RESOURCE);
    fail("CreateRenderTargetView"); // valid texture without D3D11_BIND_RENDER_TARGET
    chain.MakeBuffer(D3D11_BIND_RENDER_TARGET);
    chain.descResult = E_FAIL;
    fail("GetDesc"); // failed even though it wrote a window
    chain.descResult = S_OK;
    HWND window = chain.window;
    chain.window = nullptr;
    fail("GetDesc"); // no window yet
    chain.window = window;
    assert(SUCCEEDED(DX11_OpenTarget(&chain, target, step)));
    assert(target.device == chain.device && target.context == context && target.view && target.window == window);
    puts("DX11 overlay startup and retries passed (WARP feature level 11.0)");
}
