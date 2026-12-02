#include "Environment.h"
#include "stb_image.h"   // STB_IMAGE_IMPLEMENTATION은 main.cpp에만 둔다
#include <cmath>

namespace
{
    // HLSL cbuffer CBFace(b0)와 바이트 배치가 같아야 함
    struct CBFace
    {
        XMFLOAT3 forward; float pad0;
        XMFLOAT3 right;   float pad1;
        XMFLOAT3 up;      float pad2;
    };
    static_assert(sizeof(CBFace) == 48, "CBFace는 16의 배수(48)여야 함");

    // 큐브맵 면 순서 +X, -X, +Y, -Y, +Z, -Z (RTV 6개의 인덱스와 같은 순서)
    const CBFace faces[6] =
    {
        { { 1.0f, 0.0f, 0.0f}, 0, { 0.0f, 0.0f,-1.0f}, 0, { 0.0f, 1.0f, 0.0f}, 0 },  // +X
        { {-1.0f, 0.0f, 0.0f}, 0, { 0.0f, 0.0f, 1.0f}, 0, { 0.0f, 1.0f, 0.0f}, 0 },  // -X
        { { 0.0f, 1.0f, 0.0f}, 0, { 1.0f, 0.0f, 0.0f}, 0, { 0.0f, 0.0f,-1.0f}, 0 },  // +Y
        { { 0.0f,-1.0f, 0.0f}, 0, { 1.0f, 0.0f, 0.0f}, 0, { 0.0f, 0.0f, 1.0f}, 0 },  // -Y
        { { 0.0f, 0.0f, 1.0f}, 0, { 1.0f, 0.0f, 0.0f}, 0, { 0.0f, 1.0f, 0.0f}, 0 },  // +Z
        { { 0.0f, 0.0f,-1.0f}, 0, {-1.0f, 0.0f, 0.0f}, 0, { 0.0f, 1.0f, 0.0f}, 0 },  // -Z
    };
}

HRESULT Environment::InitEnvironment(Graphics& gfx)
{
    // 굽는 동안 뷰포트를 바꾸므로 원래 값을 저장해 뒀다가 마지막에 되돌림
    D3D11_VIEWPORT currentViewport{};
    UINT numViewports = 1;
    gfx.context->RSGetViewports(&numViewports, &currentViewport);

    HRESULT hr = LoadCubemap(gfx);
    if (FAILED(hr)) return hr;

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;   // 큐브맵은 부드럽게 보간
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampDesc.MaxLOD   = D3D11_FLOAT32_MAX;

    hr = gfx.device->CreateSamplerState(&sampDesc, linearSampler.GetAddressOf());
    if (FAILED(hr))
        return hr;

    // irradiance와 prefiltered가 같이 쓰는 면 방향 상수 버퍼 (b0)
    ComPtr<ID3D11Buffer> cbFace;
    D3D11_BUFFER_DESC cbFaceDesc{};
    cbFaceDesc.Usage = D3D11_USAGE_DEFAULT;
    cbFaceDesc.ByteWidth = sizeof(CBFace);
    cbFaceDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

    hr = gfx.device->CreateBuffer(&cbFaceDesc, nullptr, cbFace.GetAddressOf());
    if (FAILED(hr))
        return hr;

    hr = BakeIrradiance(gfx, cbFace.Get());
    if (FAILED(hr)) return hr;

    hr = BakePrefiltered(gfx, cbFace.Get());
    if (FAILED(hr)) return hr;

    hr = BakeBrdfLut(gfx);
    if (FAILED(hr)) return hr;

    // 기존 Viewport, RTV로 되돌리기
    gfx.context->OMSetRenderTargets(1, gfx.rtv.GetAddressOf(), gfx.dsv.Get());
    gfx.context->RSSetViewports(1, &currentViewport);

    return S_OK;
}

void Environment::Bind(ID3D11DeviceContext* ctx)
{
    ctx->PSSetSamplers(1, 1, linearSampler.GetAddressOf());      // s1 = IBL용 선형
    ctx->PSSetShaderResources(2, 1, cubeSRV.GetAddressOf());     // t2
    ctx->PSSetShaderResources(3, 1, irrSRV.GetAddressOf());      // t3 = irradiance
    ctx->PSSetShaderResources(4, 1, prefSRV.GetAddressOf());     // t4 = prefiltered
    ctx->PSSetShaderResources(5, 1, brdfSRV.GetAddressOf());     // t5 = BRDF LUT
}

