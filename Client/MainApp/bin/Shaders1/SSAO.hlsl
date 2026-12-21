//=============================================================================
// SSAO.hlsl  (8주차) 화면 공간 앰비언트 오클루전. Deferred 경로 전용 (G-Buffer 노멀 + 깊이)
// 루트시그니처 SSAORS (Compute)
//   slot 0 : b1          PassCB (gView, gProj, gInvProj)
//   slot 1 : t0 space3   깊이 (메인 DSV 의 SRV, 엔진 칸 8)
//   slot 2 : t1 space3   G-Buffer 노멀 (월드, 엔진 칸 5)
//   slot 3 : t2 space3   AO 입력 (블러 패스)
//   slot 4 : u0 space3   AO 출력 (R8_UNORM, 절반 해상도)
//   slot 5 : b0 space3   루트 상수 8개
//
// 매크로
//   (없음) : AO 계산. 픽셀마다 노멀 쪽 반구 안 16점을 찍어 그 점이 화면 깊이보다 뒤(가려짐)인지 본다
//   BLUR_H / BLUR_V : 깊이를 보는 분리형 블러 (bilateral). 무작위 회전 노이즈를 지우되 물체 경계는 넘지 않는다
//
// Common.hlsl 은 PassCB 구조체와 샘플러를 쓰려고 include. 이 파일의 자원은 space3 이라 겹치지 않는다
//=============================================================================

#include "Common.hlsl"

Texture2D           gSsaoDepth  : register(t0, space3);
Texture2D           gSsaoNormal : register(t1, space3);
Texture2D<float>    gAoIn       : register(t2, space3);
RWTexture2D<float>  gAoOut      : register(u0, space3);

cbuffer cbSsao : register(b0, space3)
{
    float2 gAoSize;         // AO 텍스처 크기 (절반 해상도)
    float  gAoRadius;       // 반구 반지름 (m)
    float  gAoBias;         // 자기 자신에 가려지는 것(acne) 막는 깊이 여유 (m)
    float  gAoPower;        // 결과 대비 (ao^power)
    float  gAoMaxDistance;  // 이 거리(m) 밖은 AO 를 서서히 끈다 (먼 곳은 반지름이 픽셀보다 작아 노이즈만 남는다)
    float  gAoPad0, gAoPad1;
};

// 뷰 공간 깊이 (왼손: +z 가 앞). 원근 투영 z_ndc = A + B / z  (A = _33, B = _43) → z = B / (d - A)
float LinearDepth(float d)
{
    return gProj._43 / (d - gProj._33);
}

float3 ViewPosFromUV(float2 uv, float d)
{
    float4 p = mul(float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, d, 1.0f), gInvProj);
    return p.xyz / p.w;
}

#if !defined(BLUR_H) && !defined(BLUR_V)

// 반구 안 16점 (z > 0 이 노멀 방향). 앞쪽 점일수록 가운데에 몰려 있다 (길이 0.1 → 1, 제곱으로)
//   가까운 틈(구석, 바퀴 사이)을 더 촘촘히 본다. 무작위 값은 고정 씨앗으로 한 번 뽑아 둔 것
static const float3 kKernel[16] =
{
    float3(-0.0878f, 0.0074f, 0.0473f),
    float3(-0.1014f, 0.0017f, 0.0209f),
    float3(-0.0168f, -0.1091f, 0.0288f),
    float3(-0.0277f, 0.1199f, 0.0468f),
    float3(0.0601f, -0.0552f, 0.1332f),
    float3(0.1189f, -0.0477f, 0.1374f),
    float3(0.0863f, -0.0472f, 0.2041f),
    float3(0.2015f, 0.1362f, 0.1224f),
    float3(0.0533f, 0.0180f, 0.3201f),
    float3(-0.3719f, -0.0118f, 0.0980f),
    float3(0.1700f, 0.2673f, 0.3218f),
    float3(0.1675f, 0.1418f, 0.4773f),
    float3(-0.3008f, -0.1595f, 0.5016f),
    float3(0.5106f, -0.3108f, 0.3528f),
    float3(-0.4998f, -0.0282f, 0.6099f),
    float3(0.4376f, 0.0356f, 0.7753f)
};

