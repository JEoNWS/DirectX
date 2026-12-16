#include "common.h"
#include "mesh.h"
#include "ShadowPass.h"
#include "Environment.h"
#include "Material.h"
#include "ForwardPass.h"
#include <stdio.h>
#include <chrono>

#define STB_IMAGE_IMPLEMENTATION
#include "PostProcess.h"
#include "GpuProfiler.h"
#include "stb_image.h"
#include "RenderPass.h"

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

#pragma comment(lib, "d3d11.lib")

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

// 구 하나당 데이터. HLSL의 StructuredBuffer 구조체와 바이트 배치가 같아야 함
struct InstanceData
{
    XMFLOAT4X4 world;      // 64바이트
    float      metallic;   // 4
    float      roughness;  // 4
    float      pad[2];     // 8 → 합계 80
};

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

// main.cpp 맨 위, WindowProc 앞
static UINT g_newW = 0, g_newH = 0;     // WM_SIZE로 받은 새 클라이언트 크기
static bool g_resizePending = false;    // "다음 프레임 전에 크기 바꿔라" 표시

// Windows calls this function when a message reaches our window.
LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam))
        return true;
    
    // 창 크기 변경
    if (message == WM_SIZE && wParam != SIZE_MINIMIZED && LOWORD(lParam) >= 2 && HIWORD(lParam) >= 2)
    {
        g_newW = LOWORD(lParam);
        g_newH = HIWORD(lParam);
        g_resizePending = true;
        return 0;
    }
    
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

