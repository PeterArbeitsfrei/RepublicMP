// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <d3d11.h>
#include <wrl/client.h>
#include <utility>

struct DX11OverlayTarget {
    HWND window = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> view;
};

// Present can run before the window or back buffer is ready. Publish the
// whole target together and release every reference on a failed attempt.
template<class SwapChain>
HRESULT DX11_OpenTarget(SwapChain* chain, DX11OverlayTarget& out, const char*& step)
{
    DX11OverlayTarget target;
    DXGI_SWAP_CHAIN_DESC desc = {};
    step = "GetDesc";
    HRESULT hr = chain->GetDesc(&desc);
    if (FAILED(hr)) return hr;
    if (!desc.OutputWindow) return E_HANDLE;
    target.window = desc.OutputWindow;

    step = "GetDevice";
    hr = chain->GetDevice(IID_PPV_ARGS(target.device.GetAddressOf()));
    if (FAILED(hr)) return hr;
    if (!target.device) return E_POINTER;

    step = "GetBuffer";
    Microsoft::WRL::ComPtr<ID3D11Texture2D> buffer;
    hr = chain->GetBuffer(0, IID_PPV_ARGS(buffer.GetAddressOf()));
    if (FAILED(hr)) return hr;
    if (!buffer) return E_POINTER;

    step = "CreateRenderTargetView";
    hr = target.device->CreateRenderTargetView(buffer.Get(), nullptr, target.view.GetAddressOf());
    if (FAILED(hr)) return hr;
    if (!target.view) return E_POINTER;

    step = "GetImmediateContext";
    target.device->GetImmediateContext(target.context.GetAddressOf());
    if (!target.context) return E_POINTER;
    out = std::move(target);
    return S_OK;
}
