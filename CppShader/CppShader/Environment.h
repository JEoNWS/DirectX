#pragma once

#include "common.h"

// 장면에 하나. 환경 큐브맵과 그걸로 미리 구운 IBL 텍스처들을 가진다.
class Environment
{
public:
    ComPtr<ID3D11Texture2D>          cubeTex;        // 원본 환경 큐브맵
    ComPtr<ID3D11ShaderResourceView> cubeSRV;
    ComPtr<ID3D11Texture2D>          irrTex;         // 구운 irradiance 큐브맵
    ComPtr<ID3D11ShaderResourceView> irrSRV;
    ComPtr<ID3D11SamplerState>       linearSampler;  // IBL 조회용 (LINEAR + CLAMP)
    ComPtr<ID3D11Texture2D>          prefTex;        // roughness별 밉을 가진 반사용 큐브맵
    ComPtr<ID3D11ShaderResourceView> prefSRV;
    ComPtr<ID3D11Texture2D>          brdfTex;
    ComPtr<ID3D11ShaderResourceView> brdfSRV;

public:
    // 큐브맵 로드 → irradiance / prefiltered / BRDF LUT 굽기까지 전부 수행
    HRESULT InitEnvironment(Graphics& gfx);
    void Bind(ID3D11DeviceContext* ctx);   // s1 = IBL 샘플러, t2~t5 = 원본/irradiance/prefiltered/BRDF LUT

private:
    HRESULT LoadCubemap(Graphics& gfx);                              // cube_*.png 6장 → cubeTex, cubeSRV
    HRESULT BakeIrradiance(Graphics& gfx, ID3D11Buffer* cbFace);     // → irrTex, irrSRV
    HRESULT BakePrefiltered(Graphics& gfx, ID3D11Buffer* cbFace);    // → prefTex, prefSRV
    HRESULT BakeBrdfLut(Graphics& gfx);                              // → brdfTex, brdfSRV
};
