#pragma once

#include "common.h"

// 표면이 어떻게 보이는지: 알베도/노멀 텍스처와 그걸 읽을 샘플러
class Material
{
public:
    ComPtr<ID3D11Texture2D>          albedoTex;
    ComPtr<ID3D11ShaderResourceView> albedoSRV;
    ComPtr<ID3D11Texture2D>          normalTex;
    ComPtr<ID3D11ShaderResourceView> normalSRV;
    ComPtr<ID3D11SamplerState>       sampler;

public:
    HRESULT InitMaterial(Graphics& gfx, const char* albedoPath, const char* normalPath);
    void Bind(ID3D11DeviceContext* ctx);   // t0 = 알베도, t1 = 노멀맵, s0 = 샘플러

private:
    // png 한 장 → 텍스처 + SRV. 색 이미지는 _SRGB, 노멀맵처럼 데이터인 이미지는 UNORM
    HRESULT LoadTexture(Graphics& gfx, const char* path, DXGI_FORMAT format,
                        ComPtr<ID3D11Texture2D>& tex, ComPtr<ID3D11ShaderResourceView>& srv);
};
