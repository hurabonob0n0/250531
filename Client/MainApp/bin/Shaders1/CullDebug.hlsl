// GPU 주도 렌더링 3단계 디버그: 컬링 경계 구와 고정한 절두체를 선으로 그린다 (CRenderer::Render_CullDebug, CullDebugRS / CullDebugPSO)
// 정점 버퍼 없음. 모드 0 = 인스턴스 하나당 구 하나(원 3개 x 선분 32개), 모드 1 = 고정한 카메라 절두체(모서리 12개)
// 색: 초록 = 이번 프레임 보임(그려짐), 빨강 = 잘림, 파랑 = Hi-Z 로 가려짐(8주차). 잘린 구는 컬링 카메라 밖이라 Q 키로 컬링 카메라를 고정하고 카메라를 옮겨야 보인다

struct CullInstance             // Engine_Struct.h 의 CullInstance 와 같아야 한다 (32B)
{
    float4 WorldSphere;
    uint   ObjectIndex;
    uint   ArgIndex;
    uint   VisibleBase;
    uint   DistanceRange;       // 풀 LOD 거리 (half 2개, 여기서는 안 씀)
};

cbuffer cbCullDebug : register(b0)     // 루트 상수 36개
{
    float4x4 gViewProj;                 // 지금 그리는 카메라
    float4x4 gFrozenInvViewProj;        // 컬링에 쓴(고정한) 카메라 ViewProj 의 역행렬
    uint     gFirst;                    // 메인 패스 컬링 입력의 첫 칸
    uint     gCount;
    uint     gMode;                     // 0 구, 1 절두체
    uint     gFlagBase;                 // 6주차: 결과 플래그 시작 칸 (동적 0, 정적 STATIC_FLAG_BASE)
};

StructuredBuffer<CullInstance> gInstances : register(t0);
StructuredBuffer<uint>         gCullFlags : register(t1);

static const uint  SEGMENTS = 32;
static const float TWO_PI = 6.28318530718f;

// 절두체 모서리 12개. 꼭짓점 번호 비트: 0 = x(+1), 1 = y(+1), 2 = z(먼 쪽)
static const uint2 FRUSTUM_EDGES[12] =
{
    uint2(0, 1), uint2(2, 3), uint2(0, 2), uint2(1, 3),     // 가까운 면
    uint2(4, 5), uint2(6, 7), uint2(4, 6), uint2(5, 7),     // 먼 면
    uint2(0, 4), uint2(1, 5), uint2(2, 6), uint2(3, 7)      // 옆 모서리
};

struct VertexOut
{
    float4 PosH  : SV_POSITION;
    float4 Color : COLOR;
};

VertexOut VS(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
    VertexOut vout;

    if (gMode == 1)
    {
        const uint2 edge = FRUSTUM_EDGES[vertexID / 2];
        const uint corner = (vertexID & 1) ? edge.y : edge.x;
        const float4 ndc = float4((corner & 1) ? 1.f : -1.f, (corner & 2) ? 1.f : -1.f, (corner & 4) ? 1.f : 0.f, 1.f);
        float4 posW = mul(ndc, gFrozenInvViewProj);
        posW /= posW.w;
        vout.PosH = mul(float4(posW.xyz, 1.f), gViewProj);
        vout.Color = float4(1.5f, 1.2f, 0.f, 1.f);     // 노랑
        return vout;
    }

    const uint index = gFirst + instanceID;
    const float4 sphere = gInstances[index].WorldSphere;
    if (sphere.w > 1e20f)                           // 경계 구를 모르는 인스턴스(항상 그림)는 안 그린다: 클립 공간 밖으로
    {
        vout.PosH = float4(0.f, 0.f, -1.f, 1.f);
        vout.Color = 0.f;
        return vout;
    }

    // 선분 리스트: 원 하나 = 선분 SEGMENTS 개 = 정점 SEGMENTS * 2 개
    const uint circle = vertexID / (SEGMENTS * 2);
    const uint local = vertexID % (SEGMENTS * 2);
    const uint seg = local / 2 + (local & 1);
    float s, c;
    sincos(seg * TWO_PI / SEGMENTS, s, c);
    const float3 dir = (circle == 0) ? float3(c, 0.f, s) : (circle == 1) ? float3(c, s, 0.f) : float3(0.f, c, s);

    vout.PosH = mul(float4(sphere.xyz + dir * sphere.w, 1.f), gViewProj);
    // 8주차: 2 = Hi-Z 로 가려짐 (파랑)
    const uint flag = gCullFlags[gFlagBase + index];
    vout.Color = (flag == 1) ? float4(0.f, 1.2f, 0.2f, 1.f) : (flag == 2) ? float4(0.2f, 0.5f, 1.8f, 1.f) : float4(1.5f, 0.1f, 0.1f, 1.f);
    return vout;
}

float4 PS(VertexOut pin) : SV_Target
{
    return pin.Color;
}
