#include "PostProcess.h"

HRESULT HdrPass::InitHdr(Graphics& gfx, UINT w, UINT h)
{
    width = w;
    height = h;
    
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = 0;
    
    HRESULT hr = gfx.device->CreateTexture2D(&desc, nullptr, tex.GetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    hr = gfx.device->CreateRenderTargetView(tex.Get(), nullptr, rtv.GetAddressOf());
    if (FAILED(hr)) 
        return hr;

    hr = gfx.device->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf());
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
