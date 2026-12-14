#pragma once
#include <d3d11.h>
#include <vector>

#include "Texture.h"

enum class LoadAction { Load, Clear, DontCare };

struct SrvBinding
{
    UINT slot;
    ID3D11ShaderResourceView* srv;
};

struct PassDesc 
{
    const char* name;
    std::vector<SrvBinding> reads;
    std::vector<RenderTexture*> writes;
    DepthTexture* depth = nullptr;
    LoadAction colorLoad  = LoadAction::DontCare;
    float      clearColor[4] = { 0, 0, 0, 1 };
    LoadAction depthLoad  = LoadAction::DontCare;
    float      clearDepth = 1.0f;
};

class PassRunner 
{
public:
    void BeginPass(ID3D11DeviceContext* ctx, const PassDesc& desc);
    void EndPass(ID3D11DeviceContext* ctx, const PassDesc& desc);
};
