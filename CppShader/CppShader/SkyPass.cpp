// SkyPass.cpp
#include "SkyPass.h"

HRESULT SkyPass::InitSky(Graphics& gfx)
{
    HRESULT hr = CreateShaderSet(gfx.device.Get(), L"skybox.hlsl", sky);
    if (FAILED(hr)) return hr;

    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable    = TRUE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
    hr = gfx.device->CreateDepthStencilState(&ds, skyDSS.GetAddressOf());
    if (FAILED(hr)) 
        return hr;

    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode        = D3D11_FILL_SOLID;
    rs.CullMode        = D3D11_CULL_FRONT;
    rs.DepthClipEnable = TRUE;
    hr = gfx.device->CreateRasterizerState(&rs, skyRS.GetAddressOf());
    
    if (FAILED(hr)) 
        return hr;
    
    return S_OK;
}