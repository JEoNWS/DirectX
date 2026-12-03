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
    
    HRESULT hr = gfx.device->CreateTexture2D(&desc, nullptr, out.tex.GetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    hr = gfx.device->CreateRenderTargetView(out.tex.Get(), nullptr, out.rtv.GetAddressOf());
    if (FAILED(hr)) 
        return hr;

    hr = gfx.device->CreateShaderResourceView(out.tex.Get(), nullptr, out.srv.GetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    return S_OK;
}

HRESULT HdrPass::InitHdr(Graphics& gfx, UINT w, UINT h)
{
    rt.width = w;
    rt.height = h;
    
    HRESULT hr = CreateRenderTexture(gfx, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, rt);
    if (FAILED(hr)) 
        return hr;
    
    hr = CreateShaderSet(gfx.device.Get(), L"tonemap.hlsl", tonemap, nullptr);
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

HRESULT BloomPass::InitBloom(Graphics& gfx, UINT w, UINT h)
{
    UINT hw = w / 2, hh = h / 2;
    HRESULT hr = CreateRenderTexture(gfx, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT, a);
    if (FAILED(hr)) 
        return hr;
    
    hr = CreateRenderTexture(gfx, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT, b);
    if (FAILED(hr)) 
        return hr;

    hr = CreateShaderSet(gfx.device.Get(), L"bright.hlsl", bright, nullptr);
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
