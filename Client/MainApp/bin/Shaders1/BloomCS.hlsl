//=============================================================================
// BloomCS.hlsl  (8주차) Compute Shader Bloom: 다운샘플 체인 + groupshared 가우시안 + 업샘플 합치기
// 루트시그니처 BloomCSRS
//   slot 0 : b0  루트 상수 8개 (gBloom0, gBloom1)
//   slot 1 : t0  입력 SRV (테이블 1칸)
//   slot 2 : t1  두 번째 입력 SRV (업샘플: 한 단계 작은 결과)
//   slot 3 : u0  출력 UAV (RWTexture2D)
//   정적 샘플러 s0~s6 (Common.hlsl 과 같은 순서, 여기서는 s3 선형 클램프만)
//
// 단계 i 텍스처 2장 (Renderer.cpp Render_BloomCS)
//   Down[i] : 다운샘플 결과. 블러가 끝나면 블러된 단계 i
//   Temp[i] : 가로 블러 결과를 잠깐 두는 곳 → 업샘플 누적 결과 (Temp[0] 이 최종 Bloom)
//
// 진입점은 CS 하나. 매크로로 패스를 고른다
//   PREFILTER : HDR 씬(전체 해상도) → Down[0] (절반). 13탭 다운샘플 + Karis 평균 + 부드러운 임계값
//   DOWNSAMPLE: Down[i] → Down[i+1]. 13탭 다운샘플
//   BLUR_H / BLUR_V : 분리형 가우시안 11탭. 한 줄(열)을 groupshared 에 올려 두고 이웃을 공유한다
//   UPSAMPLE  : Temp[i] = lerp(Down[i], 텐트 업샘플(작은 단계), scatter)
//=============================================================================

cbuffer cbBloom : register(b0)
{
    float4 gBloom0;     // xy = 입력 텍셀 크기(1/입력 크기), zw = 출력 크기(픽셀)
    float4 gBloom1;     // x = 임계값, y = knee, z = scatter, w = 쓰지 않음
};

Texture2D<float4>   gIn     : register(t0);
Texture2D<float4>   gIn2    : register(t1);
RWTexture2D<float4> gOut    : register(u0);

SamplerState gsamLinearClamp : register(s3);

