// 6주차 풀숲: 풀 눌림 맵 (CRenderer::Dispatch_GrassTrample, TrampleRS / TramplePSO)
// 월드 xz 격자 한 칸 = 텍셀 하나 = float4 (xy 눕는 방향, z 눌린 정도 0~1, w 안 씀).
// 매 프레임 텍셀마다
//   (1) 눌린 정도를 시간만큼 회복 (z -= dt / 회복 시간)
//   (2) 탱크 차체 사각형 안이면 다시 누른다: 궤도 밑은 1 (완전히 눕힘), 궤도 사이(차체 바닥)는 0.55
// 풀 VS(Default.hlsl GRASS)가 덤불 뿌리 위치의 텍셀을 읽어 풀잎을 그 방향으로 눕힌다.
// 버퍼 하나를 모든 프레임이 이어 쓴다 (지난 프레임 결과 위에 회복·누르기). 그래서 탱크가 지나간 자국이 남았다가 천천히 사라진다

struct GrassStamper     // Engine_Struct.h 의 GrassStamper 와 같아야 한다 (32B)
{
    float2 Position;    // 차체 사각형 중심 (월드 xz)
    float2 Forward;     // 차체 앞 방향 (단위)
    float  HalfLength;
    float  HalfWidth;
    float  TrackWidth;
    float  MoveSign;    // +1 전진, -1 후진, 0 정지
};

cbuffer cbTrample : register(b0)    // 루트 상수 8개
{
    float2 gOrigin;         // 맵이 덮는 정사각형의 (최소 x, 최소 z)
    float  gTexel;          // 텍셀 하나 (m)
    uint   gWidth;          // 한 변 텍셀 수
    float  gDeltaTime;
    float  gRecoverRate;    // 1 / 회복 시간
    uint   gStamperCount;
    uint   gReset;          // 1 = 처음: 0 으로 채운다
};

StructuredBuffer<GrassStamper> gStampers : register(t0);
RWStructuredBuffer<float4>     gTrample  : register(u0);

[numthreads(8, 8, 1)]
void CS(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gWidth || id.y >= gWidth)
        return;

    const uint index = id.y * gWidth + id.x;
    float4 t = (gReset != 0) ? float4(0.f, 0.f, 0.f, 0.f) : gTrample[index];

    // (1) 회복
    t.z = max(t.z - gDeltaTime * gRecoverRate, 0.f);

    // (2) 누르기
    const float2 p = gOrigin + (float2(id.xy) + 0.5f) * gTexel;     // 이 텍셀 중심 (월드 xz)
    for (uint i = 0; i < gStamperCount; ++i)
    {
        const GrassStamper s = gStampers[i];
        const float2 d = p - s.Position;
        const float  along = dot(d, s.Forward);
        const float2 right = float2(s.Forward.y, -s.Forward.x);
        const float  side = dot(d, right);
        if (abs(along) > s.HalfLength || abs(side) > s.HalfWidth)
            continue;

        // 궤도 밑 = 완전히 눕는다. 궤도 사이는 차체 바닥이 풀 윗부분만 누른다
        const bool  onTrack = abs(side) >= s.HalfWidth - s.TrackWidth;
        const float press = onTrack ? 1.f : 0.55f;
        if (press < t.z)
            continue;       // 이미 더 눌려 있으면 그대로 (방향도 그대로)

        // 눕는 방향 = 탱크가 가는 방향 (후진이면 뒤로). 서 있으면 앞 방향
        const float dirSign = (s.MoveSign < 0.f) ? -1.f : 1.f;
        t.xy = s.Forward * dirSign;
        t.z = press;
    }

    gTrample[index] = t;
}
