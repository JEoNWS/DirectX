#include "GpuProfiler.h"

HRESULT GpuProfiler::Init(ID3D11Device* device)
{
    D3D11_QUERY_DESC d{};
    for (int f = 0; f < kFrames; ++f)
    {
        d.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        HRESULT hr = device->CreateQuery(&d, disjoint[f].GetAddressOf());
        if (FAILED(hr)) return hr;

        d.Query = D3D11_QUERY_TIMESTAMP;
        for (int m = 0; m < kMarks; ++m)
        {
            hr = device->CreateQuery(&d, stamps[f][m].GetAddressOf());
            if (FAILED(hr)) return hr;
        }
    }
    return S_OK;
}

void GpuProfiler::BeginFrame(ID3D11DeviceContext* ctx)
{
    used[cur] = 0;
    ctx->Begin(disjoint[cur].Get());            // disjoint는 Begin~End로 프레임 전체를 감쌈
}

void GpuProfiler::Mark(ID3D11DeviceContext* ctx, int index)
{
    ctx->End(stamps[cur][index].Get());         // timestamp는 Begin 없이 End만
    if (index + 1 > used[cur]) used[cur] = index + 1;
}

void GpuProfiler::EndFrame(ID3D11DeviceContext* ctx)
{
    ctx->End(disjoint[cur].Get());
    ++frameCount;
    cur = (cur + 1) % kFrames;                  // 다음 세트 = 가장 오래된 세트

    if (frameCount < kFrames) return;           // 아직 한 바퀴도 안 돌았으면 읽을 게 없음

    // cur 세트 = 3프레임 전에 기록한 것 → GPU가 끝냈을 가능성이 높음
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
    if (ctx->GetData(disjoint[cur].Get(), &dj, sizeof(dj), 0) != S_OK) return;  // 아직이면 이번엔 건너뜀
    if (dj.Disjoint) return;                    // 도중에 GPU 클럭이 바뀜 → 버림

    UINT64 t[kMarks] = {};
    for (int m = 0; m < used[cur]; ++m)
        if (ctx->GetData(stamps[cur][m].Get(), &t[m], sizeof(UINT64), 0) != S_OK) return;

    for (int m = 0; m + 1 < used[cur]; ++m)
    {
        float ms = float(double(t[m + 1] - t[m]) / double(dj.Frequency) * 1000.0);
        avgMs[m] = avgMs[m] * 0.95f + ms * 0.05f;   // 흔들림 줄이기 (지수 이동 평균)
    }
}