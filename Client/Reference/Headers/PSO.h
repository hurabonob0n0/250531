#pragma once
#include "Base.h"

BEGIN(Engine)

class CRootSignature;
class CShader;
class CGraphic_Device;

class CPSO : public CBase
{
public:
    enum INPUTLAYOUT_TYPE { IT_POS, IT_POS_TEX, IT_POS_NOR, IT_POS_NOR_TEX, IT_CUBE_TEX, IT_MESH, IT_ANIM_MESH, IT_END };

public:
    CPSO();
    virtual ~CPSO() = default;

public:
    ID3D12PipelineState* Get() const { return m_PSO; }

public:
    CPSO* SetInputLayout(INPUTLAYOUT_TYPE eLayout);
    CPSO* SetVS(CShader* VS);
    CPSO* SetPS(CShader* PS);
    CPSO* SetRS(ID3D12RootSignature* RS);
    CPSO* SetForSkyBox();
    CPSO* Create_PSO();
    CPSO* setForBlending();
    CPSO* setForShadow();
    CPSO* set_Disable_Depth_Write();
    CPSO* set_Blend_Enable();
    CPSO* set_Disable_Depth_Test();
    CPSO* SetRTVFormat(DXGI_FORMAT format);  // default R8G8B8A8_UNORM (back buffer). HDR scene PSOs use HDR_FORMAT
    CPSO* SetNoInputLayout();                // fullscreen triangle made from SV_VertexID, no vertex buffer
    CPSO* set_Cull_None();
    CPSO* SetLineTopology();                 // LINELIST (debug lines: culling spheres / frozen frustum)
    CPSO* SetNoDepthStencil();               // no DSV bound (bloom passes): DSVFormat UNKNOWN, depth off
    CPSO* SetRTVFormats(UINT count, const DXGI_FORMAT* formats);  // MRT (G-Buffer pass)
    CPSO* set_Blend_Additive();              // dest + src (light accumulation)
    CPSO* set_Blend_Transmittance();         // src.rgb + dest * src.a (volumetric: rgb = in-scattered light, a = transmittance)
    CPSO* set_Blend_Premultiplied();         // src.rgb + dest * (1 - src.a) (9주차 파티클: a = 0 이면 가산, a > 0 이면 알파 블렌딩을 한 패스에서)

    // Compute PSO (GPU-driven step 3): only a root signature and a compute shader. Use instead of Create_PSO
    CPSO* Create_ComputePSO(ID3D12RootSignature* RS, CShader* CS);

private:
    ID3D12PipelineState* m_PSO = nullptr;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC m_PsoDesc{};

public:
    static CPSO* Create();
    void Free() override;
};

END