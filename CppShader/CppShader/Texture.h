#pragma once
#include <d3d11.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;

struct RenderTexture              // "그릴 수도 있고 읽을 수도 있는 텍스처" 한 세트
{
    ComPtr<ID3D11Texture2D>          tex;   // 실제 저장소
    ComPtr<ID3D11RenderTargetView>   rtv;   // 쓰기 창구
    ComPtr<ID3D11ShaderResourceView> srv;   // 읽기 창구
    UINT width = 0, height = 0;
};

struct DepthTexture
{
    // 직접 작성: 깊이 텍스처 본체, DSV, SRV, 크기
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11ShaderResourceView> srv;
    UINT width = 0, height = 0;
};