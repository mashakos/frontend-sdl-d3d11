#include "D3D11Presenter.h"

#include <algorithm>
#include <sstream>

using Microsoft::WRL::ComPtr;

namespace {

std::string HResultMessage(const char* what, HRESULT hr)
{
    std::ostringstream message;
    message << what << " failed (HRESULT 0x" << std::hex << static_cast<unsigned long>(hr) << ")";
    return message.str();
}

std::string Narrow(const wchar_t* text)
{
    std::string result;
    for (; *text; ++text)
    {
        result.push_back(*text < 128 ? static_cast<char>(*text) : '?');
    }
    return result;
}

} // namespace

D3D11Presenter::~D3D11Presenter()
{
    Destroy();
}

bool D3D11Presenter::Create(HWND hwnd, int width, int height, bool enableDebugLayer, std::string& errorMessage)
{
    Destroy();

    _width = std::max(width, 1);
    _height = std::max(height, 1);

    // Feature level 10_0 is the minimum libprojectM's SM4.0 shaders need.
    static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifndef NDEBUG
    enableDebugLayer = true;
#endif
    if (enableDebugLayer)
    {
        flags |= D3D11_CREATE_DEVICE_DEBUG;
    }

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
                                   D3D11_SDK_VERSION, &_device, &_featureLevel, &_context);
    if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG))
    {
        // The debug layer (Graphics Tools) is optional.
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
                               D3D11_SDK_VERSION, &_device, &_featureLevel, &_context);
    }
    _debugLayerActive = SUCCEEDED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG);
    if (FAILED(hr))
    {
        // Old driver without 11.1: retry without the 11_1 level in the list.
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels + 1, ARRAYSIZE(levels) - 1,
                               D3D11_SDK_VERSION, &_device, &_featureLevel, &_context);
    }
    if (FAILED(hr))
    {
        errorMessage = HResultMessage("D3D11CreateDevice", hr);
        return false;
    }

    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(hr = _device.As(&dxgiDevice)) || FAILED(hr = dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(hr = adapter->GetParent(IID_PPV_ARGS(&factory))))
    {
        errorMessage = HResultMessage("Querying the DXGI factory", hr);
        Destroy();
        return false;
    }

    DXGI_ADAPTER_DESC adapterDesc{};
    if (SUCCEEDED(adapter->GetDesc(&adapterDesc)))
    {
        _adapterDescription = Narrow(adapterDesc.Description);
    }

    ComPtr<IDXGIFactory5> factory5;
    BOOL tearing = FALSE;
    if (SUCCEEDED(factory.As(&factory5)) &&
        SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))))
    {
        _tearingSupported = tearing != FALSE;
    }

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>(_width);
    desc.Height = static_cast<UINT>(_height);
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = _tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

    hr = factory->CreateSwapChainForHwnd(_device.Get(), hwnd, &desc, nullptr, nullptr, &_swapChain);
    if (FAILED(hr))
    {
        errorMessage = HResultMessage("CreateSwapChainForHwnd", hr);
        Destroy();
        return false;
    }

    // We handle fullscreen ourselves through SDL (borderless desktop fullscreen), so disable DXGI's Alt+Enter.
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);

    if (!CreateRenderTargetView())
    {
        errorMessage = "Could not create the back buffer render target view";
        Destroy();
        return false;
    }

    return true;
}

void D3D11Presenter::Destroy()
{
    if (_context)
    {
        _context->ClearState();
        _context->Flush();
    }
    _renderTargetView.Reset();
    _swapChain.Reset();
    _context.Reset();
    _device.Reset();
}

bool D3D11Presenter::CreateRenderTargetView()
{
    ComPtr<ID3D11Texture2D> backBuffer;
    if (FAILED(_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))))
    {
        return false;
    }
    return SUCCEEDED(_device->CreateRenderTargetView(backBuffer.Get(), nullptr, &_renderTargetView));
}

bool D3D11Presenter::Resize(int width, int height)
{
    if (!_swapChain || width <= 0 || height <= 0 || (width == _width && height == _height))
    {
        return true;
    }

    // All references to the back buffer must be released before ResizeBuffers.
    _context->OMSetRenderTargets(0, nullptr, nullptr);
    _renderTargetView.Reset();
    _context->Flush();

    const UINT flags = _tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    if (FAILED(_swapChain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, flags)))
    {
        return false;
    }

    _width = width;
    _height = height;
    return CreateRenderTargetView();
}

void D3D11Presenter::BeginFrame(float r, float g, float b, float a)
{
    if (!_renderTargetView)
    {
        return;
    }

    ID3D11RenderTargetView* rtv = _renderTargetView.Get();
    _context->OMSetRenderTargets(1, &rtv, nullptr);

    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(_width);
    viewport.Height = static_cast<float>(_height);
    viewport.MaxDepth = 1.0f;
    _context->RSSetViewports(1, &viewport);

    const float color[4] = {r, g, b, a};
    _context->ClearRenderTargetView(rtv, color);
}

void D3D11Presenter::Present(bool vsync)
{
    if (!_swapChain)
    {
        return;
    }
    const UINT flags = (!vsync && _tearingSupported) ? DXGI_PRESENT_ALLOW_TEARING : 0;
    _swapChain->Present(vsync ? 1 : 0, flags);
}
