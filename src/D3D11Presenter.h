#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include <string>

/**
 * Owns the Direct3D 11 device, the DXGI flip-model swap chain of the rendering window and its render target view.
 *
 * libprojectM renders into whatever render target and viewport is bound when projectm_d3d11_render_frame() is
 * called, so per frame the application only has to call BeginFrame(), render, and Present().
 */
class D3D11Presenter
{
public:
    D3D11Presenter() = default;
    ~D3D11Presenter();

    D3D11Presenter(const D3D11Presenter&) = delete;
    D3D11Presenter& operator=(const D3D11Presenter&) = delete;

    /**
     * Creates device, immediate context and swap chain for the given window.
     * @param hwnd The native window handle.
     * @param width Initial back buffer width in pixels.
     * @param height Initial back buffer height in pixels.
     * @param enableDebugLayer Create the device with the Direct3D 11 debug layer (needs the "Graphics Tools"
     *        optional Windows feature; silently skipped if unavailable). With it, libprojectM can report *why* a
     *        Direct3D call failed. Debug builds always request it.
     * @param errorMessage Receives a description if creation fails.
     */
    bool Create(HWND hwnd, int width, int height, bool enableDebugLayer, std::string& errorMessage);

    void Destroy();

    /** Resizes the back buffers. No-op if the size is unchanged or zero. */
    bool Resize(int width, int height);

    /** Binds the back buffer + full viewport and clears it. */
    void BeginFrame(float r = 0.0f, float g = 0.0f, float b = 0.0f, float a = 1.0f);

    /** Presents the back buffer. With vsync off, uses tearing if the system supports it. */
    void Present(bool vsync);

    ID3D11Device* Device() const { return _device.Get(); }
    ID3D11DeviceContext* Context() const { return _context.Get(); }
    int Width() const { return _width; }
    int Height() const { return _height; }
    const std::string& AdapterDescription() const { return _adapterDescription; }
    D3D_FEATURE_LEVEL FeatureLevel() const { return _featureLevel; }
    bool DebugLayerActive() const { return _debugLayerActive; }

private:
    bool CreateRenderTargetView();

    Microsoft::WRL::ComPtr<ID3D11Device> _device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> _context;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> _swapChain;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> _renderTargetView;

    int _width{0};
    int _height{0};
    bool _tearingSupported{false};
    bool _debugLayerActive{false};
    std::string _adapterDescription;
    D3D_FEATURE_LEVEL _featureLevel{D3D_FEATURE_LEVEL_10_0};
};
