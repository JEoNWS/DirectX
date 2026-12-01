#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <chrono>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "mesh.h"

#pragma comment(lib, "D3DCompiler.lib")
#pragma comment(lib, "d3d11.lib")

// 루프 동안 살아 있어야 하는 D3D 장치 객체들
struct Graphics
{
    ComPtr<ID3D11Device>           device;
    ComPtr<ID3D11DeviceContext>    context;
    ComPtr<IDXGISwapChain>         swapChain;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11Texture2D>        depthStencil;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11DepthStencilState> depthStencilState;
};

struct Environment                                   // 장면에 하나
{
    ComPtr<ID3D11Texture2D>          cubeTex;        // 원본 환경 큐브맵
    ComPtr<ID3D11ShaderResourceView> cubeSRV;
    ComPtr<ID3D11Texture2D>          irrTex;         // 구운 irradiance 큐브맵
    ComPtr<ID3D11ShaderResourceView> irrSRV;
    ComPtr<ID3D11SamplerState>       linearSampler;  // IBL 조회용 (LINEAR + CLAMP)
    ComPtr<ID3D11Texture2D>          prefTex;        // roughness별 밉을 가진 반사용 큐브맵
    ComPtr<ID3D11ShaderResourceView> prefSRV;
    ComPtr<ID3D11Texture2D>          brdfTex;
    ComPtr<ID3D11ShaderResourceView> brdfSRV;
};

struct ShaderSet                          // 한 파일에서 나온 VS+PS 한 쌍
{
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader>  ps;
};

struct ShadowMap
{
    ComPtr<ID3D11Texture2D> shadowTex;
    ComPtr<ID3D11DepthStencilView> shadowDSV;
    ComPtr<ID3D11ShaderResourceView> shadowSRV;
    ComPtr<ID3D11RasterizerState> shadowRS;
    ComPtr<ID3D11SamplerState> cmpSampler;
    UINT shadowMapSize;
    ShaderSet shadowShaders;
};

// 삼각형 그리기에 필요한 리소스들
struct MeshResources
{
    Mesh mesh;
    ShaderSet phong, pbr;
    Environment env;
    ComPtr<ID3D11InputLayout>  inputLayout;
    ComPtr<ID3D11RasterizerState> rasterizerState;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> textureSRV;
    ComPtr<ID3D11SamplerState> samplerState;
    ComPtr<ID3D11Texture2D> normalTexture;
    ComPtr<ID3D11ShaderResourceView> normalTextureSRV;
};

struct CBTransform
{
    XMFLOAT4X4 wvp;
    XMFLOAT4X4 world;   // 월드 행렬 (N을 월드 공간으로 바꾸는 데 쓰려고)
    XMFLOAT3   cameraPos;   // 월드 공간 카메라 위치 (V 계산용)
    float      pad;         // 상수 버퍼 크기를 16의 배수로 맞추는 패딩
    XMFLOAT4X4 lightViewProj;   // 월드 → 광원 클립 공간 (64+64+16+64 = 208, 16의 배수)
};

struct CBMaterial
{
    float metallic; 
    float roughness; 
    float useAlbedoTex;   // 1이면 texture.png 사용, 0이면 회색 상수
    float useNormalMap;   // 1이면 노멀맵 사용, 0이면 메시 법선 그대로
};  // 상수 버퍼는 16바이트 단위

struct Camera
{
    XMFLOAT3 position = { 1.0f, 0.0f, -3.0f };
    float yaw = 0.0f;
    float pitch = 0.0f;
    
    float fovY = XMConvertToRadians(60.0f);
    float aspect = 1280.0f / 720.0f;
    float nearZ = 0.1f;
    float farZ = 100.0f;
    
    XMVECTOR Forward() const
    {
        return XMVectorSet(cosf(pitch) * sinf(yaw), sinf(pitch), cosf(pitch) * cosf(yaw), 0.0f);
    }
    
    XMMATRIX View() const
    {
        return XMMatrixLookToLH(XMLoadFloat3(&position), Forward(), XMVectorSet(0, 1, 0, 0));
    }
    
    XMMATRIX Projection() const
    {
        return XMMatrixPerspectiveFovLH(fovY, aspect, nearZ, farZ);
    }
};

void LogPipelineState(ID3D11DeviceContext* ctx)   // ctx: 이미 만든 컨텍스트를 인자로 받음
{
    ComPtr<ID3D11PixelShader> ps;   // 읽어온 PS를 받을 변수 (새로 만드는 게 아님)
    ctx->PSGetShader(ps.GetAddressOf(), nullptr, nullptr);
    OutputDebugStringA(ps ? "PS: bound\n" : "PS: NULL\n");

    ComPtr<ID3D11InputLayout> layout;
    ctx->IAGetInputLayout(layout.GetAddressOf());
    OutputDebugStringA(layout ? "InputLayout: bound\n" : "InputLayout: NULL\n");

    D3D11_PRIMITIVE_TOPOLOGY topo;
    ctx->IAGetPrimitiveTopology(&topo);
    char buf[64];
    sprintf_s(buf, "Topology: %d\n", (int)topo);
    OutputDebugStringA(buf);
}

