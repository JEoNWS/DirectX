#include "ShadowPass.h"

HRESULT ShadowPass::InitShadow(Graphics& gfx)
{
    shadowMapSize = 2048;   // 새 변수: 그림자 맵 해상도. 패스 1 뷰포트에도 다시 씀
    
    depth.width = shadowMapSize;
    depth.height = shadowMapSize;

    D3D11_TEXTURE2D_DESC sd{};
    sd.Width = shadowMapSize;
    sd.Height = shadowMapSize;
    sd.MipLevels = 1;
    sd.ArraySize = 1;
    sd.Format = DXGI_FORMAT_R32_TYPELESS;
    sd.SampleDesc.Count = 1;
    sd.Usage = D3D11_USAGE_DEFAULT;
    sd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = gfx.device->CreateTexture2D(&sd, nullptr, depth.tex.GetAddressOf());
    if (FAILED(hr)) return hr;
    
    D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
    dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    dsvDesc.Texture2D.MipSlice = 0;
    
    hr = gfx.device->CreateDepthStencilView(depth.tex.Get(), &dsvDesc, depth.dsv.GetAddressOf());
    if (FAILED(hr)) return hr;
    
    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = sd.MipLevels;
    srvDesc.Texture2D.MostDetailedMip = 0;
    
    hr = gfx.device->CreateShaderResourceView(depth.tex.Get(), &srvDesc, depth.srv.GetAddressOf());
    if (FAILED(hr)) return hr;

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode              = D3D11_FILL_SOLID;
    rsDesc.CullMode              = D3D11_CULL_BACK;
    rsDesc.FrontCounterClockwise = FALSE;
    rsDesc.DepthClipEnable       = TRUE;
    rsDesc.DepthBias             = 0;
    rsDesc.SlopeScaledDepthBias = 1.0f;
    rsDesc.DepthBiasClamp        = 0.0f;
    
    hr = gfx.device->CreateRasterizerState(&rsDesc, shadowRS.GetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.BorderColor[0] = 1.0f;
    sampDesc.BorderColor[1] = 1.0f;
    sampDesc.BorderColor[2] = 1.0f;
    sampDesc.BorderColor[3] = 1.0f;
    sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
    
    hr = gfx.device->CreateSamplerState(&sampDesc, cmpSampler.GetAddressOf());
    if (FAILED(hr))
        return hr;
    gfx.context->PSSetSamplers(2, 1, cmpSampler.GetAddressOf());   // s2 = 그림자 비교용
    
    ShaderSet shadow;
    hr = CreateShaderSet(gfx.device.Get(), L"shadow.hlsl", shadow);
    if (FAILED(hr)) 
        return hr;
    shadowShaders = shadow;
    
    return S_OK;
}