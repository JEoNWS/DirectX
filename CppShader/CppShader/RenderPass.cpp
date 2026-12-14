#include "RenderPass.h"

#include <cassert>

void PassRunner::BeginPass(ID3D11DeviceContext* ctx, const PassDesc& desc)
{
    // (나) desc.writes, desc.depth 연결
    ID3D11RenderTargetView* rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
    assert(desc.writes.size() <= D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT);
    for (int i = 0; i < (int)desc.writes.size(); ++i)
    {
        rtvs[i] = desc.writes[i]->rtv.Get();
    }
    ID3D11DepthStencilView* dsv = desc.depth != nullptr ? desc.depth->dsv.Get() : nullptr;
    ctx->OMSetRenderTargets((UINT)desc.writes.size(), rtvs, dsv);
    
    if (LoadAction::Clear == desc.colorLoad)
    {
        if (desc.colorLoad == LoadAction::Clear)
        {
            for (size_t i = 0; i < desc.writes.size(); ++i)          // 실제 개수만큼만
                ctx->ClearRenderTargetView(rtvs[i], desc.clearColor);
        }
    }
    if (LoadAction::Clear == desc.depthLoad)
    {
        assert(desc.depth && "depthLoad가 Clear인데 depth가 없음");
        ctx->ClearDepthStencilView(desc.depth->dsv.Get(), D3D11_CLEAR_DEPTH, desc.clearDepth, 0);
    }
    
    // (다) desc.reads의 각 slot에 srv 연결
    for (const auto& srvBinding : desc.reads)
    {
        ctx->PSSetShaderResources(srvBinding.slot, 1, &srvBinding.srv);
    }
    
    D3D11_VIEWPORT viewport{};
    if (desc.writes.size() > 0)
    {
        viewport.Width = (float)desc.writes[0]->width;
        viewport.Height = (float)desc.writes[0]->height;
    }
    else if (desc.depth != nullptr)
    {
        viewport.Width = (float)desc.depth->width;
        viewport.Height = (float)desc.depth->height;
    }
    else
    {
        assert(false && "PassDesc에 writes도 depth도 없음");
        return;
    }
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    ctx->RSSetViewports(1, &viewport);
}

void PassRunner::EndPass(ID3D11DeviceContext* ctx, const PassDesc& desc)
{
    ID3D11ShaderResourceView* nullSRV = nullptr;   // null 값이 든 칸
    for (const auto& srvBinding : desc.reads)
    {
        ctx->PSSetShaderResources(srvBinding.slot, 1, &nullSRV);  // 그 칸의 주소
    }
}