// Windows calls this function when a message reaches our window.
LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_DESTROY)
    {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// 창 클래스 등록 ~ 창 생성/표시
HRESULT CreateMainWindow(HINSTANCE instance, int showCommand, HWND& window)
{
    constexpr wchar_t className[] = L"MinimalRendererWindow";

    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = className;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    // Temporary Windows background brush, NOT DirectX rendering.
    windowClass.hbrBackground = GetSysColorBrush(COLOR_WINDOW);

    if (!RegisterClassW(&windowClass))
        return HRESULT_FROM_WIN32(GetLastError());

    RECT bounds{0, 0, 1280, 720};
    if (!AdjustWindowRect(&bounds, WS_OVERLAPPEDWINDOW, FALSE))
        return HRESULT_FROM_WIN32(GetLastError());

    window = CreateWindowExW(
        0, className, L"Minimal Renderer - Window Only",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        bounds.right - bounds.left, bounds.bottom - bounds.top,
        nullptr, nullptr, instance, nullptr);

    if (!window)
        return HRESULT_FROM_WIN32(GetLastError());

    ShowWindow(window, showCommand);

    return S_OK;
}

// D3D 장치 생성 ~ 렌더 타깃 뷰 생성
HRESULT InitD3D(HWND window, Graphics& gfx)
{
    D3D_FEATURE_LEVEL featureLevel{};

    UINT createFlags = 0;
#if defined(_DEBUG)
    createFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    HRESULT hr = D3D11CreateDevice(
        nullptr,                        // 기본 GPU 어댑터 선택
        D3D_DRIVER_TYPE_HARDWARE,       // 하드웨어 GPU 사용
        nullptr,                        // 소프트웨어 드라이버를 사용하지 않음
        createFlags,                    // Flags
        nullptr,                        // 기본 기능 수준 목록 사용
        0,                              // 직접 지정한 기능 수준 목록 없음
        D3D11_SDK_VERSION,
        gfx.device.GetAddressOf(),      // 생성된 장치를 받을 위치
        &featureLevel,                  // 선택된 기능 수준을 받을 위치
        gfx.context.GetAddressOf()      // 생성된 즉시 컨텍스트를 받을 위치
    );

    if (FAILED(hr))
    {
        MessageBoxW(
            window,
            L"Direct3D 장치 생성에 실패했습니다.",
            L"초기화 오류",
            MB_OK | MB_ICONERROR
        );
        return hr;
    }

    ComPtr<ID3D11Debug> d3dDebug;  // 디버그 인터페이스 포인터
    HRESULT hrDbg = gfx.device.As(&d3dDebug);          // device에서 디버그 인터페이스를 요청
    OutputDebugStringA(SUCCEEDED(hrDbg) ? "D3D11 debug layer: ON\n": "D3D11 debug layer: OFF\n");

    ComPtr<ID3D11InfoQueue> infoQueue;   // 디버그 메시지 대기열 인터페이스
    if (SUCCEEDED(gfx.device.As(&infoQueue)))            // d3dDebug처럼 device에서 받아오는 거라 새 객체 생성이 아님
    {
        infoQueue->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_ERROR, TRUE);    // ERROR가 나면 디버거 정지
        infoQueue->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_WARNING, TRUE);  // WARNING이 나면 디버거 정지
    }

    ComPtr<IDXGIDevice> dxgiDevice;
    hr = gfx.device.As(&dxgiDevice);
    if (FAILED(hr))
        return hr;

    ComPtr<IDXGIAdapter> adapter;
    hr = dxgiDevice->GetAdapter(adapter.GetAddressOf());
    if (FAILED(hr))
        return hr;

    ComPtr<IDXGIFactory> factory;
    hr = adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(hr))
        return hr;

    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Width = 1280;
    desc.BufferDesc.Height = 720;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.OutputWindow = window;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    hr = factory->CreateSwapChain(
        gfx.device.Get(),
        &desc,
        gfx.swapChain.GetAddressOf()
    );

    if (FAILED(hr))
    {
        MessageBoxW(window, L"스왑 체인 생성 실패", L"오류", MB_OK);
        return hr;
    }

    ComPtr<ID3D11Texture2D> backBuffer;
    hr = gfx.swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.GetAddressOf()));
    if (FAILED(hr))
        return hr;

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};                 // RTV를 어떤 포맷/차원으로 만들지 지정
    rtvDesc.Format        = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    
    hr = gfx.device->CreateRenderTargetView(backBuffer.Get(), &rtvDesc, gfx.rtv.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    D3D11_DEPTH_STENCIL_DESC dsDesc{};
    dsDesc.DepthEnable    = TRUE;                          // 깊이 검사를 할까?
    dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;   // 통과하면 깊이를 쓸까? (ALL / ZERO)
    dsDesc.DepthFunc      = D3D11_COMPARISON_LESS;         // 어떤 비교로 통과시킬까?
    dsDesc.StencilEnable  = FALSE;
    
    hr = gfx.device->CreateDepthStencilState(&dsDesc, gfx.depthStencilState.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    D3D11_TEXTURE2D_DESC depthDesc {};
    depthDesc.Width = 1280;
    depthDesc.Height = 720;
    depthDesc.MipLevels = 1;
    depthDesc.ArraySize = 1;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    
    hr = gfx.device->CreateTexture2D(&depthDesc, nullptr, gfx.depthStencil.GetAddressOf());
    if (FAILED(hr))
        return hr;
    hr = gfx.device->CreateDepthStencilView(gfx.depthStencil.Get(), nullptr, gfx.dsv.GetAddressOf());
    if (FAILED(hr))
        return hr;

    return S_OK;
}

HRESULT CreateShaderSet(ID3D11Device* device, const wchar_t* path,
                        ShaderSet& out, ID3DBlob** vsBlobOut = nullptr)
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

HRESULT InitEnvironment(Graphics& gfx, Environment& env)
{
    int w = 1280;
    int h = 720;
    const char* faceFiles[6] = { "cube_px.png", "cube_nx.png", "cube_py.png",
                             "cube_ny.png", "cube_pz.png", "cube_nz.png" };   // D3D11 면 순서: +X, -X, +Y, -Y, +Z, -Z

    stbi_uc* facePixels[6] = {};                  // 면별 픽셀 포인터
    int comp = 0;
    for (int i = 0; i < 6; ++i)
    {
        facePixels[i] = stbi_load(faceFiles[i], &w, &h, &comp, 4);
        if (!facePixels[i])
        {
            if (facePixels[i] == nullptr) { OutputDebugStringA(stbi_failure_reason()); return E_FAIL; }
        }
    }

    D3D11_TEXTURE2D_DESC cubeDesc{};
    cubeDesc.Width = w;
    cubeDesc.Height = h;
    cubeDesc.MipLevels = 1;
    cubeDesc.ArraySize = 6;
    cubeDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;           // 색 이미지라 texture.png와 같은 이유로 _SRGB
    cubeDesc.SampleDesc.Count = 1;
    cubeDesc.Usage = D3D11_USAGE_IMMUTABLE;
    cubeDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    cubeDesc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

    D3D11_SUBRESOURCE_DATA cubeInit[6] = {};                     // 면마다 하나씩
    for (int i = 0; i < 6; ++i)
    {
        cubeInit[i].pSysMem = facePixels[i];
        cubeInit[i].SysMemPitch = w * 4;                          // 한 줄의 바이트 수 (RGBA 4바이트 × 가로 픽셀)
    }

    HRESULT hr = gfx.device->CreateTexture2D(&cubeDesc, cubeInit, env.cubeTex.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    for (int i = 0; i < 6; ++i) stbi_image_free(facePixels[i]);  // CreateTexture2D 뒤라 안전

    D3D11_SHADER_RESOURCE_VIEW_DESC cubeSrvDesc{};
    cubeSrvDesc.Format = cubeDesc.Format;
    cubeSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;                            // 6장 배열을 큐브맵으로 읽게 함
    cubeSrvDesc.TextureCube.MostDetailedMip = 0;
    cubeSrvDesc.TextureCube.MipLevels = 1;

    hr = gfx.device->CreateShaderResourceView(env.cubeTex.Get(), &cubeSrvDesc, env.cubeSRV.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    // ── irradiance: 생성 ──
    int irrW = 32;
    int irrH = 32;
    D3D11_TEXTURE2D_DESC irrDesc{};
    irrDesc.Width = irrW;
    irrDesc.Height = irrH;
    irrDesc.MipLevels = 1;
    irrDesc.ArraySize = 6;
    irrDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;           // 색 이미지라 texture.png와 같은 이유로 _SRGB
    irrDesc.SampleDesc.Count = 1;
    irrDesc.Usage = D3D11_USAGE_DEFAULT;
    irrDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    irrDesc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
    
    hr = gfx.device->CreateTexture2D(&irrDesc, nullptr, env.irrTex.GetAddressOf());
    if (FAILED(hr)) return hr;
    
    D3D11_RENDER_TARGET_VIEW_DESC irrRtvDesc{};
    irrRtvDesc.Format = irrDesc.Format;
    irrRtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
    irrRtvDesc.Texture2DArray.MipSlice = 0;
    irrRtvDesc.Texture2DArray.ArraySize = 1;          // 면 1장씩

    ComPtr<ID3D11RenderTargetView> irrRTV[6];
    for (int i = 0; i < 6; ++i)
    {
        irrRtvDesc.Texture2DArray.FirstArraySlice = i;  // i번 면
        hr = gfx.device->CreateRenderTargetView(env.irrTex.Get(), &irrRtvDesc, irrRTV[i].GetAddressOf());
        if (FAILED(hr)) return hr;
    }
    
    D3D11_SHADER_RESOURCE_VIEW_DESC irrSrvDesc{};
    irrSrvDesc.Format = irrDesc.Format;
    irrSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
    irrSrvDesc.TextureCube.MostDetailedMip = 0;
    irrSrvDesc.TextureCube.MipLevels = 1;
    
    hr = gfx.device->CreateShaderResourceView(env.irrTex.Get(), &irrSrvDesc, env.irrSRV.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;   // 큐브맵은 부드럽게 보간
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampDesc.MaxLOD   = D3D11_FLOAT32_MAX;
    
    hr = gfx.device->CreateSamplerState(&sampDesc, env.linearSampler.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    ShaderSet irr;
    hr = CreateShaderSet(gfx.device.Get(), L"irr.hlsl", irr);
    if (FAILED(hr)) return hr;
    
    // HLSL cbuffer CBFace(b0)와 바이트 배치가 같아야 함
    struct CBFace
    {
        XMFLOAT3 forward; float pad0;
        XMFLOAT3 right;   float pad1;
        XMFLOAT3 up;      float pad2;
    };
    static_assert(sizeof(CBFace) == 48, "CBFace는 16의 배수(48)여야 함");

    // 큐브맵 면 순서 +X, -X, +Y, -Y, +Z, -Z (RTV 6개의 인덱스와 같은 순서)
    static const CBFace faces[6] =
    {
        { { 1.0f, 0.0f, 0.0f}, 0, { 0.0f, 0.0f,-1.0f}, 0, { 0.0f, 1.0f, 0.0f}, 0 },  // +X
        { {-1.0f, 0.0f, 0.0f}, 0, { 0.0f, 0.0f, 1.0f}, 0, { 0.0f, 1.0f, 0.0f}, 0 },  // -X
        { { 0.0f, 1.0f, 0.0f}, 0, { 1.0f, 0.0f, 0.0f}, 0, { 0.0f, 0.0f,-1.0f}, 0 },  // +Y
        { { 0.0f,-1.0f, 0.0f}, 0, { 1.0f, 0.0f, 0.0f}, 0, { 0.0f, 0.0f, 1.0f}, 0 },  // -Y
        { { 0.0f, 0.0f, 1.0f}, 0, { 1.0f, 0.0f, 0.0f}, 0, { 0.0f, 1.0f, 0.0f}, 0 },  // +Z
        { { 0.0f, 0.0f,-1.0f}, 0, {-1.0f, 0.0f, 0.0f}, 0, { 0.0f, 1.0f, 0.0f}, 0 },  // -Z
    };
    
    ComPtr<ID3D11Buffer> cbFace;
    D3D11_BUFFER_DESC cbFaceDesc{};
    cbFaceDesc.Usage = D3D11_USAGE_DEFAULT;
    cbFaceDesc.ByteWidth = sizeof(CBFace);
    cbFaceDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    
    hr = gfx.device->CreateBuffer(&cbFaceDesc, nullptr, cbFace.GetAddressOf());
    if (FAILED(hr)) 
        return hr;

    D3D11_VIEWPORT currentViewport{};
    UINT numViewports = 1;
    gfx.context->RSGetViewports(&numViewports, &currentViewport);
    D3D11_VIEWPORT tempViewport{};
    tempViewport.Width = (float)irrW;
    tempViewport.Height = (float)irrH;
    tempViewport.MaxDepth = 1.0f;
    gfx.context->RSSetViewports(1, &tempViewport);
    
    gfx.context->IASetInputLayout(nullptr);
    gfx.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gfx.context->VSSetShader(irr.vs.Get(), nullptr, 0);
    gfx.context->PSSetShader(irr.ps.Get(), nullptr, 0);
    gfx.context->PSSetConstantBuffers(0, 1, cbFace.GetAddressOf());          // b0
    gfx.context->PSSetShaderResources(0, 1, env.cubeSRV.GetAddressOf());    // t0 = 원본 환경
    gfx.context->PSSetSamplers(0, 1, env.linearSampler.GetAddressOf());      // s0
    
    for (int i = 0; i < 6; ++i)
    {
        gfx.context->UpdateSubresource(cbFace.Get(), 0, nullptr, &faces[i], 0, 0);
        gfx.context->OMSetRenderTargets(1, irrRTV[i].GetAddressOf(), nullptr);
        gfx.context->Draw(3, 0);
    }
    
    // ── prefiltered: 생성 ──
    const int prefSize = 128;
    const int prefMips = 5;

    D3D11_TEXTURE2D_DESC prefDesc{};
    prefDesc.Width = prefSize;
    prefDesc.Height = prefSize;
    prefDesc.MipLevels = prefMips;                    // irradiance와 다른 점: 밉 5개
    prefDesc.ArraySize = 6;
    prefDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    prefDesc.SampleDesc.Count = 1;
    prefDesc.Usage = D3D11_USAGE_DEFAULT;
    prefDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    prefDesc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

    hr = gfx.device->CreateTexture2D(&prefDesc, nullptr, env.prefTex.GetAddressOf());
    if (FAILED(hr)) return hr;

    D3D11_SHADER_RESOURCE_VIEW_DESC prefSrvDesc{};
    prefSrvDesc.Format = prefDesc.Format;
    prefSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
    prefSrvDesc.TextureCube.MostDetailedMip = 0;
    prefSrvDesc.TextureCube.MipLevels = prefMips;     // 밉 5개 전부 읽을 수 있게

    hr = gfx.device->CreateShaderResourceView(env.prefTex.Get(), &prefSrvDesc, env.prefSRV.GetAddressOf());
    if (FAILED(hr)) return hr;

    D3D11_RENDER_TARGET_VIEW_DESC prefRtvDesc{};
    prefRtvDesc.Format = prefDesc.Format;
    prefRtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
    prefRtvDesc.Texture2DArray.ArraySize = 1;          // 면 1장씩
    
    ComPtr<ID3D11RenderTargetView> prefRTV[prefMips][6];   // [밉][면], 굽기에만 쓰니 지역 변수
    for (int i = 0; i < prefMips; ++i)
    {
        prefRtvDesc.Texture2DArray.MipSlice = i;
        for (int j = 0; j < 6; j++)
        {
            prefRtvDesc.Texture2DArray.FirstArraySlice = j;
            hr = gfx.device->CreateRenderTargetView(env.prefTex.Get(), &prefRtvDesc, prefRTV[i][j].GetAddressOf());
            if (FAILED(hr)) return hr;
        }
    }
    
    struct CBRough { float roughness; float pad[3]; };
    static_assert(sizeof(CBRough) == 16, "CBRough는 16바이트");

    CBRough rough;
    ComPtr<ID3D11Buffer> cbRough;                    // b1, 밉마다 내용 교체
    
    D3D11_BUFFER_DESC cbRoughDesc{};
    cbRoughDesc.Usage = D3D11_USAGE_DEFAULT;
    cbRoughDesc.ByteWidth = sizeof(CBRough);
    cbRoughDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    hr = gfx.device->CreateBuffer(&cbRoughDesc, nullptr, cbRough.GetAddressOf());
    if (FAILED(hr)) return hr;

    ShaderSet pref;                                  // prefilter.hlsl의 VS+PS
    hr = CreateShaderSet(gfx.device.Get(), L"pref.hlsl", pref);
    if (FAILED(hr)) return hr;
    
    gfx.context->VSSetShader(pref.vs.Get(), nullptr, 0);
    gfx.context->PSSetShader(pref.ps.Get(), nullptr, 0);
    gfx.context->PSSetConstantBuffers(1, 1, cbRough.GetAddressOf());
    for (int i = 0; i < prefMips; ++i)
    {
        float res = (float)prefSize / pow(2, i);
        tempViewport.Width = res;
        tempViewport.Height = res;
        gfx.context->RSSetViewports(1, &tempViewport);
        float roughness = (float)i / (float)(prefMips - 1);
        rough.roughness = roughness;
        gfx.context->UpdateSubresource(cbRough.Get(), 0, nullptr, &rough, 0, 0);
        
        for (int j = 0; j < 6; ++j)
        {
            gfx.context->UpdateSubresource(cbFace.Get(), 0, nullptr, &faces[j], 0, 0);
            gfx.context->OMSetRenderTargets(1, prefRTV[i][j].GetAddressOf(), nullptr);
            gfx.context->Draw(3, 0);
        }
    }
    
    // ── brdf lut: 생성 ──
    const int brdfSize = 512;
    
    D3D11_TEXTURE2D_DESC brdfDesc{};
    brdfDesc.Width = brdfSize;
    brdfDesc.Height = brdfSize;
    brdfDesc.MipLevels = 1;
    brdfDesc.ArraySize = 1;
    brdfDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
    brdfDesc.SampleDesc.Count = 1;
    brdfDesc.Usage = D3D11_USAGE_DEFAULT;
    brdfDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    hr = gfx.device->CreateTexture2D(&brdfDesc, nullptr, env.brdfTex.GetAddressOf());
    if (FAILED(hr)) return hr;
    
    hr = gfx.device->CreateShaderResourceView(env.brdfTex.Get(), nullptr, env.brdfSRV.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    ComPtr<ID3D11RenderTargetView> brdfRTV;
    hr = gfx.device->CreateRenderTargetView(env.brdfTex.Get(), nullptr, brdfRTV.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    ShaderSet brdf;
    hr = CreateShaderSet(gfx.device.Get(), L"brdf.hlsl", brdf);
    if (FAILED(hr)) return hr;
    
    D3D11_VIEWPORT brdfViewport{};
    brdfViewport.Width = (float)brdfSize;
    brdfViewport.Height = (float)brdfSize;
    brdfViewport.MaxDepth = 1.0f;
    gfx.context->RSSetViewports(1, &brdfViewport);
    gfx.context->VSSetShader(brdf.vs.Get(), nullptr, 0);
    gfx.context->PSSetShader(brdf.ps.Get(), nullptr, 0);
    gfx.context->OMSetRenderTargets(1, brdfRTV.GetAddressOf(), nullptr);
    gfx.context->Draw(3, 0);
    
    // 기존 Viewport, RTV로 되돌리기
    gfx.context->OMSetRenderTargets(1, gfx.rtv.GetAddressOf(), gfx.dsv.Get());
    gfx.context->RSSetViewports(1, &currentViewport);
    
    return S_OK;
}

HRESULT InitShadow(Graphics& gfx, ShadowMap& shadowMap)
{
    shadowMap.shadowMapSize = 2048;   // 새 변수: 그림자 맵 해상도. 패스 1 뷰포트에도 다시 씀

    D3D11_TEXTURE2D_DESC sd{};
    sd.Width = shadowMap.shadowMapSize;
    sd.Height = shadowMap.shadowMapSize;
    sd.MipLevels = 1;
    sd.ArraySize = 1;
    sd.Format = DXGI_FORMAT_R32_TYPELESS;
    sd.SampleDesc.Count = 1;
    sd.Usage = D3D11_USAGE_DEFAULT;
    sd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = gfx.device->CreateTexture2D(&sd, nullptr, shadowMap.shadowTex.GetAddressOf());
    if (FAILED(hr)) return hr;
    
    D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
    dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    dsvDesc.Texture2D.MipSlice = 0;
    
    hr = gfx.device->CreateDepthStencilView(shadowMap.shadowTex.Get(), &dsvDesc, shadowMap.shadowDSV.GetAddressOf());
    if (FAILED(hr)) return hr;
    
    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = sd.MipLevels;
    srvDesc.Texture2D.MostDetailedMip = 0;
    
    hr = gfx.device->CreateShaderResourceView(shadowMap.shadowTex.Get(), &srvDesc, shadowMap.shadowSRV.GetAddressOf());
    if (FAILED(hr)) return hr;

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode              = D3D11_FILL_SOLID;
    rsDesc.CullMode              = D3D11_CULL_BACK;
    rsDesc.FrontCounterClockwise = FALSE;
    rsDesc.DepthClipEnable       = TRUE;
    rsDesc.DepthBias             = 0;
    rsDesc.SlopeScaledDepthBias = 1.0f;
    rsDesc.DepthBiasClamp        = 0.0f;
    
    hr = gfx.device->CreateRasterizerState(&rsDesc, shadowMap.shadowRS.GetAddressOf());
    if (FAILED(hr)) 
        return hr;
    
    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.BorderColor[0] = 1.0f;
    sampDesc.BorderColor[1] = 1.0f;
    sampDesc.BorderColor[2] = 1.0f;
    sampDesc.BorderColor[3] = 1.0f;
    sampDesc.MinLOD = D3D11_FLOAT32_MAX;
    
    hr = gfx.device->CreateSamplerState(&sampDesc, shadowMap.cmpSampler.GetAddressOf());
    if (FAILED(hr))
        return hr;
    gfx.context->PSSetSamplers(2, 1, shadowMap.cmpSampler.GetAddressOf());   // s2 = 그림자 비교용
    
    ShaderSet shadow;
    hr = CreateShaderSet(gfx.device.Get(), L"shadow.hlsl", shadow);
    if (FAILED(hr)) 
        return hr;
    shadowMap.shadowShaders = shadow;
    
    return S_OK;
}

// 정점 버퍼 ~ 셰이더 ~ 입력 레이아웃 생성 후 파이프라인에 바인딩
HRESULT SetUpMeshes(ID3D11Device* device, ID3D11DeviceContext* context, MeshResources& mesh)
{
    ComPtr<ID3DBlob> layoutBlob;
    ShaderSet phong;
    ShaderSet pbr;
    HRESULT hr = CreateShaderSet(device, L"pbr.hlsl", pbr, layoutBlob.GetAddressOf());
    if (FAILED(hr))
        return hr;
    mesh.pbr = pbr;
    
    hr = CreateShaderSet(device, L"phong.hlsl", phong);
    if (FAILED(hr))
        return hr;
    mesh.phong = phong;
    
    D3D11_INPUT_ELEMENT_DESC inputElementDesc[] =
    {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(Vertex, u), D3D11_INPUT_PER_VERTEX_DATA},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, nx), D3D11_INPUT_PER_VERTEX_DATA},
        { "TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, tx), D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    hr = device->CreateInputLayout(inputElementDesc, _countof(inputElementDesc), layoutBlob->GetBufferPointer(), layoutBlob->GetBufferSize(), mesh.inputLayout.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    UINT stride = sizeof(Vertex);
    UINT offset = 0;
    
    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode              = D3D11_FILL_SOLID;
    rsDesc.CullMode              = D3D11_CULL_BACK;
    rsDesc.FrontCounterClockwise = FALSE;
    rsDesc.DepthClipEnable       = TRUE;
    
    hr = device->CreateRasterizerState(&rsDesc, mesh.rasterizerState.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    int w = 0, h = 0, channels = 0;                                 // 이미지 크기와 원래 채널 수를 받을 자리
    unsigned char* data = stbi_load("texture.png", &w, &h, &channels, 4);  // 디코딩된 픽셀의 CPU 메모리 주소
    if (data == nullptr)
    {
        OutputDebugStringA(stbi_failure_reason());
        return E_FAIL;
    }
    
    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width            = w;
    texDesc.Height           = h;
    texDesc.MipLevels        = 1;
    texDesc.ArraySize        = 1;
    texDesc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage            = D3D11_USAGE_IMMUTABLE;
    texDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA texData{};
    texData.pSysMem     = data;
    texData.SysMemPitch = w * 4;     // 한 줄의 바이트 수 (RGBA 4바이트 × 가로 픽셀)
    
    hr = device->CreateTexture2D(&texDesc, &texData, mesh.texture.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    stbi_image_free(data);
    
    hr = device->CreateShaderResourceView(mesh.texture.Get(), nullptr, mesh.textureSRV.GetAddressOf()); 
    if (FAILED(hr))
        return hr;
    
    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;   // 가장 가까운 텍셀 그대로 (보간 없음)
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampDesc.MaxLOD   = D3D11_FLOAT32_MAX;
    
    hr = device->CreateSamplerState(&sampDesc, mesh.samplerState.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    int nw = 0, nh = 0, nch = 0;
    unsigned char* nData = stbi_load("normal.png", &nw, &nh, &nch, 4);
    if (nData == nullptr) { OutputDebugStringA(stbi_failure_reason()); return E_FAIL; }

    D3D11_TEXTURE2D_DESC nDesc{};
    nDesc.Width            = nw;
    nDesc.Height           = nh;
    nDesc.MipLevels        = 1;
    nDesc.ArraySize        = 1;
    nDesc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;   // ← _SRGB 아님
    nDesc.SampleDesc.Count = 1;
    nDesc.Usage            = D3D11_USAGE_IMMUTABLE;
    nDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA nInit{};
    nInit.pSysMem     = nData;
    nInit.SysMemPitch = nw * 4;

    hr = device->CreateTexture2D(&nDesc, &nInit, mesh.normalTexture.GetAddressOf());
    stbi_image_free(nData);          // GPU로 복사된 뒤라 CPU 쪽 픽셀은 해제해도 됨
    if (FAILED(hr)) 
        return hr;
    
    hr = device->CreateShaderResourceView(mesh.normalTexture.Get(), nullptr, mesh.normalTextureSRV.GetAddressOf());
    if (FAILED(hr)) return hr;
    
    context->IASetInputLayout(mesh.inputLayout.Get());
    context->IASetVertexBuffers(0, 1, mesh.mesh.vb.GetAddressOf(), &stride, &offset);
    context->IASetIndexBuffer(mesh.mesh.ib.Get(), DXGI_FORMAT_R16_UINT, 0);
    context->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->RSSetState(mesh.rasterizerState.Get());

    context->PSSetShaderResources(0, 1, mesh.textureSRV.GetAddressOf());
    context->PSSetShaderResources(1, 1, mesh.normalTextureSRV.GetAddressOf());   // t1
    context->PSSetSamplers(0, 1, mesh.samplerState.GetAddressOf());

    context->PSSetSamplers(1, 1, mesh.env.linearSampler.GetAddressOf());   // s1 = IBL용 선형
    context->PSSetShaderResources(2, 1, mesh.env.cubeSRV.GetAddressOf());   // t2
    context->PSSetShaderResources(3, 1, mesh.env.irrSRV.GetAddressOf());   // t3 = irradiance
    context->PSSetShaderResources(4, 1, mesh.env.prefSRV.GetAddressOf());   // t4 = prefiltered
    context->PSSetShaderResources(5, 1, mesh.env.brdfSRV.GetAddressOf());   // t5 = BRDF LUT
    return S_OK;
}

void CameraMovement(Camera& camera, POINT& lastMouse, float dt)
{
    const float speed = 2.0f;                // 초당 2 유닛
    XMVECTOR pos   = XMLoadFloat3(&camera.position);
    XMVECTOR fwd   = camera.Forward();
    XMVECTOR right = XMVector3Normalize(XMVector3Cross(XMVectorSet(0, 1, 0, 0), fwd));  // 왼손 좌표계에서 오른쪽 방향

    if (GetAsyncKeyState('W') & 0x8000) pos += fwd   * (speed * dt);
    if (GetAsyncKeyState('S') & 0x8000) pos -= fwd   * (speed * dt);
    if (GetAsyncKeyState('D') & 0x8000) pos += right * (speed * dt);
    if (GetAsyncKeyState('A') & 0x8000) pos -= right * (speed * dt);

    XMStoreFloat3(&camera.position, pos);
    
    POINT mouse;
    GetCursorPos(&mouse);
    if (GetAsyncKeyState(VK_RBUTTON) & 0x8000)
    {
        const float sensitivity = 0.0025f;   // 픽셀당 라디안
        camera.yaw   += (mouse.x - lastMouse.x) * sensitivity;
        camera.pitch -= (mouse.y - lastMouse.y) * sensitivity;   // 마우스를 내리면 아래를 봐요
        camera.pitch = XMMax(XMMin(camera.pitch,  XMConvertToRadians(89.0f)), XMConvertToRadians(-89.0f));
    }
    lastMouse = mouse;                       // 버튼 안 눌러도 매 프레임 갱신
}

XMMATRIX CalcLightTransform()
{
    XMVECTOR lightDir = XMVector3Normalize(XMVectorSet(-1.0f, -1.0f, 0.0f, 0)); // 빛이 "진행하는" 방향 (광원→물체)
    XMVECTOR target   = XMVectorSet(0, 0, 0, 1);                 // 장면 중심
    float    dist     = 20.0f;                                   // 중심에서 물러날 거리
    XMVECTOR eye      = target - lightDir * dist;                // 빛이 오는 쪽으로 물러남
    XMVECTOR up       = XMVectorSet(0, 1, 0, 0);
    float r = 8;
    XMMATRIX lightView = XMMatrixLookAtLH(eye, target, up);
    XMMATRIX lightProj = XMMatrixOrthographicLH(2 * r, 2 * r, dist - r, dist + r);
    XMMATRIX lightViewProj = lightView * lightProj;
    
    return lightViewProj;
}

template <typename T>
void UpdateCB(ID3D11DeviceContext* ctx, ID3D11Buffer* buf, const T& data)   // 상수 버퍼 내용 덮어쓰기
{
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx->Map(buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return;
    memcpy(m.pData, &data, sizeof(T));
    ctx->Unmap(buf, 0);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    HWND window = nullptr;
    HRESULT hr = CreateMainWindow(instance, showCommand, window);
    if (FAILED(hr))
        return 1;

    Graphics gfx;   // tri보다 먼저 선언 → 종료 시 tri가 먼저 해제되고 device는 마지막에 해제됨
    hr = InitD3D(window, gfx);
    if (FAILED(hr))
        return 1;
    
    Environment env;
    hr = InitEnvironment(gfx, env);
    if (FAILED(hr))
        return 1;
    
    MeshResources sphere;
    sphere.env = env;
    uint16_t stack = 16;
    uint16_t slice = 32;
    std::vector<Vertex> sphereVert;
    std::vector<uint16_t> sphereIdx;
    GenerateSphere(sphereVert, sphereIdx, stack, slice);
    hr = CreateMesh(gfx.device, sphereVert, sphereIdx, sphere.mesh);
    if (FAILED(hr)) return 1;
    hr = SetUpMeshes(gfx.device.Get(), gfx.context.Get(), sphere);
    if (FAILED(hr)) return 1;
    
    MeshResources cube;
    cube.env = env;
    std::vector<Vertex> cubeVert;
    std::vector<uint16_t> cubeIdx;
    GenerateCube(cubeVert, cubeIdx);
    hr = CreateMesh(gfx.device, cubeVert, cubeIdx, cube.mesh);
    if (FAILED(hr)) return 1;
    hr = SetUpMeshes(gfx.device.Get(), gfx.context.Get(), cube);
    if (FAILED(hr)) return 1;
    
    ComPtr<ID3D11Buffer> cbTransform;
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = sizeof(CBTransform);
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = gfx.device->CreateBuffer(&desc, nullptr, cbTransform.GetAddressOf());
    
    if (FAILED(hr))
        return hr;

    ComPtr<ID3D11Buffer> cbMaterial;                 // 재질 값을 담는 GPU 버퍼
    CBMaterial mat{ 0.0f, 0.5f, 1.0f, 1.0f};            // 초기 재질 (비금속, 중간 거칠기)
    
    D3D11_BUFFER_DESC matDesc{};
    matDesc.ByteWidth = sizeof(CBMaterial);
    matDesc.Usage = D3D11_USAGE_DYNAMIC;
    matDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    matDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    
    D3D11_SUBRESOURCE_DATA matData{};
    matData.pSysMem = &mat;
    hr = gfx.device->CreateBuffer(&matDesc, &matData, cbMaterial.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    gfx.context->VSSetConstantBuffers(0, 1, cbTransform.GetAddressOf()); // 슬롯 b0
    gfx.context->PSSetConstantBuffers(0, 1, cbTransform.GetAddressOf());  // PS도 b0(cameraPos)를 읽어요
    gfx.context->PSSetConstantBuffers(1, 1, cbMaterial.GetAddressOf());   // b1 = 재질
    
    Camera camera;
    
    MSG message{};
    bool isRunning = true;
    const auto startTime = std::chrono::steady_clock::now();   // 회전 각도 계산용 시작 시각
    float prevTime = 0.0f; // 이전 프레임의 totalTime
    POINT lastMouse {};
    GetCursorPos(&lastMouse);
    
    bool usePbr = false;                                  // 루프 밖: 지금 어느 쪽을 쓰는지 기억
    bool useSphere = false;
    bool useGrid = false;
    MeshResources curMesh = cube;
    
    ShadowMap shadowMap;
    hr = InitShadow(gfx, shadowMap);
    if (FAILED(hr))
        return hr;
    
    const XMMATRIX lightVP = CalcLightTransform();   // 광원 View*Proj
    
    // 새 변수: drawScene — "무엇을 그릴지"만 담은 람다. 패스 상태(RTV/DSV/뷰포트/셰이더)는 바깥에서 정함
    auto drawScene = [&](const XMMATRIX& viewProj)
    {
        UINT stride = sizeof(Vertex), offset = 0;

        // 1) 구 격자 (기존 코드에서 카메라 행렬 자리만 viewProj로)
        gfx.context->IASetVertexBuffers(0, 1, sphere.mesh.vb.GetAddressOf(), &stride, &offset);
        gfx.context->IASetIndexBuffer(sphere.mesh.ib.Get(), DXGI_FORMAT_R16_UINT, 0);

        const int N = 5;
        const float spacing = 1.2f;
        const float mid = (N - 1) * 0.5f;
        for (int row = 0; row < N; ++row)
            for (int col = 0; col < N; ++col)
            {
                CBMaterial m{ col / (float)(N - 1), 0.1f + 0.9f * row / (N - 1),
                              mat.useAlbedoTex, mat.useNormalMap };
                XMMATRIX w = XMMatrixTranslation((col - mid) * spacing, (mid - row) * spacing, 0.0f);

                CBTransform t;
                XMStoreFloat4x4(&t.wvp, w * viewProj);     // ← 바뀐 곳: 카메라 View*Proj 대신 인자
                XMStoreFloat4x4(&t.world, w);
                t.cameraPos = camera.position;
                XMStoreFloat4x4(&t.lightViewProj, lightVP);
                UpdateCB(gfx.context.Get(), cbTransform.Get(), t);
                UpdateCB(gfx.context.Get(), cbMaterial.Get(), m);
                gfx.context->DrawIndexed(sphere.mesh.indexCount, 0, 0);
            }

        // 2) 바닥 (새로 추가)
        gfx.context->IASetVertexBuffers(0, 1, cube.mesh.vb.GetAddressOf(), &stride, &offset);
        gfx.context->IASetIndexBuffer(cube.mesh.ib.Get(), DXGI_FORMAT_R16_UINT, 0);
        XMMATRIX floorW = XMMatrixScaling(8.0f, 0.2f, 8.0f) * XMMatrixTranslation(0.0f, -3.0f, 0.0f);   // -3.5 → -3.0
        CBMaterial floorMat{ 0.0f, 0.5f, mat.useAlbedoTex, mat.useNormalMap };   // 비금속, 중간 거칠기

        CBTransform ft;
        XMStoreFloat4x4(&ft.wvp, floorW * viewProj);
        XMStoreFloat4x4(&ft.world, floorW);
        ft.cameraPos = camera.position;
        XMStoreFloat4x4(&ft.lightViewProj, lightVP);
        UpdateCB(gfx.context.Get(), cbTransform.Get(), ft);
        UpdateCB(gfx.context.Get(), cbMaterial.Get(), floorMat);
        gfx.context->DrawIndexed(cube.mesh.indexCount, 0, 0);
    };
    
    while (isRunning)
    {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            if (message.message == WM_QUIT)
            {
                isRunning = false;
                break;
            }

            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        if (!isRunning)
            break;

        // 최소화 상태에서는 렌더링을 쉬어요.
        if (IsIconic(window))
        {
            WaitMessage();
            continue;
        }
        
        D3D11_VIEWPORT viewport{};
        viewport.TopLeftX = 0.0f;
        viewport.TopLeftY = 0.0f;
        viewport.MinDepth = 0.0f;     // 깊이 범위: 셰이더의 깊이 0~1을 깊이 버퍼에 0~1 그대로 기록 (가까울수록 0, 멀수록 1)
        viewport.MaxDepth = 1.0f;
        
        // [그림자 패스 맨 앞] — OMSetRenderTargets(0, nullptr, shadowDSV)보다 먼저
        ID3D11ShaderResourceView* nullSRV = nullptr;
        gfx.context->PSSetShaderResources(6, 1, &nullSRV);    // t6 해제
        gfx.context->OMSetRenderTargets(0, nullptr, shadowMap.shadowDSV.Get());
        gfx.context->ClearDepthStencilView(shadowMap.shadowDSV.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        
        viewport.Width = shadowMap.shadowMapSize;
        viewport.Height = shadowMap.shadowMapSize;
        gfx.context->RSSetViewports(1, &viewport);
        
        // 그림자 패스: 바깥에서 DSV·뷰포트·VS(shadow)·PS(nullptr)를 정한 뒤
        gfx.context->VSSetShader(shadowMap.shadowShaders.vs.Get(), nullptr, 0);
        gfx.context->RSSetState(shadowMap.shadowRS.Get());
        gfx.context->PSSetShader(nullptr, nullptr, 0);
        
        drawScene(lightVP);

        // 플립 방식의 Present 이후에는 다시 연결해 줍니다.
        ID3D11RenderTargetView* targets[] = { gfx.rtv.Get() };
        gfx.context->OMSetRenderTargets(1, targets, gfx.dsv.Get());
        gfx.context->OMSetDepthStencilState(gfx.depthStencilState.Get(), 0);
        gfx.context->PSSetShaderResources(6, 1, shadowMap.shadowSRV.GetAddressOf());   // t6 = 그림자 맵
        
        viewport.Width    = 1280.0f;
        viewport.Height   = 720.0f;
        gfx.context->RSSetViewports(1, &viewport);

        const bool spaceHeld = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;

        const float background[] = {
            spaceHeld ? 1.0f : 0.0f,
            spaceHeld ? 0.0f : 0.0f,
            spaceHeld ? 0.0f : 0.05f,
            1.0f
        };
        
        // 프로그램 시작 후 흐른 시간(초)
        const float totalTime = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime).count();
        const float dt = totalTime - prevTime;          // 이번 프레임에 흐른 시간(초)
        CameraMovement(camera, lastMouse, totalTime - prevTime);
        prevTime = totalTime;
        XMMATRIX world = XMMatrixRotationY(totalTime);
        CBTransform cb;
        XMStoreFloat4x4(&cb.wvp, world * camera.View() * camera.Projection());   // row-vector 방식이라 World → View → Projection 순서로 곱함
        XMStoreFloat4x4(&cb.world, world);
        cb.cameraPos = camera.position;   // camera는 루프에서 이미 쓰는 Camera 객체
        UpdateCB<CBTransform>(gfx.context.Get(), cbTransform.Get(), cb);

        gfx.context->ClearRenderTargetView(gfx.rtv.Get(), background);
        gfx.context->ClearDepthStencilView(gfx.dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        
        // 재질 조절 (↑↓ = metallic, ←→ = roughness)
        if (GetAsyncKeyState(VK_UP)    & 0x8000) mat.metallic  += 0.5f * dt;
        if (GetAsyncKeyState(VK_DOWN)  & 0x8000) mat.metallic  -= 0.5f * dt;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) mat.roughness += 0.5f * dt;
        if (GetAsyncKeyState(VK_LEFT)  & 0x8000) mat.roughness -= 0.5f * dt;
        mat.metallic = max(0, min(1, mat.metallic)); // 0~1로 제한 (카메라 pitch 제한 코드와 같은 방식)
        mat.roughness = max(0, min(1, mat.roughness));
        UpdateCB<CBMaterial>(gfx.context.Get(), cbMaterial.Get(), mat);
        
        // 지금 어떤 값인지 창 제목에 표시 (보고할 때 편해요)
        wchar_t title[128];
        swprintf_s(title, L"%s  metallic=%.2f  roughness=%.2f", usePbr ? L"PBR" : L"Phong", mat.metallic, mat.roughness);
        SetWindowTextW(window, title);
        
        LogPipelineState(gfx.context.Get());
        
        // 키 입력: 1/2 = Phong/PBR, 3/4/5 = 메시 선택
        if (GetAsyncKeyState('1') & 0x8000) usePbr = false;
        if (GetAsyncKeyState('2') & 0x8000) usePbr = true;
        if (GetAsyncKeyState('3') & 0x8000) { useGrid = false; useSphere = false; }
        if (GetAsyncKeyState('4') & 0x8000) { useGrid = false; useSphere = true;  }
        if (GetAsyncKeyState('5') & 0x8000) { useGrid = true; }
        
        const float useTex = (GetAsyncKeyState('T') & 0x8000) ? 0.0f : 1.0f;   // T를 누르고 있는 동안 알베도 텍스처 끔
        const float useNrm = (GetAsyncKeyState('N') & 0x8000) ? 0.0f : 1.0f;   // N을 누르고 있는 동안 노멀맵 끔
        mat.useAlbedoTex = useTex;  mat.useNormalMap = useNrm;
        
        const ShaderSet& cur = usePbr ? curMesh.pbr : curMesh.phong;  // 이번 프레임에 쓸 세트 (복사 아님, 참조)
        gfx.context->VSSetShader(cur.vs.Get(), nullptr, 0);
        gfx.context->RSSetState(sphere.rasterizerState.Get());
        gfx.context->PSSetShader(cur.ps.Get(), nullptr, 0);
        
        UINT stride = sizeof(Vertex), offset = 0;                 // 루프 안에서 새로 선언 (SetUpTriangle의 것과 별개 변수)
        if (useGrid)
        {
            drawScene(camera.View() * camera.Projection());
        }
        else
        {
            if (useSphere)
                curMesh = sphere;
            else
                curMesh = cube;
            gfx.context->IASetVertexBuffers(0, 1, curMesh.mesh.vb.GetAddressOf(), &stride, &offset);
            gfx.context->IASetIndexBuffer(curMesh.mesh.ib.Get(), DXGI_FORMAT_R16_UINT, 0);
            gfx.context->DrawIndexed(curMesh.mesh.indexCount, 0, 0);
        }
        
        hr = gfx.swapChain->Present(1, 0);
        if (FAILED(hr))
        {
            MessageBoxW(window, L"화면 표시 실패", L"오류", MB_OK);
            return 1;
        }
    }
    return 0;
}
