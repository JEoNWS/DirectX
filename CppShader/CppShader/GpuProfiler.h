#pragma once
#include "common.h"

class GpuProfiler
{
public:
    static const int kFrames = 4;   // 결과를 4프레임 늦게 읽음 (GPU를 기다리지 않으려고)
    static const int kMarks  = 8;   // 한 프레임에 찍을 수 있는 지점 수

    float avgMs[kMarks] = {};       // 구간 i = Mark i → Mark i+1 의 평균 시간(ms)

    HRESULT Init(ID3D11Device* device);
    void BeginFrame(ID3D11DeviceContext* ctx);
    void Mark(ID3D11DeviceContext* ctx, int index);   // 이 지점에 GPU 시각 기록
    void EndFrame(ID3D11DeviceContext* ctx);

private:
    ComPtr<ID3D11Query> disjoint[kFrames];
    ComPtr<ID3D11Query> stamps[kFrames][kMarks];
    int    used[kFrames] = {};      // 그 프레임에 찍은 Mark 개수
    int    cur = 0;                 // 지금 기록 중인 세트 번호
    UINT64 frameCount = 0;
};