HRESULT Environment::LoadCubemap(Graphics& gfx)
{
    int w = 1280;
    int h = 720;
    const char* faceFiles[6] = { "cube_px.png", "cube_nx.png", "cube_py.png",
                             "cube_ny.png", "cube_pz.png", "cube_nz.png" };   // D3D11 면 순서: +X, -X, +Y, -Y, +Z, -Z

    stbi_uc* facePixels[6] = {};                  // 면별 픽셀 포인터
    int comp = 0;
    for (int i = 0; i < 6; ++i)
    {
        facePixels[i] = stbi_load(faceFiles[i], &w, &h, &comp, 4);
        if (!facePixels[i])
        {
            if (facePixels[i] == nullptr) { OutputDebugStringA(stbi_failure_reason()); return E_FAIL; }
        }
    }

    D3D11_TEXTURE2D_DESC cubeDesc{};
    cubeDesc.Width = w;
    cubeDesc.Height = h;
    cubeDesc.MipLevels = 1;
    cubeDesc.ArraySize = 6;
    cubeDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;           // 색 이미지라 texture.png와 같은 이유로 _SRGB
    cubeDesc.SampleDesc.Count = 1;
    cubeDesc.Usage = D3D11_USAGE_IMMUTABLE;
    cubeDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    cubeDesc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

    D3D11_SUBRESOURCE_DATA cubeInit[6] = {};                     // 면마다 하나씩
    for (int i = 0; i < 6; ++i)
    {
        cubeInit[i].pSysMem = facePixels[i];
        cubeInit[i].SysMemPitch = w * 4;                          // 한 줄의 바이트 수 (RGBA 4바이트 × 가로 픽셀)
    }

    HRESULT hr = gfx.device->CreateTexture2D(&cubeDesc, cubeInit, cubeTex.GetAddressOf());
    if (FAILED(hr))
        return hr;

    for (int i = 0; i < 6; ++i) stbi_image_free(facePixels[i]);  // CreateTexture2D 뒤라 안전

    D3D11_SHADER_RESOURCE_VIEW_DESC cubeSrvDesc{};
    cubeSrvDesc.Format = cubeDesc.Format;
    cubeSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;                            // 6장 배열을 큐브맵으로 읽게 함
    cubeSrvDesc.TextureCube.MostDetailedMip = 0;
    cubeSrvDesc.TextureCube.MipLevels = 1;

    hr = gfx.device->CreateShaderResourceView(cubeTex.Get(), &cubeSrvDesc, cubeSRV.GetAddressOf());
    if (FAILED(hr))
        return hr;

    return S_OK;
}

