cbuffer CBTransform : register(b0)
{
    row_major float4x4 wvp;     // 그림자 패스에선 w * lightViewProj를 넣음
    row_major float4x4 world;
    float3 cameraPos;
    float  pad;
};

float4 VSMain(float3 pos : POSITION) : SV_Position
{
    return mul(float4(pos, 1.0f), wvp);
}

float4 PSMain() : SV_Target { return 0; }   // CreateShaderSet이 PSMain도 컴파일한다면 자리만 채움. 실제로는 연결 안 함