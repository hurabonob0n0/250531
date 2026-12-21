// 8주차 Hi-Z (가림 컬링용 깊이 피라미드). CRenderer::Build_HiZ, 루트 시그니처는 BloomCSRS 재사용 (b0 상수, t0 입력, u0 출력)
// 한 단계 = 입력의 2x2 중 '가장 먼' 깊이(max). 그 칸 안 어디든 이 값보다 가깝게는 이미 무언가 그려져 있다는 보수적인 값
//   단계 0 = 메인 깊이 버퍼(R24) 의 절반, 그다음부터 이전 단계의 절반 (올림: 홀수 크기의 마지막 줄은 다음 단계 마지막 칸이 덮는다)
//   픽셀 x 를 덮는 단계 l 의 텍셀 = x >> (l + 1)  (Cull.hlsl 이 이 관계로 텍셀을 고른다)

cbuffer cbHiZ : register(b0)
{
    uint2 gSrcSize;
    uint2 gDstSize;
};

Texture2D<float>   gSrc : register(t0);
RWTexture2D<float> gDst : register(u0);

[numthreads(8, 8, 1)]
void CS(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gDstSize))
        return;
    const uint2 s = id.xy * 2;
    const uint2 last = gSrcSize - 1;
    const float a = gSrc[min(s, last)];
    const float b = gSrc[min(s + uint2(1, 0), last)];
    const float c = gSrc[min(s + uint2(0, 1), last)];
    const float d = gSrc[min(s + uint2(1, 1), last)];
    gDst[id.xy] = max(max(a, b), max(c, d));
}
