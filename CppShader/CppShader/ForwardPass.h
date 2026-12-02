#pragma once

#include "common.h"

// 카메라 시점으로 장면을 그리는 메인 패스. 모든 오브젝트가 같이 쓰는 셰이더/파이프라인 상태를 가진다.
class ForwardPass
{
public:
    ShaderSet phong, pbr;
    ComPtr<ID3D11InputLayout>     inputLayout;
    ComPtr<ID3D11RasterizerState> rasterizerState;

public:
    HRESULT InitForward(Graphics& gfx);   // 셰이더 2개, 입력 레이아웃, 래스터라이저 생성
};
