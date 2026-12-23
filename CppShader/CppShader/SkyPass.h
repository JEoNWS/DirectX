// SkyPass.h
#pragma once
#include "common.h"

struct SkyPass
{
    ShaderSet                       sky;      // skybox.hlsl VS/PS
    ComPtr<ID3D11DepthStencilState> skyDSS;   // 하늘 전용 깊이 상태
    ComPtr<ID3D11RasterizerState>   skyRS;    // 하늘 전용 래스터라이저 상태
    HRESULT InitSky(Graphics& gfx);
};