HRESULT Environment::BakeIrradiance(Graphics& gfx, ID3D11Buffer* cbFace)
{
    int irrW = 32;
    int irrH = 32;
    D3D11_TEXTURE2D_DESC irrDesc{};
    irrDesc.Width = irrW;
    irrDesc.Height = irrH;
    irrDesc.MipLevels = 1;
    irrDesc.ArraySize = 6;
    irrDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;           // 색 이미지라 texture.png와 같은 이유로 _SRGB
    irrDesc.SampleDesc.Count = 1;
    irrDesc.Usage = D3D11_USAGE_DEFAULT;
    irrDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    irrDesc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

    HRESULT hr = gfx.device->CreateTexture2D(&irrDesc, nullptr, irrTex.GetAddressOf());
    if (FAILED(hr)) return hr;

    D3D11_RENDER_TARGET_VIEW_DESC irrRtvDesc{};
    irrRtvDesc.Format = irrDesc.Format;
    irrRtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
    irrRtvDesc.Texture2DArray.MipSlice = 0;
    irrRtvDesc.Texture2DArray.ArraySize = 1;          // 면 1장씩

    ComPtr<ID3D11RenderTargetView> irrRTV[6];
    for (int i = 0; i < 6; ++i)
    {
        irrRtvDesc.Texture2DArray.FirstArraySlice = i;  // i번 면
        hr = gfx.device->CreateRenderTargetView(irrTex.Get(), &irrRtvDesc, irrRTV[i].GetAddressOf());
        if (FAILED(hr)) return hr;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC irrSrvDesc{};
    irrSrvDesc.Format = irrDesc.Format;
    irrSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
    irrSrvDesc.TextureCube.MostDetailedMip = 0;
    irrSrvDesc.TextureCube.MipLevels = 1;

    hr = gfx.device->CreateShaderResourceView(irrTex.Get(), &irrSrvDesc, irrSRV.GetAddressOf());
    if (FAILED(hr))
        return hr;

    ShaderSet irr;
    hr = CreateShaderSet(gfx.device.Get(), L"irr.hlsl", irr);
    if (FAILED(hr)) return hr;

    D3D11_VIEWPORT viewport{};
    viewport.Width = (float)irrW;
    viewport.Height = (float)irrH;
    viewport.MaxDepth = 1.0f;
    gfx.context->RSSetViewports(1, &viewport);

    gfx.context->IASetInputLayout(nullptr);
    gfx.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gfx.context->VSSetShader(irr.vs.Get(), nullptr, 0);
    gfx.context->PSSetShader(irr.ps.Get(), nullptr, 0);
    gfx.context->PSSetConstantBuffers(0, 1, &cbFace);                    // b0
    gfx.context->PSSetShaderResources(0, 1, cubeSRV.GetAddressOf());    // t0 = 원본 환경
    gfx.context->PSSetSamplers(0, 1, linearSampler.GetAddressOf());      // s0

    for (int i = 0; i < 6; ++i)
    {
        gfx.context->UpdateSubresource(cbFace, 0, nullptr, &faces[i], 0, 0);
        gfx.context->OMSetRenderTargets(1, irrRTV[i].GetAddressOf(), nullptr);
        gfx.context->Draw(3, 0);
    }

    return S_OK;
}

HRESULT Environment::BakePrefiltered(Graphics& gfx, ID3D11Buffer* cbFace)
{
    const int prefSize = 128;
    const int prefMips = 5;

    D3D11_TEXTURE2D_DESC prefDesc{};
    prefDesc.Width = prefSize;
    prefDesc.Height = prefSize;
    prefDesc.MipLevels = prefMips;                    // irradiance와 다른 점: 밉 5개
    prefDesc.ArraySize = 6;
    prefDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    prefDesc.SampleDesc.Count = 1;
    prefDesc.Usage = D3D11_USAGE_DEFAULT;
    prefDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    prefDesc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

    HRESULT hr = gfx.device->CreateTexture2D(&prefDesc, nullptr, prefTex.GetAddressOf());
    if (FAILED(hr)) return hr;

    D3D11_SHADER_RESOURCE_VIEW_DESC prefSrvDesc{};
    prefSrvDesc.Format = prefDesc.Format;
    prefSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
    prefSrvDesc.TextureCube.MostDetailedMip = 0;
    prefSrvDesc.TextureCube.MipLevels = prefMips;     // 밉 5개 전부 읽을 수 있게

    hr = gfx.device->CreateShaderResourceView(prefTex.Get(), &prefSrvDesc, prefSRV.GetAddressOf());
    if (FAILED(hr)) return hr;

    D3D11_RENDER_TARGET_VIEW_DESC prefRtvDesc{};
    prefRtvDesc.Format = prefDesc.Format;
    prefRtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
    prefRtvDesc.Texture2DArray.ArraySize = 1;          // 면 1장씩

    ComPtr<ID3D11RenderTargetView> prefRTV[prefMips][6];   // [밉][면], 굽기에만 쓰니 지역 변수
    for (int i = 0; i < prefMips; ++i)
    {
        prefRtvDesc.Texture2DArray.MipSlice = i;
        for (int j = 0; j < 6; j++)
        {
            prefRtvDesc.Texture2DArray.FirstArraySlice = j;
            hr = gfx.device->CreateRenderTargetView(prefTex.Get(), &prefRtvDesc, prefRTV[i][j].GetAddressOf());
            if (FAILED(hr)) return hr;
        }
    }

    struct CBRough { float roughness; float pad[3]; };
    static_assert(sizeof(CBRough) == 16, "CBRough는 16바이트");

    CBRough rough;
    ComPtr<ID3D11Buffer> cbRough;                    // b1, 밉마다 내용 교체

    D3D11_BUFFER_DESC cbRoughDesc{};
    cbRoughDesc.Usage = D3D11_USAGE_DEFAULT;
    cbRoughDesc.ByteWidth = sizeof(CBRough);
    cbRoughDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    hr = gfx.device->CreateBuffer(&cbRoughDesc, nullptr, cbRough.GetAddressOf());
    if (FAILED(hr)) return hr;

    ShaderSet pref;                                  // prefilter.hlsl의 VS+PS
    hr = CreateShaderSet(gfx.device.Get(), L"pref.hlsl", pref);
    if (FAILED(hr)) return hr;

    // irradiance 굽기에서 이미 걸어 둔 상태에 기대지 않도록 여기서도 다시 바인딩
    gfx.context->IASetInputLayout(nullptr);
    gfx.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gfx.context->VSSetShader(pref.vs.Get(), nullptr, 0);
    gfx.context->PSSetShader(pref.ps.Get(), nullptr, 0);
    gfx.context->PSSetConstantBuffers(0, 1, &cbFace);                    // b0
    gfx.context->PSSetConstantBuffers(1, 1, cbRough.GetAddressOf());    // b1
    gfx.context->PSSetShaderResources(0, 1, cubeSRV.GetAddressOf());    // t0 = 원본 환경
    gfx.context->PSSetSamplers(0, 1, linearSampler.GetAddressOf());      // s0

    D3D11_VIEWPORT viewport{};
    viewport.MaxDepth = 1.0f;
    for (int i = 0; i < prefMips; ++i)
    {
        float res = (float)prefSize / pow(2, i);
        viewport.Width = res;
        viewport.Height = res;
        gfx.context->RSSetViewports(1, &viewport);
        float roughness = (float)i / (float)(prefMips - 1);
        rough.roughness = roughness;
        gfx.context->UpdateSubresource(cbRough.Get(), 0, nullptr, &rough, 0, 0);

        for (int j = 0; j < 6; ++j)
        {
            gfx.context->UpdateSubresource(cbFace, 0, nullptr, &faces[j], 0, 0);
            gfx.context->OMSetRenderTargets(1, prefRTV[i][j].GetAddressOf(), nullptr);
            gfx.context->Draw(3, 0);
        }
    }

    return S_OK;
}

HRESULT Environment::BakeBrdfLut(Graphics& gfx)
{
    const int brdfSize = 512;

    D3D11_TEXTURE2D_DESC brdfDesc{};
    brdfDesc.Width = brdfSize;
    brdfDesc.Height = brdfSize;
    brdfDesc.MipLevels = 1;
    brdfDesc.ArraySize = 1;
    brdfDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
    brdfDesc.SampleDesc.Count = 1;
    brdfDesc.Usage = D3D11_USAGE_DEFAULT;
    brdfDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    HRESULT hr = gfx.device->CreateTexture2D(&brdfDesc, nullptr, brdfTex.GetAddressOf());
    if (FAILED(hr)) return hr;

    hr = gfx.device->CreateShaderResourceView(brdfTex.Get(), nullptr, brdfSRV.GetAddressOf());
    if (FAILED(hr))
        return hr;

    ComPtr<ID3D11RenderTargetView> brdfRTV;
    hr = gfx.device->CreateRenderTargetView(brdfTex.Get(), nullptr, brdfRTV.GetAddressOf());
    if (FAILED(hr))
        return hr;

    ShaderSet brdf;
    hr = CreateShaderSet(gfx.device.Get(), L"brdf.hlsl", brdf);
    if (FAILED(hr)) return hr;

    D3D11_VIEWPORT brdfViewport{};
    brdfViewport.Width = (float)brdfSize;
    brdfViewport.Height = (float)brdfSize;
    brdfViewport.MaxDepth = 1.0f;
    gfx.context->RSSetViewports(1, &brdfViewport);
    gfx.context->VSSetShader(brdf.vs.Get(), nullptr, 0);
    gfx.context->PSSetShader(brdf.ps.Get(), nullptr, 0);
    gfx.context->OMSetRenderTargets(1, brdfRTV.GetAddressOf(), nullptr);
    gfx.context->Draw(3, 0);

    return S_OK;
}
