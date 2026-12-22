#include "PSO.h"
#include "Shader.h"
#include "GameInstance.h"

CPSO::CPSO()
{
    ZeroMemory(&m_PsoDesc, sizeof(m_PsoDesc));

    m_PsoDesc.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
    m_PsoDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
    m_PsoDesc.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT);
    m_PsoDesc.SampleMask = UINT_MAX;
    m_PsoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    m_PsoDesc.NumRenderTargets = 1;
    m_PsoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    m_PsoDesc.SampleDesc.Count = 1;
    m_PsoDesc.SampleDesc.Quality = 0;
    m_PsoDesc.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

    //Todo : 나중에 디퍼드 셰이딩 or Blending 해야 하면 설정해줘야 함.

    //Todo : 진짜 나중에 구조까지 깔끔하게 맞추고 싶으면 SetVS는 내가 만든 클래스를 주고 SetRS는 ID3D클래스를 사용하는데 맞춰주기
    //-----------아래는 참고-----------------------
    /*1. CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT)
    FillMode = D3D12_FILL_MODE_SOLID;
    CullMode = D3D12_CULL_MODE_BACK;
    FrontCounterClockwise = FALSE;
    DepthClipEnable = TRUE;*/

    /*CD3DX12_BLEND_DESC(D3D12_DEFAULT)
    AlphaToCoverageEnable = FALSE;
    IndependentBlendEnable = FALSE;
    RenderTarget[0].BlendEnable = FALSE;
    RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;*/

    /*CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT)
    DepthEnable = TRUE;
    DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    StencilEnable = FALSE;*/
}

CPSO* CPSO::SetInputLayout(INPUTLAYOUT_TYPE eLayout)
{
    switch (eLayout)
    {
    case IT_POS:
        m_PsoDesc.InputLayout = { VTXPOS::VertexElements, VTXPOS::iNumElements };
        break;
    case IT_POS_NOR:
        m_PsoDesc.InputLayout = { VTXPOSNOR::VertexElements, VTXPOSNOR::iNumElements };
        break;
    case IT_POS_TEX:
        m_PsoDesc.InputLayout = { VTXPOSTEX::VertexElements, VTXPOSTEX::iNumElements };
        break;
    case IT_POS_NOR_TEX:
        m_PsoDesc.InputLayout = { VTXNORTEX::VertexElements, VTXNORTEX::iNumElements };
        break;
    case IT_CUBE_TEX:
        m_PsoDesc.InputLayout = { VTXCUBETEX::VertexElements, VTXCUBETEX::iNumElements };
        break;
    case IT_MESH:
        m_PsoDesc.InputLayout = { VTXMESH::VertexElements, VTXMESH::iNumElements };
        break;
    case IT_ANIM_MESH:
        m_PsoDesc.InputLayout = { VTXANIMMESH::VertexElements, VTXANIMMESH::iNumElements };
        break;
    default:
        m_PsoDesc.InputLayout = { nullptr, 0 };
        MSG_BOX("INVALID INPUTLAYOUT");
        break;
    }
    return this;
}

CPSO* CPSO::SetVS(CShader* VS)
{
    m_PsoDesc.VS = { reinterpret_cast<BYTE*>(VS->Get()), VS->Get_Buffer_Size() };
    return this;
}

CPSO* CPSO::SetPS(CShader* PS)
{
    if (PS == nullptr)
    {
        m_PsoDesc.PS = { nullptr };
        return this;
    }
    m_PsoDesc.PS = { reinterpret_cast<BYTE*>(PS->Get()), PS->Get_Buffer_Size() };
    return this;
}

CPSO* CPSO::SetRS(ID3D12RootSignature* RS)
{
    m_PsoDesc.pRootSignature = RS;
    return this;
}

CPSO* CPSO::SetForSkyBox() {

    CD3DX12_DEPTH_STENCIL_DESC depthStencilDesc(D3D12_DEFAULT);

    // 깊이 테스트는 하되...
    depthStencilDesc.DepthEnable = TRUE;

    // 깊이 **쓰기만 끔**
    depthStencilDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    // 비교 함수는 그대로 LESS_EQUAL
    depthStencilDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

    // (스텐실은 안 쓴다고 가정)
    depthStencilDesc.StencilEnable = FALSE;

    m_PsoDesc.DepthStencilState = depthStencilDesc;

    m_PsoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    
    return this;
}

CPSO* CPSO::Create_PSO() {
    GETDEVICE->CreateGraphicsPipelineState(&m_PsoDesc, IID_PPV_ARGS(&m_PSO));
    return this;
}

