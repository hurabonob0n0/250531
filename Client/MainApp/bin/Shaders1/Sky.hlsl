//=============================================================================
// Sky.fx by Frank Luna (C) 2011 All Rights Reserved.
//=============================================================================

// Include common HLSL code.
#include "Common.hlsl"

#define SUN_DISK_INTENSITY 50.0f    // 8주차 HDR: 해 원반 밝기 (빛 세기 0.6 x 50 = 30)

struct VertexIn
{
	float3 PosL    : POSITION;
	float3 NormalL : NORMAL;
	float2 TexC    : TEXCOORD;
};

struct VertexOut
{
	float4 PosH : SV_POSITION;
    float3 PosL : POSITION;
};
 
VertexOut VS(VertexIn vin)
{
	VertexOut vout;

	// Use local vertex position as cubemap lookup vector.
	vout.PosL = vin.PosL;
	
	// Transform to world space.
	float4 posW = mul(float4(vin.PosL, 1.0f), gWorld);

	// Always center sky about camera.
	posW.xyz += gEyePosW;

	// Set z = w so that z/w = 1 (i.e., skydome always on far plane).
	vout.PosH = mul(posW, gViewProj).xyww;
	
	return vout;
}

float4 PS(VertexOut pin) : SV_Target
{
	// sRGB cube map -> linear (the HDR RT holds linear values; CompositePS encodes to sRGB at the end)
	float4 sky = gCubeMap.Sample(gsamLinearWrap, pin.PosL);
	float3 color = SRGBToLinear(sky.rgb);

	// 8주차 HDR: 실제 빛 방향(gLights[0])에 해 원반 + 무리(halo)를 HDR 값으로 더한다.
	// 씬 조명은 0~1 근처로 맞춰져 있어서 Bloom 임계값 1.0 을 넘는 것이 거의 없었다 → 하늘에서 가장 밝은 것(해)을 진짜로 밝게.
	// 그림자 방향과 같은 곳에 해가 보인다. 지형·물체에 가려지면 안 그려진다 (스카이는 깊이 1 인 곳만)
	float3 sunDir = -normalize(gLights[0].Direction);
	float  c = dot(normalize(pin.PosL), sunDir);
	float  disk = smoothstep(0.99985f, 0.99990f, c);                          // 반지름 약 0.9도
	float  halo = pow(saturate(c), 2000.0f) * 4.0f + pow(saturate(c), 200.0f) * 0.6f;
	color += gLights[0].Strength * float3(1.0f, 0.93f, 0.82f) * (disk * SUN_DISK_INTENSITY + halo);
	return float4(color, sky.a);
}

