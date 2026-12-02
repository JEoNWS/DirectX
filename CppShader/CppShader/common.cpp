#include "common.h"
#include <d3dcompiler.h>

#pragma comment(lib, "D3DCompiler.lib")

HRESULT CreateShaderSet(ID3D11Device* device, const wchar_t* path, ShaderSet& out, ID3DBlob** vsBlobOut)
{
    ComPtr<ID3DBlob> vsBlob, psBlob, errorBlob;

    HRESULT hr = D3DCompileFromFile(path, nullptr, nullptr, "VSMain", "vs_5_0", 0, 0,
                                    vsBlob.GetAddressOf(), errorBlob.GetAddressOf());
    if (FAILED(hr))
    {
        if (errorBlob) OutputDebugStringA((const char*)errorBlob->GetBufferPointer());
        else           OutputDebugStringA("shader compile failed (no error message: file not found?)\n");
        return hr;
    }
    hr = device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                    nullptr, out.vs.GetAddressOf());
    if (FAILED(hr)) return hr;

    hr = D3DCompileFromFile(path, nullptr, nullptr, "PSMain", "ps_5_0", 0, 0,
                            psBlob.GetAddressOf(), errorBlob.ReleaseAndGetAddressOf());
    if (FAILED(hr))
    {
        if (errorBlob) OutputDebugStringA((const char*)errorBlob->GetBufferPointer());
        else           OutputDebugStringA("shader compile failed (no error message: file not found?)\n");
        return hr;
    }
    hr = device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(),
                                   nullptr, out.ps.GetAddressOf());
    if (FAILED(hr)) return hr;

    if (vsBlobOut) vsBlob.CopyTo(vsBlobOut);   // 호출한 쪽도 blob을 쓸 수 있게 참조를 하나 더 넘김
    return S_OK;
}