HRESULT CreateBackBufferTargets(Graphics& gfx, UINT w, UINT h)
{
    HRESULT hr = gfx.swapChain->GetBuffer(0, IID_PPV_ARGS(gfx.backBuffer.tex.GetAddressOf()));
    if (FAILED(hr))
        return hr;
    
    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};                 // RTV를 어떤 포맷/차원으로 만들지 지정
    rtvDesc.Format        = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    
    hr = gfx.device->CreateRenderTargetView(gfx.backBuffer.tex.Get(), &rtvDesc, gfx.backBuffer.rtv.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    D3D11_RENDER_TARGET_VIEW_DESC uiRtvDesc{};                 // RTV를 어떤 포맷/차원으로 만들지 지정
    uiRtvDesc.Format        = DXGI_FORMAT_R8G8B8A8_UNORM;
    uiRtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    
    hr = gfx.device->CreateRenderTargetView(gfx.backBuffer.tex.Get(), &uiRtvDesc, gfx.uiRtv.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    gfx.backBuffer.width  = w;
    gfx.backBuffer.height = h;
    
    D3D11_TEXTURE2D_DESC depthDesc {};
    depthDesc.Width = w;
    depthDesc.Height = h;
    depthDesc.MipLevels = 1;
    depthDesc.ArraySize = 1;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    
    gfx.depth.width = w;
    gfx.depth.height = h;
    
    hr = gfx.device->CreateTexture2D(&depthDesc, nullptr, gfx.depth.tex.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    hr = gfx.device->CreateDepthStencilView(gfx.depth.tex.Get(), nullptr, gfx.depth.dsv.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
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
        D3D11_MESSAGE_ID hide[] = { D3D11_MESSAGE_ID_QUERY_BEGIN_ABANDONING_PREVIOUS_RESULTS, D3D11_MESSAGE_ID_QUERY_END_ABANDONING_PREVIOUS_RESULTS };
        D3D11_INFO_QUEUE_FILTER filter{};
        filter.DenyList.NumIDs  = _countof(hide);
        filter.DenyList.pIDList = hide;
        infoQueue->AddStorageFilterEntries(&filter);   // 이 ID만 무시, 나머지 WARNING은 계속 멈춤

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
    desc.BufferCount = 3;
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
    
    hr = CreateBackBufferTargets(gfx, 1280, 720);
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
    
    return S_OK;
}

HRESULT ResizeBackBuffer(Graphics& gfx, UINT w, UINT h)
{
    // 1. 컨텍스트에 걸린 RTV/DSV
    gfx.context->OMSetRenderTargets(0, nullptr, nullptr);
    
    // 2. gfx.rtv, gfx.dsv, gfx.depthStencil Reset
    gfx.backBuffer.tex.Reset();
    gfx.backBuffer.rtv.Reset();
    gfx.depth.dsv.Reset();
    gfx.depth.tex.Reset();
    gfx.uiRtv.Reset();
    
    // 3. swapChain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0)
    HRESULT hr = gfx.swapChain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr))
        return hr;
    
    // 4. CreateBackBufferTargets(gfx, w, h)
    hr = CreateBackBufferTargets(gfx, w, h);
    if (FAILED(hr))
        return hr;
    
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

// viewProj → 절두체 평면 6개 (DirectXMath는 행벡터라 '열'을 조합)
void ExtractFrustumPlanes(const XMMATRIX& viewProj, XMVECTOR planes[6])
{
    XMMATRIX t = XMMatrixTranspose(viewProj);   // 열을 행으로 꺼내 쓰기 쉽게
    planes[0] = t.r[3] + t.r[0];   // 왼
    planes[1] = t.r[3] - t.r[0];   // 오
    planes[2] = t.r[3] + t.r[1];   // 아래
    planes[3] = t.r[3] - t.r[1];   // 위
    planes[4] = t.r[2];            // 앞(near): D3D는 z가 0~w라서 이 한 줄
    planes[5] = t.r[3] - t.r[2];   // 뒤(far)
    for (int i = 0; i < 6; ++i)
        planes[i] = XMPlaneNormalize(planes[i]);   // 법선 길이 1 → dot 값이 실제 거리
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
    
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();          // ImGui 전체 상태(CPU 쪽) 생성
    ImGui::StyleColorsDark();
    ImGui_ImplWin32_Init(window);    // 창 연결
    ImGui_ImplDX11_Init(gfx.device.Get(), gfx.context.Get());   // 장치·컨텍스트 연결
    
    Environment env;
    hr = env.InitEnvironment(gfx);
    if (FAILED(hr))
        return 1;
    
    Mesh sphere;
    uint16_t stack = 16;
    uint16_t slice = 32;
    std::vector<Vertex> sphereVert;
    std::vector<uint16_t> sphereIdx;
    GenerateSphere(sphereVert, sphereIdx, stack, slice);
    hr = CreateMesh(gfx.device, sphereVert, sphereIdx, sphere);
    if (FAILED(hr)) return 1;

    Mesh sphereLod1;
    uint16_t stack1 = 8;
    uint16_t slice1 = 16;
    std::vector<Vertex> sphereLod1Vert;
    std::vector<uint16_t> sphereLod1Idx;
    GenerateSphere(sphereLod1Vert, sphereLod1Idx, stack1, slice1);
    hr = CreateMesh(gfx.device, sphereLod1Vert, sphereLod1Idx, sphereLod1);
    if (FAILED(hr)) return 1;
    
    Mesh sphereLod2;
    uint16_t stack2 = 4;
    uint16_t slice2 = 8;
    std::vector<Vertex> sphereLod2Vert;
    std::vector<uint16_t> sphereLod2Idx;
    GenerateSphere(sphereLod2Vert, sphereLod2Idx, stack2, slice2);
    hr = CreateMesh(gfx.device, sphereLod2Vert, sphereLod2Idx, sphereLod2);
    if (FAILED(hr)) return 1;    
    
    const Mesh* lodMeshes[3] = { &sphere, &sphereLod1, &sphereLod2 };
    
    Mesh cube;
    std::vector<Vertex> cubeVert;
    std::vector<uint16_t> cubeIdx;
    GenerateCube(cubeVert, cubeIdx);
    hr = CreateMesh(gfx.device, cubeVert, cubeIdx, cube);
    if (FAILED(hr)) return 1;

    ForwardPass forward;
    hr = forward.InitForward(gfx);
    if (FAILED(hr)) return 1;
    
    ShaderSet pbrInst;
    hr = CreateShaderSet(gfx.device.Get(), L"pbr_inst.hlsl", pbrInst);
    if (FAILED(hr)) return 1;
    ShaderSet shadowInst;
    hr = CreateShaderSet(gfx.device.Get(), L"shadow_inst.hlsl", shadowInst);
    if (FAILED(hr)) return 1;

    Material material;
    hr = material.InitMaterial(gfx, "texture.png", "normal.png");
    if (FAILED(hr)) return 1;

    // 루프에서 다시 바꾸지 않는 파이프라인 상태를 한 번 걸어 둠
    gfx.context->IASetInputLayout(forward.inputLayout.Get());
    gfx.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gfx.context->RSSetState(forward.rasterizerState.Get());
    material.Bind(gfx.context.Get());   // t0, t1, s0
    env.Bind(gfx.context.Get());        // s1, t2~t5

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
    
    const UINT kMaxInstances = 1600;               // 6키 장면의 최대 구 개수
    ComPtr<ID3D11Buffer> instanceBuffer;           // 인스턴스 데이터 배열을 담는 GPU 버퍼

    D3D11_BUFFER_DESC instDesc{};
    instDesc.ByteWidth           = sizeof(InstanceData) * kMaxInstances;
    instDesc.Usage               = D3D11_USAGE_DYNAMIC;               // 매 프레임 CPU가 덮어씀
    instDesc.BindFlags           = D3D11_BIND_SHADER_RESOURCE;        // 상수 버퍼가 아니라 SRV로 읽음
    instDesc.CPUAccessFlags      = D3D11_CPU_ACCESS_WRITE;
    instDesc.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;  // "구조체 배열 버퍼"라는 표시
    instDesc.StructureByteStride = sizeof(InstanceData);              // 원소 하나 크기 (80)

    hr = gfx.device->CreateBuffer(&instDesc, nullptr, instanceBuffer.GetAddressOf());
    if (FAILED(hr))
        return hr;

    ComPtr<ID3D11ShaderResourceView> instanceSRV;
    D3D11_SHADER_RESOURCE_VIEW_DESC instanceSRVDesc{};
    instanceSRVDesc.Format = DXGI_FORMAT_UNKNOWN;
    instanceSRVDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    instanceSRVDesc.Buffer.FirstElement = 0;
    instanceSRVDesc.Buffer.NumElements = kMaxInstances;
    
    hr = gfx.device->CreateShaderResourceView(instanceBuffer.Get(), &instanceSRVDesc, instanceSRV.GetAddressOf());
    if (FAILED(hr))
        return hr;
    
    std::vector<InstanceData> lodLists[3];          // LOD별 인스턴스 목록 (CPU 메모리)
    for (auto& list : lodLists) list.reserve(kMaxInstances);   // 미리 공간 확보 → 매 프레임 재할당 방지
    
    struct CBInstance
    {
        UINT instanceOffset;
        UINT pad[3];
    };
    CBInstance cbInst{};
    ComPtr<ID3D11Buffer> cbInstance;
    
    D3D11_BUFFER_DESC cbInstanceDesc{};
    cbInstanceDesc.ByteWidth = sizeof(CBInstance);
    cbInstanceDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbInstanceDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbInstanceDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    
    D3D11_SUBRESOURCE_DATA cbInstanceData{};
    cbInstanceData.pSysMem = &cbInst;
    hr = gfx.device->CreateBuffer(&cbInstanceDesc, &cbInstanceData, cbInstance.GetAddressOf());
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
    float avgFrameMs = 0.0f;   // CPU 기준 평균 프레임 시간 (순간 fps보다 안정적)
    float avgCpuMs = 0.0f;
    float avgPresentMs = 0.0f;
    POINT lastMouse {};
    GetCursorPos(&lastMouse);
    
    bool usePbr = false;                                  // 루프 밖: 지금 어느 쪽을 쓰는지 기억
    bool useAlbedoTex = true;
    bool useNormalMap = true;
    int toneMode = 0;
    int sceneMode = 0;
    bool useCulling = false;
    bool useInstancing = false;
    bool useLod = true;
    bool useFxaa = true;
    bool useMsaa = true;
    
    int drawCalls = 0;
    int triangles = 0;
    const Mesh* curMesh = &cube;                          // 복사 대신 가리키기만 함
    
    ShadowPass shadowMap;
    hr = shadowMap.InitShadow(gfx);
    if (FAILED(hr))
        return hr;
    
    const XMMATRIX lightVP = CalcLightTransform();   // 광원 View*Proj
    
    // drawScene — "무엇을 그릴지"만 담은 람다. 패스 상태(RTV/DSV/뷰포트/셰이더)는 바깥에서 정함
    auto drawScene = [&](const XMMATRIX& viewProj, const bool& isCullingOn, const bool& useInstancing, const ShaderSet& normalSet, const ShaderSet& instSet, bool isShadow)
    {
        XMVECTOR plane[6];
        ExtractFrustumPlanes(viewProj, plane);
        UINT stride = sizeof(Vertex), offset = 0;

        int N = 5;
        float spacing = 1.2f;
        if (sceneMode == 3)
        {
            N = 40;
            spacing = 1.25f;
        }
        const float mid = (N - 1) * 0.5f;
        
        // 구 격자 (기존 코드에서 카메라 행렬 자리만 viewProj로)
        gfx.context->IASetVertexBuffers(0, 1, sphere.vb.GetAddressOf(), &stride, &offset);
        gfx.context->IASetIndexBuffer(sphere.ib.Get(), DXGI_FORMAT_R16_UINT, 0);
        
        if (useInstancing)
        {
            for (auto& list : lodLists) list.clear();
            for (int row = 0; row < N; ++row)
                for (int col = 0; col < N; ++col)
                {
                    // (기존과 같음) pos 계산 → 컬링 검사 → 탈락이면 continue
                    CBMaterial m{ col / (float)(N - 1), 0.1f + 0.9f * row / (N - 1),
                                  mat.useAlbedoTex, mat.useNormalMap };

                    float x = (col - mid) * spacing;
                    float y = (mid - row) * spacing;
                    XMFLOAT3 pos = sceneMode == 3 ? XMFLOAT3(x, -2.0f, y) : XMFLOAT3(x, y, 0.0f);

                    if (isCullingOn)
                    {
                        bool isCulled = false;
                        float radius = 0.5f;
                        XMVECTOR center = XMVectorSet(pos.x, pos.y, pos.z, 1.0f);
                        for (auto xmvector : plane)
                        {
                            XMVECTOR dot = XMPlaneDotCoord(xmvector, center);
                            if (XMVectorGetX(dot) < -radius)
                            {
                                isCulled = true;
                                break;   
                            }
                        }
                        if (isCulled)
                            continue;
                    }
                    
                    // inst[count]에 world·metallic·roughness 쓰고 count 증가
                    InstanceData d{};
                    d.metallic  = m.metallic;
                    d.roughness = m.roughness;
                    XMMATRIX w = XMMatrixTranslation(pos.x, pos.y, pos.z);
                    XMStoreFloat4x4(&d.world, w);
                    float dx = camera.position.x - pos.x, dy = camera.position.y - pos.y, dz = camera.position.z - pos.z;
                    float dist = dx * dx + dy * dy + dz * dz;
                    if (!useLod || dist < 8 * 8)        // LOD 끄면 무조건 LOD0
                        lodLists[0].push_back(d);
                    else if (dist < 16 * 16)
                        lodLists[1].push_back(d);
                    else
                        lodLists[2].push_back(d);
                }

            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(gfx.context->Map(instanceBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
                return;
            InstanceData* dst = static_cast<InstanceData*>(mapped.pData);

            UINT offsets[3];        // LOD i가 버퍼에서 시작하는 칸 번호
            UINT total = 0;         // 지금까지 복사한 개수
            for (int i = 0; i < 3; ++i)
            {
                offsets[i] = total;
                memcpy(dst + total, lodLists[i].data(), lodLists[i].size() * sizeof(InstanceData));   // 쓰기만 함
                total += (UINT)lodLists[i].size();
            }
            gfx.context->Unmap(instanceBuffer.Get(), 0);
            gfx.context->VSSetConstantBuffers(5, 1, cbInstance.GetAddressOf());
            
            gfx.context->VSSetShader(instSet.vs.Get(), nullptr, 0);
            gfx.context->PSSetShader(isShadow ? nullptr : instSet.ps.Get(), nullptr, 0);
            gfx.context->VSSetShaderResources(9, 1, instanceSRV.GetAddressOf());    // VS t9 = 인스턴스 버퍼
            
            for (int i = 0; i < 3; ++i)
            {
                UINT count = (UINT)lodLists[i].size();
                if (count == 0) continue;
                
                gfx.context->IASetVertexBuffers(0, 1, lodMeshes[i]->vb.GetAddressOf(), &stride, &offset);
                gfx.context->IASetIndexBuffer(lodMeshes[i]->ib.Get(), DXGI_FORMAT_R16_UINT, 0);
                
                CBTransform t{};
                // 상수 버퍼: 인스턴싱 경로에서는 wvp 칸에 viewProj만 넣음 (world는 셰이더가 버퍼에서 읽어 곱함)
                XMStoreFloat4x4(&t.wvp, viewProj);
                t.cameraPos = camera.position;
                XMStoreFloat4x4(&t.lightViewProj, lightVP);
                UpdateCB(gfx.context.Get(), cbTransform.Get(), t);
                
                cbInst.instanceOffset = offsets[i];                       // LOD i의 시작 칸
                UpdateCB(gfx.context.Get(), cbInstance.Get(), cbInst);
                
                gfx.context->DrawIndexedInstanced(lodMeshes[i]->indexCount, count, 0, 0, 0);
                
                ++drawCalls;
                triangles += lodMeshes[i]->indexCount / 3 * count;
            }
            
            // 되돌리기: 아래 바닥은 기존 셰이더로 그려야 함
            gfx.context->VSSetShader(normalSet.vs.Get(), nullptr, 0);
            gfx.context->PSSetShader(isShadow ? nullptr : normalSet.ps.Get(), nullptr, 0);
        }
        else
        {
            // 기존 구 루프 그대로            
            for (int row = 0; row < N; ++row)
                for (int col = 0; col < N; ++col)
                {
                    CBMaterial m{ col / (float)(N - 1), 0.1f + 0.9f * row / (N - 1),
                                  mat.useAlbedoTex, mat.useNormalMap };

                    float x = (col - mid) * spacing;
                    float y = (mid - row) * spacing;
                    XMFLOAT3 pos = sceneMode == 3 ? XMFLOAT3(x, -2.0f, y) : XMFLOAT3(x, y, 0.0f);

                    if (isCullingOn)
                    {
                        bool isCulled = false;
                        float radius = 0.5f;
                        XMVECTOR center = XMVectorSet(pos.x, pos.y, pos.z, 1.0f);
                        for (auto xmvector : plane)
                        {
                            XMVECTOR dot = XMPlaneDotCoord(xmvector, center);
                            if (XMVectorGetX(dot) < -radius)
                            {
                                isCulled = true;
                                break;   
                            }
                        }
                        if (isCulled)
                            continue;
                    }
                    
                    XMMATRIX w = XMMatrixTranslation(pos.x, pos.y, pos.z);
                    
                    CBTransform t;
                    XMStoreFloat4x4(&t.wvp, w * viewProj);     // ← 바뀐 곳: 카메라 View*Proj 대신 인자
                    XMStoreFloat4x4(&t.world, w);
                    t.cameraPos = camera.position;
                    XMStoreFloat4x4(&t.lightViewProj, lightVP);
                    UpdateCB(gfx.context.Get(), cbTransform.Get(), t);
                    UpdateCB(gfx.context.Get(), cbMaterial.Get(), m);
                    gfx.context->DrawIndexed(sphere.indexCount, 0, 0);
                    ++drawCalls;
                    triangles += sphere.indexCount / 3;
                }
        }

        // 2) 바닥 (새로 추가)
        gfx.context->IASetVertexBuffers(0, 1, cube.vb.GetAddressOf(), &stride, &offset);
        gfx.context->IASetIndexBuffer(cube.ib.Get(), DXGI_FORMAT_R16_UINT, 0);
        XMMATRIX floorW = XMMatrixScaling(8.0f, 0.2f, 8.0f) * XMMatrixTranslation(0.0f, -3.0f, 0.0f);   // -3.5 → -3.0
        CBMaterial floorMat{ 0.0f, 0.5f, mat.useAlbedoTex, mat.useNormalMap };   // 비금속, 중간 거칠기

        CBTransform ft;
        XMStoreFloat4x4(&ft.wvp, floorW * viewProj);
        XMStoreFloat4x4(&ft.world, floorW);
        ft.cameraPos = camera.position;
        XMStoreFloat4x4(&ft.lightViewProj, lightVP);
        UpdateCB(gfx.context.Get(), cbTransform.Get(), ft);
        UpdateCB(gfx.context.Get(), cbMaterial.Get(), floorMat);
        gfx.context->DrawIndexed(cube.indexCount, 0, 0);
        ++drawCalls;
        triangles += cube.indexCount / 3;
    };
    
    HdrPass hdr;
    hr = hdr.InitHdr(gfx);
    if (FAILED(hr))
        return hr;
        
    hr = hdr.OnResize(gfx, 1280, 720);
    if (FAILED(hr))
        return hr;
    
    CBPost cbPost {1.0f, 0.0f, 1.0f};
    
    BloomPass bloom;
    hr = bloom.InitBloom(gfx);
    if (FAILED(hr))
        return hr;
        
    hr = bloom.OnResize(gfx, 1280, 720);
    if (FAILED(hr))
        return hr;
    
    FxaaPass fxaa;
    hr = fxaa.InitFxaa(gfx);
    if (FAILED(hr))
        return hr;
        
    hr = fxaa.OnResize(gfx, 1280, 720);
    if (FAILED(hr))
        return hr;
    
    MsaaPass msaa;
    hr = msaa.InitMsaa(gfx);
    if (FAILED(hr))
        return hr;
        
    hr = msaa.OnResize(gfx, 1280, 720);
    if (FAILED(hr))
        return hr;
    
    GpuProfiler gpuProfiler;
    hr = gpuProfiler.Init(gfx.device.Get());
    if (FAILED(hr))
        return hr;

    PassRunner runner;

    float screenW = 1280.0f;
    float screenH = 720.0f;
    bool isShowUI = true;
    
    while (isRunning)
    {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))    // 큐에서 메시지 하나 꺼냄
        {
            if (message.message == WM_QUIT)
            {
                isRunning = false;
                break;
            }

            TranslateMessage(&message); // 키 입력 → 문자 메시지로 변환 (보조)
            DispatchMessageW(&message); // 이 메시지의 창에 등록된 WindowProc을 호출
        }
        if (g_resizePending)
        {
            hr = ResizeBackBuffer(gfx, g_newW, g_newH);
            if (FAILED(hr))
                return hr;
            hr = hdr.OnResize(gfx, g_newW, g_newH);
            if (FAILED(hr))
                return hr;
            hr = bloom.OnResize(gfx, g_newW, g_newH);
            if (FAILED(hr))
                return hr;
            hr = fxaa.OnResize(gfx, g_newW, g_newH);
            if (FAILED(hr))
                return hr;
            hr = msaa.OnResize(gfx, g_newW, g_newH);
            if (FAILED(hr))
                return hr;
            
            camera.aspect = (float)g_newW / g_newH;
            screenW = (float)g_newW;
            screenH = (float)g_newH;
            g_resizePending = false;
        }

        if (!isRunning)
            break;

        // 최소화 상태에서는 렌더링을 쉬어요.
        if (IsIconic(window))
        {
            WaitMessage();
            continue;
        }
        
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) isShowUI = !isShowUI;   // false = 꾹 눌러도 반복 안 함
        if (isShowUI)
        {
            ImGui::Begin("Renderer");                 // 창 시작 (제목 = 창 ID)

            if (ImGui::CollapsingHeader("Main"))
            {
                ImGui::Checkbox("Pbr", &usePbr);
                ImGui::Checkbox("Texture", &useAlbedoTex);
                ImGui::Checkbox("Normal", &useNormalMap);
                ImGui::SliderFloat("Exposure", &cbPost.exposure, 0.1f, 5.0f);
                ImGui::Checkbox("MSAA", &useMsaa);
                ImGui::RadioButton("Clip",     &toneMode, 0); ImGui::SameLine();   // SameLine = 다음 위젯을 같은 줄에
                ImGui::RadioButton("Reinhard", &toneMode, 1); ImGui::SameLine();
                ImGui::RadioButton("ACES",     &toneMode, 2);
                ImGui::Checkbox("Lod", &useLod);
                ImGui::RadioButton("Cube", &sceneMode, 0); ImGui::SameLine();
                ImGui::RadioButton("Sphere", &sceneMode, 1); ImGui::SameLine();
                ImGui::RadioButton("Grid", &sceneMode, 2); ImGui::SameLine();
                ImGui::RadioButton("Stress", &sceneMode, 3);
                
                if (usePbr)
                {
                    ImGui::SliderFloat("Metalic", &mat.metallic, 0.0f, 1.0f);
                    ImGui::SliderFloat("Roughness", &mat.roughness, 0.0f, 1.0f);
                }
            }
            if (ImGui::CollapsingHeader("Post"))      // 접었다 펴는 구역
            {
                ImGui::Checkbox("FXAA", &useFxaa);
                ImGui::SliderFloat("BloomStrength", &cbPost.bloomStrength, 0.0f, 1.0f);
                ImGui::Checkbox("Culling", &useCulling);
                ImGui::Checkbox("Instancing", &useInstancing);
            }

            ImGui::End();                              // Begin과 반드시 짝
        }
        
        ImGuiIO& io = ImGui::GetIO();   // CreateContext가 만든 ImGui 전역 입력 상태의 참조
        
        drawCalls = 0;
        triangles = 0;
        
        auto tCpuStart = std::chrono::high_resolution_clock::now();
        gpuProfiler.BeginFrame(gfx.context.Get());
        gpuProfiler.Mark(gfx.context.Get(), 0);
        
        // [그림자 패스 맨 앞] — OMSetRenderTargets(0, nullptr, shadowDSV)보다 먼저
        PassDesc shadow;
        shadow.name = "Shadow";
        shadow.depth = &shadowMap.depth;
        shadow.depthLoad = LoadAction::Clear;
        
        runner.BeginPass(gfx.context.Get(), shadow);
        
        // 그림자 패스: 바깥에서 DSV·뷰포트·VS(shadow)·PS(nullptr)를 정한 뒤
        gfx.context->VSSetShader(shadowMap.shadowShaders.vs.Get(), nullptr, 0);
        gfx.context->RSSetState(shadowMap.shadowRS.Get());
        gfx.context->PSSetShader(nullptr, nullptr, 0);
        
        drawScene(lightVP, useCulling, useInstancing, shadowMap.shadowShaders, shadowInst, true);
        
        runner.EndPass(gfx.context.Get(), shadow);
        gpuProfiler.Mark(gfx.context.Get(), 1);   // 그림자 패스 끝

        const float background[] = {0.0f, 0.0f, 0.05f, 1.0f};

        // 프로그램 시작 후 흐른 시간(초)
        const float totalTime = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime).count();
        const float dt = totalTime - prevTime;          // 이번 프레임에 흐른 시간(초)
        avgFrameMs = avgFrameMs * 0.95f + dt * 1000.0f * 0.05f;
        prevTime = totalTime;
        if (!io.WantCaptureMouse && !io.WantCaptureKeyboard)
        {
            CameraMovement(camera, lastMouse, dt);
        }
        XMMATRIX world = XMMatrixRotationY(totalTime);
        CBTransform cb;
        XMStoreFloat4x4(&cb.wvp, world * camera.View() * camera.Projection());   // row-vector 방식이라 World → View → Projection 순서로 곱함
        XMStoreFloat4x4(&cb.world, world);
        cb.cameraPos = camera.position;   // camera는 루프에서 이미 쓰는 Camera 객체
        UpdateCB<CBTransform>(gfx.context.Get(), cbTransform.Get(), cb);
        
        cbPost.mode = static_cast<float>(toneMode);
        UpdateCB(gfx.context.Get(), hdr.cbPost.Get(), cbPost);
        
        mat.metallic = max(0, min(1, mat.metallic)); // 0~1로 제한 (카메라 pitch 제한 코드와 같은 방식)
        mat.roughness = max(0, min(1, mat.roughness));
        mat.useAlbedoTex = useAlbedoTex;  
        mat.useNormalMap = useNormalMap;
        UpdateCB<CBMaterial>(gfx.context.Get(), cbMaterial.Get(), mat);
        
        // 메인 패스
        PassDesc mainPass;
        mainPass.name      = "Main";
        mainPass.reads     = { {6, shadowMap.depth.srv.Get()} };          // t6 = 그림자 맵
        mainPass.writes    = { useMsaa ? &msaa.color : &hdr.rt };
        mainPass.depth     = useMsaa ? &msaa.depth : &gfx.depth;
        mainPass.colorLoad = LoadAction::Clear;
        mainPass.depthLoad = LoadAction::Clear;
        for (int i = 0; i < 4; ++i)
        {
            mainPass.clearColor[i] = background[i];
        }
        runner.BeginPass(gfx.context.Get(), mainPass);
        
        const ShaderSet& cur = usePbr ? forward.pbr : forward.phong;  // 이번 프레임에 쓸 세트 (복사 아님, 참조)
        gfx.context->VSSetShader(cur.vs.Get(), nullptr, 0);
        gfx.context->RSSetState(forward.rasterizerState.Get());
        gfx.context->PSSetShader(cur.ps.Get(), nullptr, 0);
        gfx.context->OMSetDepthStencilState(gfx.depthStencilState.Get(), 0);
        
        UINT stride = sizeof(Vertex), offset = 0;                 // 루프 안에서 새로 선언 (SetUpTriangle의 것과 별개 변수)
        if (sceneMode >= 2)
        {
            drawScene(camera.View() * camera.Projection(), useCulling, useInstancing, cur, pbrInst, false);
        }
        else
        {
            curMesh = sceneMode == 1 ? &sphere : &cube;
            gfx.context->IASetVertexBuffers(0, 1, curMesh->vb.GetAddressOf(), &stride, &offset);
            gfx.context->IASetIndexBuffer(curMesh->ib.Get(), DXGI_FORMAT_R16_UINT, 0);
            gfx.context->DrawIndexed(curMesh->indexCount, 0, 0);
            ++drawCalls;
            triangles += curMesh->indexCount / 3;
        }
        runner.EndPass(gfx.context.Get(), mainPass);
        
        gpuProfiler.Mark(gfx.context.Get(), 2);
        
        if (useMsaa)
            gfx.context->ResolveSubresource(hdr.rt.tex.Get(), 0, msaa.color.tex.Get(), 0, DXGI_FORMAT_R16G16B16A16_FLOAT);

        gpuProfiler.Mark(gfx.context.Get(), 3);

        // 매 프레임 PassDesc 구성 — 리사이즈로 SRV/RTV가 다시 만들어져도 항상 최신 포인터를 씀
        PassDesc bright;
        bright.name   = "Bright";
        bright.reads  = { {6, hdr.rt.srv.Get()} };
        bright.writes = { &bloom.a };

        PassDesc horizontalBlur;
        horizontalBlur.name   = "HorizontalBlur";
        horizontalBlur.reads  = { {7, bloom.a.srv.Get()} };
        horizontalBlur.writes = { &bloom.b };

        PassDesc verticalBlur;
        verticalBlur.name   = "VerticalBlur";
        verticalBlur.reads  = { {7, bloom.b.srv.Get()} };
        verticalBlur.writes = { &bloom.a };

        PassDesc toneMap;
        toneMap.name   = "ToneMap";
        toneMap.reads  = { {6, hdr.rt.srv.Get()}, {7, bloom.a.srv.Get()} };
        toneMap.writes = { &fxaa.ldr };

        PassDesc fxaaPass;
        fxaaPass.name   = "FxaaPass";
        fxaaPass.reads  = { {8, fxaa.ldr.srv.Get()} };
        fxaaPass.writes = { &gfx.backBuffer };

        // ── bright pass ──
        gfx.context->VSSetShader(bloom.bright.vs.Get(), nullptr, 0);
        gfx.context->PSSetShader(bloom.bright.ps.Get(), nullptr, 0);
        runner.BeginPass(gfx.context.Get(), bright);
        gfx.context->Draw(3, 0);
        runner.EndPass(gfx.context.Get(), bright);

        // ── 블러 공통 (가로·세로 둘 다 같음) ──
        gfx.context->VSSetShader(bloom.blur.vs.Get(), nullptr, 0);
        gfx.context->PSSetShader(bloom.blur.ps.Get(), nullptr, 0);
        gfx.context->PSSetConstantBuffers(3, 1, bloom.cbBlur.GetAddressOf());   // b3

        CBBlur cbBlur{};   // 이번 패스 방향 (CPU 쪽 값)

        // ── 블러 가로: a 읽기 → b 쓰기 ──
        cbBlur.texelDir = { 1.0f / bloom.a.width, 0.0f };
        UpdateCB(gfx.context.Get(), bloom.cbBlur.Get(), cbBlur);
        runner.BeginPass(gfx.context.Get(), horizontalBlur);
        gfx.context->Draw(3, 0);
        runner.EndPass(gfx.context.Get(), horizontalBlur);

        // ── 블러 세로: b 읽기 → a 쓰기 ──
        cbBlur.texelDir = { 0.0f, 1.0f / bloom.a.height };
        UpdateCB(gfx.context.Get(), bloom.cbBlur.Get(), cbBlur);
        runner.BeginPass(gfx.context.Get(), verticalBlur);
        gfx.context->Draw(3, 0);
        runner.EndPass(gfx.context.Get(), verticalBlur);

        gpuProfiler.Mark(gfx.context.Get(), 4);
        
        // ── 톤 매핑 ──
        gfx.context->PSSetConstantBuffers(2, 1, hdr.cbPost.GetAddressOf());
        gfx.context->VSSetShader(hdr.tonemap.vs.Get(), nullptr, 0);
        gfx.context->PSSetShader(hdr.tonemap.ps.Get(), nullptr, 0);
        runner.BeginPass(gfx.context.Get(), toneMap);
        gfx.context->Draw(3, 0);
        runner.EndPass(gfx.context.Get(), toneMap);
        
        gpuProfiler.Mark(gfx.context.Get(), 5);
        
        // FXAA
        fxaa.data.enabled = useFxaa;
        UpdateCB(gfx.context.Get(), fxaa.cbFxaa.Get(), fxaa.data);
        gfx.context->PSSetConstantBuffers(4, 1, fxaa.cbFxaa.GetAddressOf());
        
        gfx.context->VSSetShader(fxaa.fxaa.vs.Get(), nullptr, 0);
        gfx.context->PSSetShader(fxaa.fxaa.ps.Get(), nullptr, 0);
        runner.BeginPass(gfx.context.Get(), fxaaPass);
        gfx.context->Draw(3, 0);
        runner.EndPass(gfx.context.Get(), fxaaPass);
        
        gpuProfiler.Mark(gfx.context.Get(), 6);   // fxaa 끝
        gpuProfiler.EndFrame(gfx.context.Get());   // disjoint 닫고 4프레임 전 결과 읽기

        // UI용 RTV를 OM에 연결
        gfx.context->OMSetRenderTargets(1, gfx.uiRtv.GetAddressOf(), nullptr);
        ImGui::Render();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        
        // 지금 어떤 값인지 창 제목에 표시 (보고할 때 편해요)
        wchar_t title[320];
        float total = gpuProfiler.avgMs[0] + gpuProfiler.avgMs[1] + gpuProfiler.avgMs[2] + gpuProfiler.avgMs[3] + gpuProfiler.avgMs[4] + gpuProfiler.avgMs[5];
        swprintf_s(title, L"avg %.2fms cpu %.2f present %.2f | shadow %.2f  main %.2f  resolve %.2f bloom %.2f  tone %.2f  fxaa %.2f  | total %.2f ms | drawCalls %d tri %d",
            avgFrameMs, avgCpuMs, avgPresentMs, gpuProfiler.avgMs[0], gpuProfiler.avgMs[1], gpuProfiler.avgMs[2], gpuProfiler.avgMs[3], gpuProfiler.avgMs[4], gpuProfiler.avgMs[5], total, drawCalls, triangles);
        SetWindowTextW(window, title);
        
        auto tPresentStart = std::chrono::steady_clock::now();
        hr = gfx.swapChain->Present(0, 0);
        auto tPresentEnd = std::chrono::steady_clock::now();
        float cpuMs = std::chrono::duration<float, std::milli>(tPresentStart - tCpuStart).count();
        float ms = std::chrono::duration<float, std::milli>(tPresentEnd - tPresentStart).count();
        avgCpuMs = avgCpuMs * 0.95f + cpuMs * 0.05f;
        avgPresentMs = avgPresentMs * 0.95f + ms * 0.05f;
        
        if (FAILED(hr))
        {
            MessageBoxW(window, L"화면 표시 실패", L"오류", MB_OK);
            return 1;
        }
    }
    
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    
    return 0;
}