CPSO* CPSO::setForBlending()
{
    return nullptr;
}

CPSO* CPSO::setForShadow()
{
    /* 8주차 CSM: 캐스케이드마다 깊이 범위(2r + 300m)가 달라 고정 bias 의 월드 크기도 달라진다
       (D24 에서 1 = 범위 / 2^24 → 1000 이면 캐스케이드 0 약 2cm, 2 약 5cm).
       기울기 bias(SlopeScaled)는 그림자맵 텍셀 하나에서 깊이가 변하는 만큼이라 캐스케이드 텍셀 크기를 저절로 따라간다.
       PCF 가 이웃 텍셀(±1)을 보니 2.0. 나머지는 받는 쪽 노멀 오프셋(Common.hlsl CalcShadowCSM)이 맡는다.
       Clamp 는 빛과 거의 평행한 면에서 기울기 bias 가 끝없이 커지는 것을 막는다 (NDC 깊이 0.002 = 캐스케이드 0 약 0.7m)
       (7주차까지: DepthBias 10000, Clamp 10.0(사실상 없음), SlopeScaled 1.0 - 8192² 한 장 ±200 상자) */
    m_PsoDesc.RasterizerState.DepthBias = 1000;
    m_PsoDesc.RasterizerState.DepthBiasClamp = 0.002f;
    m_PsoDesc.RasterizerState.SlopeScaledDepthBias = 2.0f;
    /*m_PsoDesc.RasterizerState.DepthBias = 0.f;
    m_PsoDesc.RasterizerState.DepthBiasClamp = 0.0f;
    m_PsoDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;*/
    m_PsoDesc.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
    m_PsoDesc.NumRenderTargets = 0;

    return this;
}

CPSO* CPSO::set_Disable_Depth_Write()
{
    m_PsoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    return this;
}

CPSO* CPSO::set_Blend_Enable()
{
    D3D12_RENDER_TARGET_BLEND_DESC blenddesc;
    blenddesc.BlendEnable = true;
    blenddesc.LogicOpEnable = false;
    blenddesc.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blenddesc.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blenddesc.BlendOp = D3D12_BLEND_OP_ADD;
    blenddesc.SrcBlendAlpha = D3D12_BLEND_ONE;
    blenddesc.DestBlendAlpha = D3D12_BLEND_ZERO;
    blenddesc.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blenddesc.LogicOp = D3D12_LOGIC_OP_NOOP;
    blenddesc.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    m_PsoDesc.BlendState.RenderTarget[0] = blenddesc;

    return this;
}

CPSO* CPSO::set_Disable_Depth_Test()
{
    m_PsoDesc.DepthStencilState.DepthEnable = false;
    return this;
}

// PSO 의 RTV 포맷은 실제로 바인딩한 렌더타겟 포맷과 같아야 한다 (다르면 Debug Layer 에러)
// HDR RT 에 그리는 PSO 는 HDR_FORMAT, 백버퍼에 그리는 PSO(UI, 복사)는 기본값 R8G8B8A8_UNORM
CPSO* CPSO::SetRTVFormat(DXGI_FORMAT format)
{
    m_PsoDesc.NumRenderTargets = 1;
    m_PsoDesc.RTVFormats[0] = format;
    return this;
}

// 정점 버퍼 없이 VS 가 SV_VertexID 로 정점을 만드는 경우 (풀스크린 삼각형)
CPSO* CPSO::SetNoInputLayout()
{
    m_PsoDesc.InputLayout = { nullptr, 0 };
    return this;
}

CPSO* CPSO::set_Cull_None()
{
    m_PsoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    return this;
}

// Debug line drawing (GPU-driven step 3 sphere view). Bind D3D_PRIMITIVE_TOPOLOGY_LINELIST when drawing
CPSO* CPSO::SetLineTopology()
{
    m_PsoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    return this;
}

// 깊이 버퍼를 바인딩하지 않는 패스용 (Bloom bright pass / blur: 절반 해상도라 메인 DSV 와 크기도 안 맞는다)
// DSVFormat 을 UNKNOWN 으로 해야 DSV 없이 그려도 PSO 와 바인딩 상태가 일치한다
CPSO* CPSO::SetNoDepthStencil()
{
    m_PsoDesc.DSVFormat = DXGI_FORMAT_UNKNOWN;
    m_PsoDesc.DepthStencilState.DepthEnable = FALSE;
    m_PsoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    return this;
}