[numthreads(8, 8, 1)]
void CS(uint3 dtid : SV_DispatchThreadID)
{
    if (any(dtid.xy >= (uint2)gAoSize))
        return;

    float2 uv = (float2(dtid.xy) + 0.5f) / gAoSize;
    float d = gSsaoDepth.SampleLevel(gsamPointClamp, uv, 0).r;
    if (d >= 1.0f)
    {
        gAoOut[dtid.xy] = 1.0f;     // 하늘
        return;
    }

    float3 p = ViewPosFromUV(uv, d);
    float3 n = normalize(mul(gSsaoNormal.SampleLevel(gsamPointClamp, uv, 0).xyz, (float3x3)gView));

    // 픽셀마다 반구를 노멀 축으로 다르게 돌린다 (Interleaved Gradient Noise, Jimenez 2014).
    // 16점만으로는 줄무늬(banding)가 생기는데, 회전을 흩어 노이즈로 바꾼 뒤 블러로 지운다 → 노이즈 텍스처가 필요 없다
    float noise = frac(52.9829189f * frac(dot(float2(dtid.xy), float2(0.06711056f, 0.00583715f))));
    float angle = noise * 6.2831853f;
    float3 rnd = float3(cos(angle), sin(angle), 0.0f);
    float3 t = normalize(rnd - n * dot(rnd, n));    // 그람-슈미트: 노멀에 수직인 축
    float3 b = cross(n, t);
    float3x3 tbn = float3x3(t, b, n);

    float occlusion = 0.0f;
    [unroll]
    for (int i = 0; i < 16; ++i)
    {
        float3 s = p + mul(kKernel[i], tbn) * gAoRadius;      // 뷰 공간 샘플 점

        float4 clip = mul(float4(s, 1.0f), gProj);
        float2 suv = clip.xy / clip.w * float2(0.5f, -0.5f) + 0.5f;
        float sceneZ = LinearDepth(gSsaoDepth.SampleLevel(gsamPointClamp, suv, 0).r);

        // 화면에 보이는 면(sceneZ)이 샘플 점보다 앞(카메라 쪽)이면 그 점은 가려져 있다
        // 범위 검사: 앞을 가린 것이 반지름보다 훨씬 앞(예: 탱크 앞에 선 나무)이면 이 점과 상관없는 물체 → 서서히 무시
        float rangeCheck = smoothstep(0.0f, 1.0f, gAoRadius / max(abs(p.z - sceneZ), 1e-4f));
        occlusion += (sceneZ < s.z - gAoBias ? 1.0f : 0.0f) * rangeCheck;
    }

    float ao = 1.0f - occlusion / 16.0f;
    ao = pow(saturate(ao), gAoPower);
    ao = lerp(ao, 1.0f, smoothstep(gAoMaxDistance * 0.7f, gAoMaxDistance, p.z));
    gAoOut[dtid.xy] = ao;
}

#else

// 깊이를 보는 블러 (bilateral). 가우시안 가중치 x 깊이가 비슷한 정도.
// 그냥 가우시안이면 탱크 가장자리의 어두운 AO 가 뒤 하늘·지형으로 번져 테두리(halo)가 생긴다
#define AO_BLUR_RADIUS 4
static const float kAoGauss[AO_BLUR_RADIUS + 1] = { 0.2270f, 0.1946f, 0.1216f, 0.0541f, 0.0162f };

[numthreads(8, 8, 1)]
void CS(uint3 dtid : SV_DispatchThreadID)
{
    if (any(dtid.xy >= (uint2)gAoSize))
        return;
#if defined(BLUR_H)
    int2 dir = int2(1, 0);
#else
    int2 dir = int2(0, 1);
#endif
    int2 maxCoord = int2(gAoSize) - 1;
    float centerZ = LinearDepth(gSsaoDepth.SampleLevel(gsamPointClamp, (float2(dtid.xy) + 0.5f) / gAoSize, 0).r);

    float sum = gAoIn[dtid.xy] * kAoGauss[0];
    float wsum = kAoGauss[0];
    [unroll]
    for (int i = -AO_BLUR_RADIUS; i <= AO_BLUR_RADIUS; ++i)
    {
        if (i == 0)
            continue;
        int2 c = clamp(int2(dtid.xy) + dir * i, 0, maxCoord);
        float z = LinearDepth(gSsaoDepth.SampleLevel(gsamPointClamp, (float2(c) + 0.5f) / gAoSize, 0).r);
        // 깊이 차가 거리의 2% 를 넘으면 다른 면으로 본다 (먼 곳일수록 이웃 픽셀 깊이 차가 커지니 비율로)
        float w = kAoGauss[abs(i)] * saturate(1.0f - abs(z - centerZ) / (0.02f * centerZ));
        sum += gAoIn[c] * w;
        wsum += w;
    }
    gAoOut[dtid.xy] = sum / wsum;
}

#endif
