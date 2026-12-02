#pragma once

#include "common.h"

class ShadowPass
{
public:
    ComPtr<ID3D11Texture2D> shadowTex;
    ComPtr<ID3D11DepthStencilView> shadowDSV;
    ComPtr<ID3D11ShaderResourceView> shadowSRV;
    ComPtr<ID3D11RasterizerState> shadowRS;
    ComPtr<ID3D11SamplerState> cmpSampler;
    UINT shadowMapSize;
    ShaderSet shadowShaders;
    
public:
    HRESULT InitShadow(Graphics& gfx);

};
