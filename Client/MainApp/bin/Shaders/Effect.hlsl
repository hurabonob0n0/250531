//=============================================================================
// Sky.fx by Frank Luna (C) 2011 All Rights Reserved.
//=============================================================================

// Include common HLSL code.
#include "Common.hlsl"

struct VertexIn
{
    float3 PosL : POSITION;
    float3 NormalL : NORMAL;
    float2 TexC : TEXCOORD;
    float3 TangentU : TANGENT;
};

struct VertexOut
{
    float4 PosH : SV_POSITION;
    float2 TexC : TEXCOORD;
};
 
VertexOut VS(VertexIn vin)
{
    VertexOut vout;

    vout.PosH = mul(mul(mul(float4(vin.PosL, 1.0f), gWorld), gView), gProj);
    float4 texC = mul(float4(vin.TexC, 0.0f, 1.0f), gTexTransform);
    vout.TexC = texC.xy;
    
    return vout;
}

// sRGB texture -> linear (same as Shaders1/Common.hlsl). Effects blend into the linear HDR RT
float3 SRGBToLinear(float3 c)
{
    return (c <= 0.04045f) ? c / 12.92f : pow(max((c + 0.055f) / 1.055f, 0.0f), 2.4f);
}

float4 PS(VertexOut pin) : SV_Target
{
    MaterialData matData = gMaterialData[gMaterialIndex];
    
    uint diffuseMapIndex = matData.DiffuseMapIndex;
    
    float4 color = gTextureMaps[diffuseMapIndex].Sample(gsamAnisotropicClamp, pin.TexC); /*float4(1.f, 1.f, 1.f, 1.f);*/
    
    if (color.a <= 0.01f)
        discard;

    color.rgb = SRGBToLinear(color.rgb);

    // 8주차 HDR: 불꽃(밝은 주황·노랑) 픽셀만 HDR 로 키워 Bloom 에 걸리게 한다. 연기(회색, r 과 b 가 비슷)는 그대로.
    // 이펙트 텍스처에 발광 정보가 따로 없어서 색으로 고른다: 밝고(최대 채널) 따뜻한(r - b) 정도
    float hot = smoothstep(0.25f, 0.7f, max(color.r, color.g)) * saturate((color.r - color.b) * 3.0f);
    color.rgb *= lerp(1.0f, 4.0f, hot);
    
    return color;
	
}

