//***************************************************************************************
// Default.hlsl by Frank Luna (C) 2015 All Rights Reserved.
//***************************************************************************************

// Defaults for number of lights.
#ifndef NUM_DIR_LIGHTS
    #define NUM_DIR_LIGHTS 3
#endif

#ifndef NUM_POINT_LIGHTS
    #define NUM_POINT_LIGHTS 0
#endif

#ifndef NUM_SPOT_LIGHTS
    #define NUM_SPOT_LIGHTS 0
#endif

// Include common HLSL code.
#include "Common.hlsl"

struct VertexIn
{
	float3 PosL    : POSITION;
    float3 NormalL : NORMAL;
	float2 TexC    : TEXCOORD;
	float3 TangentU : TANGENT;
#ifdef SKINNED
	uint4  BoneIndices : BLENDINDEX;    // VTXANIMMESH (Engine_Struct.cpp)
	float4 BoneWeights : BLENDWEIGHT;
#endif
};

struct VertexOut
{
	float4 PosH    : SV_POSITION;
    float4 ShadowPosH : POSITION0;
    float3 PosW    : POSITION1;
    float3 NormalW : NORMAL;
	float3 TangentW : TANGENT;
	float2 TexC    : TEXCOORD;
	// 오브젝트 값 x = 머티리얼 인덱스, y = ObjectType (옛 gObjPad0), z = Team (옛 gObjPad1).
	// PS 가 b0(cbPerObject) 대신 이걸 읽는다 → 같은 DefaultPS / GBufferPS 를 일반·스키닝·오브젝트 버퍼 VS 가 같이 쓴다
	nointerpolation uint3 ObjInfo : OBJINFO;
};

VertexOut VS(VertexIn vin, uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	VertexOut vout = (VertexOut)0.0f;

#ifdef OBJECT_BUFFER
    // GPU 주도 렌더링 1단계: 오브젝트 상수를 b0 이 아니라 StructuredBuffer 에서 읽는다 (인스턴스 하나 = 오브젝트 하나)
    ObjectData obj = LoadObjectData(instanceID);   // 3단계: visible 버퍼 → 오브젝트 버퍼
    float4x4 world = obj.WorldMat;
    vout.ObjInfo = uint3(obj.MaterialIndex, obj.ObjectType, obj.Team);
#else
    float4x4 world = gWorld;
    vout.ObjInfo = uint3(gMaterialIndex, gObjPad0, gObjPad1);
#endif

	// Fetch the material data.
	MaterialData matData = gMaterialData[vout.ObjInfo.x];

#if defined(SKINNED)
    // Skinning: mesh space -> posed model space, then the usual world transform.
    // Normal/tangent use the 3x3 part (assumes no non-uniform scale in the bones).
    float4x4 skin = SkinMatrix(vin.BoneIndices, vin.BoneWeights, SKIN_PALETTE_BASE(obj));
    float3 posL     = mul(float4(vin.PosL, 1.0f), skin).xyz;
    float3 normalL  = mul(vin.NormalL, (float3x3)skin);
    float3 tangentL = mul(vin.TangentU, (float3x3)skin);
#elif defined(OBJECT_BUFFER)
    // 탱크 궤도만 ExtraIndex 로 변형 값을 가리킨다. 나머지(나무, 탱크 차체 등)는 0xFFFFFFFF → 그대로
    float3 posL     = vin.PosL;
    float3 normalL  = vin.NormalL;
    float3 tangentL = vin.TangentU;
    if (obj.ExtraIndex != 0xFFFFFFFF)
    {
        TrackDeform td = gTrackDeform[obj.ExtraIndex];
        TrackLinkMove(vertexID, td, posL, normalL, tangentL);
        posL.z += TrackSag(posL, td);
    }
#else
    // Tank track (no-op for every other mesh): first slide the links along the loop so the
    // track turns, then bend the bottom run onto the road wheels at the moved position.
    float3 posL     = vin.PosL;
    float3 normalL  = vin.NormalL;
    float3 tangentL = vin.TangentU;
    TrackDeform td = TrackDeformFromCB();
    TrackLinkMove(vertexID, td, posL, normalL, tangentL);
    posL.z += TrackSag(posL, td);
#endif

    // Transform to world space.
    float4 posW = mul(float4(posL, 1.0f), world);
    vout.PosW = posW.xyz;

    // Assumes uniform scaling; with non-uniform scaling the normal needs the inverse-transpose of the world matrix.
    vout.NormalW = mul(normalL, (float3x3)world);

	vout.TangentW = mul(tangentL, (float3x3)world);

    // Transform to homogeneous clip space.
    vout.PosH = mul(posW, gViewProj);

	// Output vertex attributes for interpolation across triangle.
#ifdef OBJECT_BUFFER
    float4 texC = float4(vin.TexC * obj.UVScaleOffset.xy + obj.UVScaleOffset.zw, 0.0f, 1.0f);   // 4x4 TexTransform 대신 스케일 + 오프셋
#else
	float4 texC = mul(float4(vin.TexC, 0.0f, 1.0f), gTexTransform);
#endif
	vout.TexC = mul(texC, matData.MatTransform).xy;

    // Generate projective tex-coords to project shadow map onto scene.
    vout.ShadowPosH = mul(posW, gShadowTransform);
	
    return vout;
}

