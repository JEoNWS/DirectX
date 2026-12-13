#pragma once
#include "common.h"

struct CBPost
{
    float exposure;
    float mode;
    float bloomStrength;   // 블룸 세기 (0이면 끔)
    float padP;
};

struct RenderTexture              // "그릴 수도 있고 읽을 수도 있는 텍스처" 한 세트
{
    ComPtr<ID3D11Texture2D>          tex;   // 실제 저장소
    ComPtr<ID3D11RenderTargetView>   rtv;   // 쓰기 창구
    ComPtr<ID3D11ShaderResourceView> srv;   // 읽기 창구
    UINT width = 0, height = 0;
};

struct CBBlur
{
    XMFLOAT2 texelDir;
    XMFLOAT2 pad;
};

struct CBFxaa
{
    XMFLOAT2 rcpFrame;   // 한 픽셀 크기 (1/1280, 1/720)
    float    enabled;    // 1 = FXAA 켬, 0 = 끔 (비교용)
    float    pad;
};
static_assert(sizeof(CBFxaa) == 16);

HRESULT CreateRenderTexture(Graphics& gfx, UINT w, UINT h, DXGI_FORMAT fmt, RenderTexture& out);

class HdrPass
{
public:
    RenderTexture rt;
    ComPtr<ID3D11Buffer> cbPost;
    ShaderSet tonemap;
    
    HRESULT InitHdr(Graphics& gfx);
    HRESULT OnResize(Graphics& gfx, UINT w, UINT h);
};

class BloomPass
{
public:
    RenderTexture a, b;     // 핑퐁용 2장 (640×360)
    ShaderSet bright;
    ShaderSet blur;
    ComPtr<ID3D11Buffer> cbBlur;

    HRESULT InitBloom(Graphics& gfx);   // w,h = 원본 크기(1280,720)를 받아서 안에서 절반으로
    HRESULT OnResize(Graphics& gfx, UINT w, UINT h);
};

class FxaaPass
{
public:
    CBFxaa data;
    RenderTexture ldr;              // 톤 매핑 결과를 담는 중간 텍스처
    ShaderSet fxaa;
    ComPtr<ID3D11Buffer> cbFxaa;    // b4

    HRESULT InitFxaa(Graphics& gfx);
    HRESULT OnResize(Graphics& gfx, UINT w, UINT h);
};

class MsaaPass
{
public:
    ComPtr<ID3D11Texture2D>        tex;       // 4x 색 (HDR 포맷)
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11Texture2D>        depthTex;  // 4x 깊이
    ComPtr<ID3D11DepthStencilView> dsv;
    UINT sampleCount = 4;

    HRESULT InitMsaa(Graphics& gfx);
    HRESULT OnResize(Graphics& gfx, UINT w, UINT h);
};