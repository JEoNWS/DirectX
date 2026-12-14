#pragma once

#include "common.h"

class ShadowPass
{
public:
    DepthTexture depth;
    ComPtr<ID3D11RasterizerState> shadowRS;
    ComPtr<ID3D11SamplerState> cmpSampler;
    UINT shadowMapSize;
    ShaderSet shadowShaders;
    
public:
    HRESULT InitShadow(Graphics& gfx);

};