//---------------------------------------------------------------------------------------
// Object tints: terrain play area (gObjPad0 == 1) and team color (gObjPad1, Mesh.cpp).
// They used to be "+0.05 / +0.1 on the final color", picked by eye when the shader worked in
// gamma space. In linear space a constant add swamps dark pixels (0.05 linear is ~0.25 on
// screen), and the tank and terrain turned completely blue. So they are albedo multipliers
// now: they scale with the lighting just like the surface color does.
// The border line (5 units wide at radius 300) stays a flat unlit blue.
//---------------------------------------------------------------------------------------
// objType / team = VertexOut.ObjInfo.y / .z (옛 gObjPad0 / gObjPad1. PS 가 b0 을 안 읽게 VS 가 넘겨준다)
float3 ObjectAlbedoTint(float3 posW, uint objType, uint team, out bool isBorderLine)
{
    float3 tint = float3(1.0f, 1.0f, 1.0f);
    isBorderLine = false;

    if (objType == 1)
    {
        float dist = length(posW.xz);
        float radius = 300.f;
        if (dist >= radius - 5.f && dist <= radius)
            isBorderLine = true;
        if (dist < radius - 5.f)
            tint *= float3(0.85f, 0.95f, 1.5f);  // play area: bluish (was b * 1.2, too faint on sand)
    }

    // Team colors: boosting one channel alone (r * 1.5) barely showed on the sand-colored tank,
    // so the other channels are pulled down as well to make the hue obvious.
    if (team == 1)
        tint *= float3(1.8f, 0.55f, 0.5f);       // red team
    else if (team == 2)
        tint *= float3(0.55f, 0.75f, 1.8f);      // blue team
    else if (team == 3)
        tint *= 0.65f;                  // was litColor.rgb -= 0.1

    return tint;
}

