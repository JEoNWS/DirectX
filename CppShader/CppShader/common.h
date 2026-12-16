#pragma once

// 여러 파일이 공통으로 쓰는 헤더와 using, 기본 구조체를 한곳에 모음
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <DirectXMath.h>
#include <vector>
#include <cstdint>

#include "Texture.h"

using Microsoft::WRL::ComPtr;
using namespace DirectX;

struct Vertex
{
    float x,y,z;
    float u,v;
    float nx,ny,nz;
    float tx, ty, tz;
};

struct ShaderSet                          // 한 파일에서 나온 VS+PS 한 쌍
{
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader>  ps;
};

// 루프 동안 살아 있어야 하는 D3D 장치 객체들
struct Graphics
{
    ComPtr<ID3D11Device>           device;
    ComPtr<ID3D11DeviceContext>    context;
    ComPtr<IDXGISwapChain>         swapChain;
    RenderTexture                  backBuffer;
    DepthTexture                   depth;
    ComPtr<ID3D11DepthStencilState> depthStencilState;
    ComPtr<ID3D11RenderTargetView> uiRtv;
};

// 한 .hlsl 파일에서 VSMain/PSMain을 컴파일해 ShaderSet을 만든다.
// vsBlobOut을 넘기면 입력 레이아웃 생성용 VS 바이트코드를 돌려준다.
HRESULT CreateShaderSet(ID3D11Device* device, const wchar_t* path, ShaderSet& out, ID3DBlob** vsBlobOut = nullptr);