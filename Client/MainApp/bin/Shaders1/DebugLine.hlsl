// 8주차 디버그 선 (CRenderer::Add_DebugLine → Render_DebugLines). 정점 버퍼 없이 SV_VertexID 로 StructuredBuffer 를 읽는다
// 루트 시그니처는 CullDebugRS 재사용: slot 0 루트 상수 b0 (앞 16개 = ViewProj), slot 1 t0 선 정점
// 지금 쓰는 곳: 캐릭터 뼈 (F11). 깊이 테스트를 끄고 그려서 몸 안의 뼈도 보인다

struct DebugVertex          // Engine_Struct.h 의 DebugLineVertex 와 같아야 한다 (32B)
{
    float3 Pos;
    float  Pad;
    float4 Color;
};

cbuffer cbDebugLine : register(b0)
{
    float4x4 gViewProj;
};

StructuredBuffer<DebugVertex> gLines : register(t0);

struct VertexOut
{
    float4 PosH  : SV_POSITION;
    float4 Color : COLOR;
};

VertexOut VS(uint vertexID : SV_VertexID)
{
    const DebugVertex v = gLines[vertexID];
    VertexOut vout;
    vout.PosH = mul(float4(v.Pos, 1.f), gViewProj);
    vout.Color = v.Color;
    return vout;
}

float4 PS(VertexOut pin) : SV_Target
{
    return pin.Color;
}