#ifdef GBUFFER
//---------------------------------------------------------------------------------------
// Deferred geometry pass: same inputs as the forward PS below, but instead of lighting
// the pixel it stores what the lighting needs into the G-Buffer (see Common.hlsl).
// Lighting happens later, once per visible pixel, in DeferredLighting.hlsl.
//---------------------------------------------------------------------------------------
GBufferOut PS(VertexOut pin)
{
	MaterialData matData = gMaterialData[pin.ObjInfo.x];
	float4 diffuseAlbedo = matData.DiffuseAlbedo;
	float4 diffuseTex = gTextureMaps[matData.DiffuseMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
	diffuseAlbedo *= float4(SRGBToLinear(diffuseTex.rgb), diffuseTex.a);	// sRGB texture -> linear

#ifdef ALPHA_TEST
    clip(diffuseAlbedo.a - 0.1f);
#endif

    pin.NormalW = normalize(pin.NormalW);
	float4 normalMapSample = gTextureMaps[matData.NormalMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
	float3 bumpedNormalW = NormalSampleToWorldSpace(normalMapSample.rgb, pin.NormalW, pin.TangentW);

    const float shininess = (1.0f - matData.Roughness) * normalMapSample.a;

    // Tints go into the albedo (see ObjectAlbedoTint). Only the border line uses emissive (unlit blue).
    bool isBorderLine;
    diffuseAlbedo.rgb *= ObjectAlbedoTint(pin.PosW, pin.ObjInfo.y, pin.ObjInfo.z, isBorderLine);
    float  flag = isBorderLine ? GBUFFER_FLAG_UNLIT : GBUFFER_FLAG_LIT;
    float3 emissive = isBorderLine ? float3(0.f, 0.f, 1.f) : float3(0.f, 0.f, 0.f);

    GBufferOut gout;
    gout.Albedo   = float4(diffuseAlbedo.rgb, shininess);
    gout.Normal   = float4(bumpedNormalW, 0.0f);
    gout.Material = float4(matData.FresnelR0, flag);
    gout.Emissive = float4(emissive, 0.0f);
    return gout;
}

#else

float4 PS(VertexOut pin) : SV_Target
{
	// Fetch the material data.
	MaterialData matData = gMaterialData[pin.ObjInfo.x];
	float4 diffuseAlbedo = matData.DiffuseAlbedo;
	float3 fresnelR0 = matData.FresnelR0;
	float  roughness = matData.Roughness;
	uint diffuseMapIndex = matData.DiffuseMapIndex;
	uint normalMapIndex = matData.NormalMapIndex;
	
    // Dynamically look up the texture in the array.
    float4 diffuseTex = gTextureMaps[diffuseMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
    diffuseAlbedo *= float4(SRGBToLinear(diffuseTex.rgb), diffuseTex.a);	// sRGB texture -> linear

    bool isBorderLine;
    diffuseAlbedo.rgb *= ObjectAlbedoTint(pin.PosW, pin.ObjInfo.y, pin.ObjInfo.z, isBorderLine);   // team / play area tint (linear, multiplicative)

#ifdef ALPHA_TEST
    // Discard pixel if texture alpha < 0.1.  We do this test as soon 
    // as possible in the shader so that we can potentially exit the
    // shader early, thereby skipping the rest of the shader code.
    clip(diffuseAlbedo.a - 0.1f);
#endif

	// Interpolating normal can unnormalize it, so renormalize it.
    pin.NormalW = normalize(pin.NormalW);
	
	float4 normalMapSample = gTextureMaps[normalMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
	float3 bumpedNormalW = NormalSampleToWorldSpace(normalMapSample.rgb, pin.NormalW, pin.TangentW);

    if (gDebugMode == 1) {
        bumpedNormalW = bumpedNormalW * 0.5f + 0.5f;
        return float4(bumpedNormalW, 1.f);
    }
    
	// Uncomment to turn off normal mapping.
    //bumpedNormalW = pin.NormalW;

    // Vector from point being lit to eye. 
    float3 toEyeW = normalize(gEyePosW - pin.PosW);

    // Light terms.
    float4 ambient = gAmbientLight*diffuseAlbedo;

    // Only the first light casts a shadow.
    float3 shadowFactor = float3(1.0f, 1.0f, 1.0f);
    shadowFactor[0] = CalcShadowFactor(pin.ShadowPosH);
    if (gDebugMode == 2)
    {
        float s = shadowFactor[0];
        return float4(s, s, s, 1.f);
    }

    const float shininess = (1.0f - roughness) * normalMapSample.a;
    Material mat = { diffuseAlbedo, fresnelR0, shininess };
    float4 directLight = ComputeLighting(gLights, mat, pin.PosW,
        bumpedNormalW, toEyeW, shadowFactor);

    float4 litColor = ambient + directLight;

    // Forward point lights: every object pixel loops over every point light (count is 0 on the deferred paths)
    litColor.rgb += AccumulatePointLights(mat, pin.PosW, bumpedNormalW, toEyeW);

	// Add in specular reflections.
    float3 r = reflect(-toEyeW, bumpedNormalW);
    float4 reflectionColor = gCubeMap.Sample(gsamLinearWrap, r);
    reflectionColor.rgb = SRGBToLinear(reflectionColor.rgb);
    float3 fresnelFactor = SchlickFresnelRoughness(fresnelR0, bumpedNormalW, r, shininess);   // rough surfaces: no mirror at grazing angles
    litColor.rgb += shininess * fresnelFactor * reflectionColor.rgb;
	
    // Common convention to take alpha from diffuse albedo.
    litColor.a = diffuseAlbedo.a;
    
    if (isBorderLine)
        litColor.rgb = float3(0.f, 0.f, 1.f);
    
    
    return litColor;

}

#endif // GBUFFER