// 여러 렌더타겟에 동시에 쓰는 PSO (MRT). Deferred G-Buffer 패스가 4장에 한 번에 쓴다
// PS 의 SV_Target0~N 순서 = 여기 formats 순서 = OMSetRenderTargets 에 넘기는 RTV 순서
CPSO* CPSO::SetRTVFormats(UINT count, const DXGI_FORMAT* formats)
{
    assert(count <= D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT);
    m_PsoDesc.NumRenderTargets = count;
    for (UINT i = 0; i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i)
        m_PsoDesc.RTVFormats[i] = (i < count) ? formats[i] : DXGI_FORMAT_UNKNOWN;
    return this;
}

// 가산 블렌딩: 결과 = 이미 있는 색 + 새 색. 점광원마다 따로 그려서 HDR RT 에 빛을 쌓을 때 쓴다
// 볼류메트릭 합성: 결과 = 연기가 산란한 빛 + 뒤의 씬 x 투과율. 셰이더가 a 에 '불투명도'가 아니라 '투과율'을 쓰므로 DestBlend = SRC_ALPHA
CPSO* CPSO::set_Blend_Transmittance()
{
    D3D12_RENDER_TARGET_BLEND_DESC blenddesc{};
    blenddesc.BlendEnable = TRUE;
    blenddesc.LogicOpEnable = FALSE;
    blenddesc.SrcBlend = D3D12_BLEND_ONE;
    blenddesc.DestBlend = D3D12_BLEND_SRC_ALPHA;
    blenddesc.BlendOp = D3D12_BLEND_OP_ADD;
    blenddesc.SrcBlendAlpha = D3D12_BLEND_ZERO;
    blenddesc.DestBlendAlpha = D3D12_BLEND_ONE;
    blenddesc.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blenddesc.LogicOp = D3D12_LOGIC_OP_NOOP;
    blenddesc.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    m_PsoDesc.BlendState.RenderTarget[0] = blenddesc;
    return this;
}

// 9주차 파티클: 프리멀티플라이드 알파. 셰이더가 rgb 에 미리 불투명도를 곱해 둔다 → 불꽃(a 0, 빛만 더함)과 연기(a > 0, 뒤를 가림)를
// 블렌드 상태를 바꾸지 않고 한 번에 뒤→앞으로 그린다
CPSO* CPSO::set_Blend_Premultiplied()
{
    D3D12_RENDER_TARGET_BLEND_DESC blenddesc{};
    blenddesc.BlendEnable = TRUE;
    blenddesc.LogicOpEnable = FALSE;
    blenddesc.SrcBlend = D3D12_BLEND_ONE;
    blenddesc.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blenddesc.BlendOp = D3D12_BLEND_OP_ADD;
    blenddesc.SrcBlendAlpha = D3D12_BLEND_ZERO;
    blenddesc.DestBlendAlpha = D3D12_BLEND_ONE;
    blenddesc.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blenddesc.LogicOp = D3D12_LOGIC_OP_NOOP;
    blenddesc.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    m_PsoDesc.BlendState.RenderTarget[0] = blenddesc;
    return this;
}

CPSO* CPSO::set_Blend_Additive()
{
    D3D12_RENDER_TARGET_BLEND_DESC blenddesc{};
    blenddesc.BlendEnable = TRUE;
    blenddesc.LogicOpEnable = FALSE;
    blenddesc.SrcBlend = D3D12_BLEND_ONE;
    blenddesc.DestBlend = D3D12_BLEND_ONE;
    blenddesc.BlendOp = D3D12_BLEND_OP_ADD;
    blenddesc.SrcBlendAlpha = D3D12_BLEND_ZERO;
    blenddesc.DestBlendAlpha = D3D12_BLEND_ONE;
    blenddesc.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blenddesc.LogicOp = D3D12_LOGIC_OP_NOOP;
    blenddesc.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    m_PsoDesc.BlendState.RenderTarget[0] = blenddesc;
    return this;
}

CPSO* CPSO::Create_ComputePSO(ID3D12RootSignature* RS, CShader* CS)
{
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = RS;
    desc.CS = { CS->Get(), CS->Get_Buffer_Size() };
    if (FAILED(GETDEVICE->CreateComputePipelineState(&desc, IID_PPV_ARGS(&m_PSO))))
        MSG_BOX("Failed to Create : Compute PSO");
    return this;
}

CPSO* CPSO::Create()
{
    CPSO* pInstance = new CPSO;
    return pInstance;
}

void CPSO::Free()
{
    Safe_Release(m_PSO);
}