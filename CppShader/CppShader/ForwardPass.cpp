#include "ForwardPass.h"

HRESULT ForwardPass::InitForward(Graphics& gfx)
{
    ComPtr<ID3DBlob> layoutBlob;
    HRESULT hr = CreateShaderSet(gfx.device.Get(), L"pbr.hlsl", pbr, layoutBlob.GetAddressOf());
    if (FAILED(hr))
        return hr;

    hr = CreateShaderSet(gfx.device.Get(), L"phong.hlsl", phong);
    if (FAILED(hr))
        return hr;

    D3D11_INPUT_ELEMENT_DESC inputElementDesc[] =
    {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(Vertex, u), D3D11_INPUT_PER_VERTEX_DATA},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, nx), D3D11_INPUT_PER_VERTEX_DATA},
        { "TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, tx), D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    hr = gfx.device->CreateInputLayout(inputElementDesc, _countof(inputElementDesc), layoutBlob->GetBufferPointer(), layoutBlob->GetBufferSize(), inputLayout.GetAddressOf());
    if (FAILED(hr))
        return hr;

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode              = D3D11_FILL_SOLID;
    rsDesc.CullMode              = D3D11_CULL_BACK;
    rsDesc.FrontCounterClockwise = FALSE;
    rsDesc.DepthClipEnable       = TRUE;

    hr = gfx.device->CreateRasterizerState(&rsDesc, rasterizerState.GetAddressOf());
    if (FAILED(hr))
        return hr;

    return S_OK;
}
