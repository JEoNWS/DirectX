#include "PostProcess.h"

HRESULT CreateRenderTexture(Graphics& gfx, UINT w, UINT h, DXGI_FORMAT fmt, RenderTexture& out)
{
    out.width = w;
    out.height = h;
    
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = fmt;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = 0;
    
    HRESULT hr = gfx.device->CreateTexture2D(&desc, nullptr, out.tex.ReleaseAndGetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    hr = gfx.device->CreateRenderTargetView(out.tex.Get(), nullptr, out.rtv.ReleaseAndGetAddressOf());
    if (FAILED(hr)) 
        return hr;

    hr = gfx.device->CreateShaderResourceView(out.tex.Get(), nullptr, out.srv.ReleaseAndGetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    return S_OK;
}

HRESULT HdrPass::InitHdr(Graphics& gfx)
{
    HRESULT hr = CreateShaderSet(gfx.device.Get(), L"tonemap.hlsl", tonemap, nullptr);
    if (FAILED(hr)) 
        return hr;
    
    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(CBPost);
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = gfx.device->CreateBuffer(&cbDesc, nullptr, cbPost.GetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    return S_OK;   
}

HRESULT HdrPass::OnResize(Graphics& gfx, UINT w, UINT h)
{
    rt.width = w;
    rt.height = h;
    
    HRESULT hr = CreateRenderTexture(gfx, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, rt);
    if (FAILED(hr)) 
        return hr;
    
    return S_OK;
}

HRESULT BloomPass::InitBloom(Graphics& gfx)
{
    HRESULT hr = CreateShaderSet(gfx.device.Get(), L"bright.hlsl", bright, nullptr);
    if (FAILED(hr))
        return hr;
    
    hr = CreateShaderSet(gfx.device.Get(), L"blur.hlsl", blur, nullptr);
    if (FAILED(hr))
        return hr;
    
    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(CBBlur);
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = gfx.device->CreateBuffer(&cbDesc, nullptr, cbBlur.GetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    return S_OK;   
}

HRESULT BloomPass::OnResize(Graphics& gfx, UINT w, UINT h)
{
    UINT hw = w / 2, hh = h / 2;
    HRESULT hr = CreateRenderTexture(gfx, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT, a);
    if (FAILED(hr)) 
        return hr;
    
    hr = CreateRenderTexture(gfx, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT, b);
    if (FAILED(hr)) 
        return hr;
    
    return S_OK;
}

HRESULT FxaaPass::InitFxaa(Graphics& gfx)
{
    HRESULT hr = CreateShaderSet(gfx.device.Get(), L"fxaa.hlsl", fxaa, nullptr);
    if (FAILED(hr)) 
        return hr;
    
    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(CBFxaa);
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = gfx.device->CreateBuffer(&cbDesc, nullptr, cbFxaa.GetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    return S_OK;
}

HRESULT FxaaPass::OnResize(Graphics& gfx, UINT w, UINT h)
{
    HRESULT hr = CreateRenderTexture(gfx, w, h, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, ldr);
    if (FAILED(hr)) 
        return hr;
    
    data.rcpFrame.x = 1.0f / w;
    data.rcpFrame.y = 1.0f / h;
    
    return S_OK;
}

HRESULT MsaaPass::InitMsaa(Graphics& gfx)
{
    UINT quality = 0;
    HRESULT hr = gfx.device->CheckMultisampleQualityLevels(DXGI_FORMAT_R16G16B16A16_FLOAT, sampleCount, &quality);
    if (FAILED(hr) || quality == 0)
        return E_FAIL;   // 이 포맷으로 4x 불가
    hr = gfx.device->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT, sampleCount, &quality);
    if (FAILED(hr) || quality == 0)
        return E_FAIL;
    
    return S_OK;  
}

HRESULT MsaaPass::OnResize(Graphics& gfx, UINT w, UINT h)
{
    color.width = w;
    color.height = h;
    depth.width = w;
    depth.height = h;
    
    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width = w;
    texDesc.Height = h;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    texDesc.SampleDesc.Count = sampleCount;
    texDesc.SampleDesc.Quality = 0;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
    texDesc.CPUAccessFlags = 0;
    
    HRESULT hr = gfx.device->CreateTexture2D(&texDesc, nullptr, color.tex.ReleaseAndGetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    hr = gfx.device->CreateRenderTargetView(color.tex.Get(), nullptr, color.rtv.ReleaseAndGetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    D3D11_TEXTURE2D_DESC depthDesc {};
    depthDesc.Width = w;
    depthDesc.Height = h;
    depthDesc.MipLevels = 1;
    depthDesc.ArraySize = 1;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = sampleCount;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    
    hr = gfx.device->CreateTexture2D(&depthDesc, nullptr, depth.tex.ReleaseAndGetAddressOf());
    if (FAILED(hr))
        return hr;
    
    hr = gfx.device->CreateDepthStencilView(depth.tex.Get(), nullptr, depth.dsv.ReleaseAndGetAddressOf());
    if (FAILED(hr))
        return hr;
    
    return S_OK;
}