float Luma(float3 c)
{
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

#if defined(PREFILTER) || defined(DOWNSAMPLE)

// 13탭 다운샘플 (Jimenez 2014, Call of Duty: Advanced Warfare 발표)
//   선형 샘플 13번 = 원본 텍셀 36개를 겹치는 4x4 상자 5개(가운데 1 + 네 귀퉁이 4)로 나눠 가중 평균
//   상자 하나(2x2 평균)만 쓰면 한 단계 내려갈 때마다 깍두기·깜빡임이 생긴다 → 넓고 겹치는 필터로 줄인다
// PREFILTER 는 상자마다 Karis 평균(1 / (1 + 밝기) 가중)을 한다: 아주 밝은 텍셀 하나(반딧불)가
//   Bloom 전체를 깜빡이게 만드는 것을 막는다. 첫 단계에서만 하면 된다
float3 Downsample13(float2 uv, float2 t)
{
    float3 a = gIn.SampleLevel(gsamLinearClamp, uv + t * float2(-2, -2), 0).rgb;
    float3 b = gIn.SampleLevel(gsamLinearClamp, uv + t * float2( 0, -2), 0).rgb;
    float3 c = gIn.SampleLevel(gsamLinearClamp, uv + t * float2( 2, -2), 0).rgb;
    float3 d = gIn.SampleLevel(gsamLinearClamp, uv + t * float2(-1, -1), 0).rgb;
    float3 e = gIn.SampleLevel(gsamLinearClamp, uv + t * float2( 1, -1), 0).rgb;
    float3 f = gIn.SampleLevel(gsamLinearClamp, uv + t * float2(-2,  0), 0).rgb;
    float3 g = gIn.SampleLevel(gsamLinearClamp, uv, 0).rgb;
    float3 h = gIn.SampleLevel(gsamLinearClamp, uv + t * float2( 2,  0), 0).rgb;
    float3 i = gIn.SampleLevel(gsamLinearClamp, uv + t * float2(-1,  1), 0).rgb;
    float3 j = gIn.SampleLevel(gsamLinearClamp, uv + t * float2( 1,  1), 0).rgb;
    float3 k = gIn.SampleLevel(gsamLinearClamp, uv + t * float2(-2,  2), 0).rgb;
    float3 l = gIn.SampleLevel(gsamLinearClamp, uv + t * float2( 0,  2), 0).rgb;
    float3 m = gIn.SampleLevel(gsamLinearClamp, uv + t * float2( 2,  2), 0).rgb;

    float3 box0 = (d + e + i + j) * 0.25f;     // 가운데 (가중치 0.5)
    float3 box1 = (a + b + f + g) * 0.25f;     // 왼쪽 위 (각 0.125)
    float3 box2 = (b + c + g + h) * 0.25f;
    float3 box3 = (f + g + k + l) * 0.25f;
    float3 box4 = (g + h + l + m) * 0.25f;

#if defined(PREFILTER)
    float w0 = 0.5f   / (1.0f + Luma(box0));
    float w1 = 0.125f / (1.0f + Luma(box1));
    float w2 = 0.125f / (1.0f + Luma(box2));
    float w3 = 0.125f / (1.0f + Luma(box3));
    float w4 = 0.125f / (1.0f + Luma(box4));
    return (box0 * w0 + box1 * w1 + box2 * w2 + box3 * w3 + box4 * w4) / (w0 + w1 + w2 + w3 + w4);
#else
    return box0 * 0.5f + (box1 + box2 + box3 + box4) * 0.125f;
#endif
}

[numthreads(8, 8, 1)]
void CS(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= (uint)gBloom0.z || dtid.y >= (uint)gBloom0.w)
        return;
    float2 uv = (float2(dtid.xy) + 0.5f) / gBloom0.zw;      // 출력 픽셀 중심 = 입력 2x2 텍셀의 공유 꼭짓점
    float3 color = Downsample13(uv, gBloom0.xy);

#if defined(PREFILTER)
    // 부드러운 임계값 (knee). 임계값에서 딱 끊으면 밝기가 임계값 근처에서 오르내리는 곳이 깜빡인다
    //   밝기 < t - k : 0,  t - k ~ t + k : 2차 곡선으로 서서히,  그 위 : (밝기 - t)
    // 2주차 bright pass 와 같이 비율(contribution)로 곱해 색(채도)은 유지한다. 밝기는 RGB 최댓값
    float threshold = gBloom1.x;
    float knee = gBloom1.y;
    float brightness = max(color.r, max(color.g, color.b));
    float soft = clamp(brightness - threshold + knee, 0.0f, 2.0f * knee);
    soft = soft * soft / (4.0f * knee + 1e-5f);
    float contribution = max(soft, brightness - threshold) / max(brightness, 1e-4f);
    color *= contribution;
    color = min(color, 64.0f);      // 안전장치: 비정상적으로 큰 값(NaN 직전)이 체인 전체로 번지지 않게
#endif
    gOut[dtid.xy] = float4(color, 1.0f);
}

#elif defined(BLUR_H) || defined(BLUR_V)

// 분리형 가우시안 11탭 (sigma 2, 반지름 5). 가중치 = exp(-x² / 8) 을 합 1 로 정규화
//
// groupshared 로 이웃 텍셀을 나눠 읽는다 (Frank Luna DX12 13장 Blur 와 같은 방식)
//   스레드 그룹 = 한 줄의 연속된 256 픽셀. 픽셀마다 11개를 읽으면 텍스처 읽기 = 256 x 11 = 2,816 번
//   그룹이 자기 구간 + 양쪽 5 칸 = 266 텍셀을 groupshared 에 한 번씩만 올리면 텍스처 읽기 266 번
//   나머지는 그룹 공유 메모리(온칩)에서 읽는다 → 메모리 대역폭을 약 10 분의 1 로
// 2주차 PS 블러는 선형 샘플링으로 9탭을 5번에 읽는 트릭을 썼다. 여기서는 탭 수와 상관없이 텍스처를 한 번만 읽는다
#define BLUR_RADIUS 5
#define GROUP_SIZE  256

static const float kGauss[BLUR_RADIUS + 1] = { 0.200565f, 0.176998f, 0.121649f, 0.065114f, 0.027144f, 0.008812f };

groupshared float3 gCache[GROUP_SIZE + 2 * BLUR_RADIUS];

