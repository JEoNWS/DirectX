#include "Material.h"
#include "stb_image.h"   // STB_IMAGE_IMPLEMENTATION은 main.cpp에만 둔다

HRESULT Material::InitMaterial(Graphics& gfx, const char* albedoPath, const char* normalPath)
{
    HRESULT hr = LoadTexture(gfx, albedoPath, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, albedoTex, albedoSRV);
    if (FAILED(hr))
        return hr;

    hr = LoadTexture(gfx, normalPath, DXGI_FORMAT_R8G8B8A8_UNORM, normalTex, normalSRV);   // ← _SRGB 아님
    if (FAILED(hr))
        return hr;

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;   // 가장 가까운 텍셀 그대로 (보간 없음)
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampDesc.MaxLOD   = D3D11_FLOAT32_MAX;

    hr = gfx.device->CreateSamplerState(&sampDesc, sampler.GetAddressOf());
    if (FAILED(hr))
        return hr;

    return S_OK;
}

void Material::Bind(ID3D11DeviceContext* ctx)
{
    ctx->PSSetShaderResources(0, 1, albedoSRV.GetAddressOf());   // t0
    ctx->PSSetShaderResources(1, 1, normalSRV.GetAddressOf());   // t1
    ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());            // s0
}

HRESULT Material::LoadTexture(Graphics& gfx, const char* path, DXGI_FORMAT format,
                              ComPtr<ID3D11Texture2D>& tex, ComPtr<ID3D11ShaderResourceView>& srv)
{
    int w = 0, h = 0, channels = 0;                                 // 이미지 크기와 원래 채널 수를 받을 자리
    unsigned char* data = stbi_load(path, &w, &h, &channels, 4);    // 디코딩된 픽셀의 CPU 메모리 주소
    if (data == nullptr)
    {
        OutputDebugStringA(stbi_failure_reason());
        return E_FAIL;
    }

    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width            = w;
    texDesc.Height           = h;
    texDesc.MipLevels        = 1;
    texDesc.ArraySize        = 1;
    texDesc.Format           = format;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage            = D3D11_USAGE_IMMUTABLE;
    texDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA texData{};
    texData.pSysMem     = data;
    texData.SysMemPitch = w * 4;     // 한 줄의 바이트 수 (RGBA 4바이트 × 가로 픽셀)

    HRESULT hr = gfx.device->CreateTexture2D(&texDesc, &texData, tex.GetAddressOf());
    stbi_image_free(data);           // 성공/실패와 상관없이 해제 (GPU로 복사가 끝났거나, 실패해서 필요 없음)
    if (FAILED(hr))
        return hr;

    hr = gfx.device->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf());
    if (FAILED(hr))
        return hr;

    return S_OK;
}
