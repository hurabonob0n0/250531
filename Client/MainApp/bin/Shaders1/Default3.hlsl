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
    float3 PosL : POSITION;
    float3 NormalL : NORMAL;
    float2 TexC : TEXCOORD;
    float3 TangentU : TANGENT;
};

struct VertexOut
{
    float4 PosH : SV_POSITION;
    float3 PosW : POSITION1;
    float3 NormalW : NORMAL;
    float2 TexC : TEXCOORD;
    nointerpolation uint MaterialIndex : MATINDEX;	// PS 가 b0 대신 이걸 읽는다 (Default.hlsl 의 ObjInfo 와 같은 이유: 예전 VS / 오브젝트 버퍼 VS 가 PS 를 같이 쓴다)
};

VertexOut VS(VertexIn vin, uint instanceID : SV_InstanceID)
{
    VertexOut vout = (VertexOut) 0.0f;

#ifdef OBJECT_BUFFER
    // GPU 주도 렌더링: 드론·제트기도 오브젝트 버퍼에서 읽는다
    ObjectData obj = LoadObjectData(instanceID);   // 3단계: visible 버퍼 → 오브젝트 버퍼
    float4x4 world = obj.WorldMat;
    vout.MaterialIndex = obj.MaterialIndex;
#else
    float4x4 world = gWorld;
    vout.MaterialIndex = gMaterialIndex;
#endif

	// Fetch the material data.
    MaterialData matData = gMaterialData[vout.MaterialIndex];

    // Transform to world space.
    float4 posW = mul(float4(vin.PosL, 1.0f), world);
    vout.PosW = posW.xyz;

    // Assumes nonuniform scaling; otherwise, need to use inverse-transpose of world matrix.
    vout.NormalW = mul(vin.NormalL, (float3x3) world);

    // Transform to homogeneous clip space.
    vout.PosH = mul(posW, gViewProj);
	
	// Output vertex attributes for interpolation across triangle.
#ifdef OBJECT_BUFFER
    float4 texC = float4(vin.TexC * obj.UVScaleOffset.xy + obj.UVScaleOffset.zw, 0.0f, 1.0f);
#else
    float4 texC = mul(float4(vin.TexC, 0.0f, 1.0f), gTexTransform);
#endif
    vout.TexC = mul(texC, matData.MatTransform).xy;
	
    return vout;
}

#ifdef GBUFFER
// Deferred geometry pass for PosNor objects. The forward PS below uses no shadow, no normal map,
// shininess 1 and no reflection, so the flag tells the lighting pass to skip shadow and reflection.
GBufferOut PS(VertexOut pin)
{
    MaterialData matData = gMaterialData[pin.MaterialIndex];
    float4 diffuseAlbedo = matData.DiffuseAlbedo;
    float4 diffuseTex = gTextureMaps[matData.DiffuseMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
    diffuseAlbedo *= float4(SRGBToLinear(diffuseTex.rgb), diffuseTex.a);	// sRGB texture -> linear

    GBufferOut gout;
    gout.Albedo   = float4(diffuseAlbedo.rgb, 1.0f);           // shininess 1
    gout.Normal   = float4(normalize(pin.NormalW), 0.0f);
    gout.Material = float4(matData.FresnelR0, GBUFFER_FLAG_NO_SHADOW);
    gout.Emissive = float4(0.0f, 0.0f, 0.0f, 0.0f);
    return gout;
}

#else

float4 PS(VertexOut pin) : SV_Target
{
	// Fetch the material data.
    MaterialData matData = gMaterialData[pin.MaterialIndex];
    float4 diffuseAlbedo = matData.DiffuseAlbedo;
    float3 fresnelR0 = matData.FresnelR0;
    float roughness = matData.Roughness;
    uint diffuseMapIndex = matData.DiffuseMapIndex;
	
    float4 diffuseTex = gTextureMaps[diffuseMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);
    diffuseAlbedo *= float4(SRGBToLinear(diffuseTex.rgb), diffuseTex.a);	// sRGB texture -> linear
    
    
	// Interpolating normal can unnormalize it, so renormalize it.
    pin.NormalW = normalize(pin.NormalW);

	// Uncomment to turn off normal mapping.
	float3 bumpedNormalW = pin.NormalW;

	// Dynamically look up the texture in the array.
    //diffuseAlbedo *= float4(1.f, 0.f, 0.f, 1.f); //gTextureMaps[diffuseMapIndex].Sample(gsamAnisotropicWrap, pin.TexC);

    // Vector from point being lit to eye. 
    float3 toEyeW = normalize(gEyePosW - pin.PosW);

    // Light terms.
    float4 ambient = gAmbientLight * diffuseAlbedo;

    float3 shadowFactor = float3(1.0f, 1.0f, 1.0f);
    //shadowFactor[0] = CalcShadowFactor(pin.ShadowPosH);
    
    const float shininess = 1.f; //(1.0f - roughness) * normalMapSample.a;
    Material mat = { diffuseAlbedo, fresnelR0, shininess };
    float4 directLight = ComputeLighting(gLights, mat, pin.PosW,
        bumpedNormalW, toEyeW, shadowFactor);

    float4 litColor = ambient + directLight;

    // Forward point lights: every object pixel loops over every point light (count is 0 on the deferred paths)
    litColor.rgb += AccumulatePointLights(mat, pin.PosW, bumpedNormalW, toEyeW);

	// Add in specular reflections.
    float3 r = reflect(-toEyeW, bumpedNormalW);
    float4 reflectionColor = float4(0, 0, 0, 0);
    //gCubeMap.Sample(gsamLinearWrap, r);
    float3 fresnelFactor = SchlickFresnel(fresnelR0, bumpedNormalW, r);
    litColor.rgb += shininess * fresnelFactor * reflectionColor.rgb;
	
    // Common convention to take alpha from diffuse albedo.
    litColor.a = diffuseAlbedo.a;
    
    return litColor;
}

#endif // GBUFFER
