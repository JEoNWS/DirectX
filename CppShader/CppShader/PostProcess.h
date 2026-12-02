#pragma once
#include "common.h"

struct CBPost
{
    float exposure;
    float mode;
    XMFLOAT2 padP;
};

class HdrPass
{
public:
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11Buffer> cbPost;
    UINT width = 0, height = 0;
    ShaderSet tonemap;
    
    HRESULT InitHdr(Graphics& gfx, UINT w, UINT h);
};
