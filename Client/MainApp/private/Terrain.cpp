#include "Client_pch.h"
#include "Terrain.h"
#include "Client_Defines.h"
#include "GameInstance.h"

CTerrain::CTerrain() : CRenderObject()
{
}

CTerrain::CTerrain(CTerrain& rhs) : CRenderObject(rhs)
{
}

HRESULT CTerrain::Initialize_Prototype()
{
    __super::Initialize_Prototype();
    return S_OK;
}

float CTerrain::Get_Terrain_Heights(float x, float z)
{
    return m_VIBufferCom->Get_Terrain_Heights(x, z);
}

HRESULT CTerrain::Initialize(void* pArg)
{
    __super::Initialize(pArg);

    /* GPU-driven rendering: RG_SUBMIT = Render() is called at the start of CRenderer::Render (camera and shadow
       matrices are final by then) and only submits the visible chunks. They are drawn by ExecuteIndirect. */
    m_RG = CRenderer::RG_SUBMIT;

    m_CBBindingCom = (CBBinding*)m_GameInstance->Get_Component("CBBindingCom", nullptr);    

    m_VIBufferCom = (CVIBuffer_Terrain*)m_GameInstance->Get_Component("TerrainCom",this);

    MaterialData mat{};
    //mat.DiffuseMapIndex = m_GameInstance->Add_Texture("Terrain_D", CTexture::Create(L"../bin/Models/TerrainDDS/Diffuse.dds"));
    mat.DiffuseMapIndex = m_GameInstance->Add_Texture("Terrain_D", L"../bin/Models/TerrainDDS/Diffuse.dds");
    //mat.NormalMapIndex = m_GameInstance->Add_Texture("Terrain_N", CTexture::Create(L"../bin/Models/TerrainDDS/Normal.dds"));
    mat.NormalMapIndex = m_GameInstance->Add_Texture("Terrain_N", L"../bin/Models/TerrainDDS/Normal.dds");
    mat.Roughness = 0.97f;	// 0.9 -> 0.97: shininess = (1 - roughness) * normal.a, cube map reflection about 1/3
    mat.FresnelR0 = XMFLOAT3{ 0.f,0.f,0.f };
    m_MaterialIndex = m_GameInstance->Add_Material("TerrainMat", mat);
    m_CBBindingCom->Set_MaterialIndex(m_MaterialIndex);
    m_CBBindingCom->Set_Pad0(1);

    return S_OK;
}

void CTerrain::Tick(float fTimeDelta)
{
    

    __super::Tick(fTimeDelta);
}

void CTerrain::LateTick(float fTimeDelta)
{
    __super::LateTick(fTimeDelta);     /* RG_SUBMIT */
}

void CTerrain::Render()
{
    /* Called from CRenderer::Run_Submitters, not from a pass: submit only */
    ObjectData data{};
    XMStoreFloat4x4(&data.World, XMMatrixTranspose(m_TransformCom->Get_WorldMatrix()));
    data.MaterialIndex = m_MaterialIndex;
    data.ObjectType = 1;	/* old Pad0 = 1: operation area tint (ObjectAlbedoTint) */

    m_VIBufferCom->Submit_Draws(m_RendererCom, data);
}

CTerrain* CTerrain::Create()
{
    CTerrain* pInstance = new CTerrain;
    pInstance->Initialize_Prototype();
    return pInstance;
}

CRenderObject* CTerrain::Clone(void* pArg)
{
    CTerrain* pInstance = new CTerrain(*this);
    pInstance->Initialize(pArg);
    return pInstance;
}

void CTerrain::Free()
{
    Safe_Release(m_VIBufferCom);
    Safe_Release(m_CBBindingCom);
    __super::Free();
}