#if defined(BLUR_H)
[numthreads(GROUP_SIZE, 1, 1)]
#else
[numthreads(1, GROUP_SIZE, 1)]
#endif
void CS(int3 gtid : SV_GroupThreadID, int3 dtid : SV_DispatchThreadID)
{
    int2 size = int2(gBloom0.zw);
#if defined(BLUR_H)
    int  local = gtid.x;            // 그룹 안 위치 (줄 방향)
    int2 dir = int2(1, 0);
#else
    int  local = gtid.y;
    int2 dir = int2(0, 1);
#endif
    int2 maxCoord = size - 1;

    // 1) 그룹 구간 앞쪽 5칸 / 자기 칸 / 뒤쪽 5칸을 groupshared 로. 가장자리는 클램프
    if (local < BLUR_RADIUS)
        gCache[local] = gIn[clamp(dtid.xy - dir * BLUR_RADIUS, 0, maxCoord)].rgb;
    if (local >= GROUP_SIZE - BLUR_RADIUS)
        gCache[local + 2 * BLUR_RADIUS] = gIn[clamp(dtid.xy + dir * BLUR_RADIUS, 0, maxCoord)].rgb;
    gCache[local + BLUR_RADIUS] = gIn[min(dtid.xy, maxCoord)].rgb;

    // 2) 그룹의 모든 스레드가 다 올릴 때까지 기다린다 (안 기다리면 이웃 칸이 아직 비어 있을 수 있다)
    GroupMemoryBarrierWithGroupSync();

    // 3) 공유 메모리에서 11탭
    float3 sum = gCache[local + BLUR_RADIUS] * kGauss[0];
    [unroll]
    for (int i = 1; i <= BLUR_RADIUS; ++i)
    {
        sum += gCache[local + BLUR_RADIUS - i] * kGauss[i];
        sum += gCache[local + BLUR_RADIUS + i] * kGauss[i];
    }

    if (all(dtid.xy < size))        // 그룹이 텍스처 끝을 넘는 스레드는 쓰지 않는다 (읽기만 같이 했다)
        gOut[dtid.xy] = float4(sum, 1.0f);
}

#elif defined(UPSAMPLE)

// 3x3 텐트 필터로 한 단계 작은 결과(t1)를 늘리고, 같은 단계의 블러 결과(t0)와 섞는다
//   lerp(이 단계, 작은 단계, scatter) 를 위로 반복하면 단계 i 의 몫 = (1 - s) s^i (마지막 단계 s^5)
//   → 합이 1 이라 단계 수와 상관없이 밝기가 일정하다. scatter 가 크면 넓고 은은하게, 작으면 좁고 강하게 번진다
[numthreads(8, 8, 1)]
void CS(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= (uint)gBloom0.z || dtid.y >= (uint)gBloom0.w)
        return;
    float2 uv = (float2(dtid.xy) + 0.5f) / gBloom0.zw;
    float2 t = gBloom0.xy;          // 작은 단계 텍셀 크기

    float3 s;
    s  = gIn2.SampleLevel(gsamLinearClamp, uv + t * float2(-1, -1), 0).rgb;
    s += gIn2.SampleLevel(gsamLinearClamp, uv + t * float2( 0, -1), 0).rgb * 2.0f;
    s += gIn2.SampleLevel(gsamLinearClamp, uv + t * float2( 1, -1), 0).rgb;
    s += gIn2.SampleLevel(gsamLinearClamp, uv + t * float2(-1,  0), 0).rgb * 2.0f;
    s += gIn2.SampleLevel(gsamLinearClamp, uv, 0).rgb * 4.0f;
    s += gIn2.SampleLevel(gsamLinearClamp, uv + t * float2( 1,  0), 0).rgb * 2.0f;
    s += gIn2.SampleLevel(gsamLinearClamp, uv + t * float2(-1,  1), 0).rgb;
    s += gIn2.SampleLevel(gsamLinearClamp, uv + t * float2( 0,  1), 0).rgb * 2.0f;
    s += gIn2.SampleLevel(gsamLinearClamp, uv + t * float2( 1,  1), 0).rgb;
    s *= (1.0f / 16.0f);

    float3 self = gIn[dtid.xy].rgb;
    gOut[dtid.xy] = float4(lerp(self, s, gBloom1.z), 1.0f);
}

#endif
