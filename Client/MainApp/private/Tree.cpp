#include "Client_pch.h"
#include "Tree.h"
#include "Terrain.h"
#include "GameInstance.h"

CTree::CTree() : CRenderObject()
{
}

CTree::CTree(CTree& rhs) : CRenderObject(rhs)
{
}

HRESULT CTree::Initialize_Prototype()
{
	__super::Initialize_Prototype();

	return S_OK;
}

HRESULT CTree::Initialize(void* pArg)
{
	m_RG = CRenderer::RG_INSTANCED;	// 예전 RG_NONBLEND. 패스마다 (Shadow/GBuffer)InstancedPSO 로 그린다 (Renderer::Render_Instanced)

	__super::Initialize(pArg);

	/*m_VIBuffer1 = (CMeshModel*)m_GameInstance->Get_Component("TreeModel1");
	m_VIBuffer2 = (CMeshModel*)m_GameInstance->Get_Component("TreeModel2");
	m_VIBuffer3 = (CMeshModel*)m_GameInstance->Get_Component("TreeModel3");
	m_VIBuffer4 = (CMeshModel*)m_GameInstance->Get_Component("TreeModel4");
	m_VIBuffer5 = (CMeshModel*)m_GameInstance->Get_Component("TreeModel5");
	m_VIBuffer6 = (CMeshModel*)m_GameInstance->Get_Component("TreeModel6");*/

	m_VIBuffers.push_back((CMeshModel*)m_GameInstance->Get_Component("TreeModel1"));
	m_VIBuffers.push_back((CMeshModel*)m_GameInstance->Get_Component("TreeModel2"));
	m_VIBuffers.push_back((CMeshModel*)m_GameInstance->Get_Component("TreeModel3"));
	m_VIBuffers.push_back((CMeshModel*)m_GameInstance->Get_Component("TreeModel4"));
	m_VIBuffers.push_back((CMeshModel*)m_GameInstance->Get_Component("TreeModel5"));
	m_VIBuffers.push_back((CMeshModel*)m_GameInstance->Get_Component("TreeModel6"));

	//m_TerrainCom = (CVIBuffer_Terrain*)m_GameInstance->Get_Component("TerrainCom",this);
	m_Terrain = (CTerrain*)m_GameInstance->GetGameObject("Terrain", 0);
	
	//for (int i = 0; i < 150; ++i)
	//{
	//	m_TreeInfos.emplace_back(TreeInfo{ (_uint)m_GameInstance->Get_RandomI(0,5),_float2(m_GameInstance->Get_RandomF(-600.f,600.f),m_GameInstance->Get_RandomF(-600.f,600.f)) });
	//	m_TreeInfos[i].fScale= m_GameInstance->Get_RandomF(0.5f, 1.f);
	//	m_TreeInfos[i].Set_Y(m_Terrain->Get_Terrain_Heights(m_TreeInfos[i].Position.x, m_TreeInfos[i].Position.z) /*- m_TreeInfos[i].fScale * 2.f*/);
	//	m_TreeInfos[i].fAngle = m_GameInstance->Get_RandomI(0, 360);
	//}

	//for (int i = 0; i < 150; ++i)
	//{
	//	m_TreeInfos[i].m_CBBindingCom = (CBBinding*)CGameInstance::Get_Instance()->Get_Component("CBBindingCom", nullptr);

	//	m_TreeInfos[i].m_CBBindingCom->Set_TexCoordMatrix(m_TexCoordTransformCom);

	//	MaterialData MD{};

	//	XMStoreFloat4x4(&MD.MatTransform, XMMatrixIdentity());
	//	MD.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("BarkD", CTexture::Create(L"../bin/Models/Tree/Dead_Tree_02_Bark_Base_Color.dds"));
	//	MD.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("BarkN", CTexture::Create(L"../bin/Models/Tree/Dead_Tree_02_Bark_Normal.dds"));
	//	m_TreeInfos[i].m_CBBindingCom->Set_MaterialIndex(CGameInstance::Get_Instance()->Add_Material("BarkMat", MD));
	//}

	Load_TreeInfos();

	return S_OK;
}

void CTree::Tick(float fTimeDelta)
{
	__super::Tick(fTimeDelta);

	//m_TransformCom->Rotation(m_TransformCom->Get_State(CTransform::STATE_UP), 31.4f * fTimeDelta);

	/*if (m_GameInstance->Key_Down(VK_RIGHT))
		++m_Test;

	if (m_GameInstance->Key_Down(VK_LEFT))
		--m_Test;*/

	if (m_TreeInfos.size() == 0)
		return;

	/*if (m_GameInstance->Key_Down(VK_RETURN))
		Save_TreeInfos();*/

	/*for (int i = 0; i < 50; ++i)
	{
		Set_Col_Tree(i, _float2(-1, -1));
	}*/

	//Set_Col_Tree(0,_float2(-1,-1));
	//Set_Col_Tree(1, _float2(-1, -1));
	//Set_Col_Tree(2, _float2(-1, -1));
}

void CTree::LateTick(float fTimeDelta)
{
	__super::LateTick(fTimeDelta);

	m_ObjectBase = -1;	// 이번 프레임 칸을 아직 못 받음 → Upload_ObjectData 전에 return 하면 Render 가 안 그린다

	if (m_TreeInfos.size() == 0)
		return;

	for (auto& Ti : m_TreeInfos)
	{
		if (Ti.isColl == true)
			Ti.ColTime += fTimeDelta*0.5f;
	}


//	m_TreeInfos.erase(m_TreeInfos.begin() + i);

	m_TreeInfos.erase(
		std::remove_if(m_TreeInfos.begin(), m_TreeInfos.end(),
			[](const TreeInfo& info) {
				return info.ColTime >= 3.f;
			}),
		m_TreeInfos.end());

	// 쓰러지는 나무(ColTime)와 지워진 나무까지 반영한 뒤 한 번만 올린다.
	// Render() 는 그림자 패스와 메인 패스에서 두 번 불리므로 거기서 올리면 같은 데이터를 두 번 쓰게 된다.
	// LateTick 은 BeginFrame(펜스 대기) 뒤라 이번 프레임 FrameResource 를 GPU 가 더 이상 읽지 않는다
	Upload_ObjectData();
}

void CTree::Upload_ObjectData()
{
	// 1) 종류별 개수 → 구간 시작 (같은 메시끼리 붙어 있어야 DrawIndexedInstanced 한 번으로 그릴 수 있다)
	_uint counts[TREE_TYPE_COUNT] = {};
	for (auto& TI : m_TreeInfos)
		++counts[TI.TreeType];

	_uint total = 0;
	for (int t = 0; t < TREE_TYPE_COUNT; ++t)
	{
		m_DrawRanges[t].First = total;
		m_DrawRanges[t].Count = counts[t];
		total += counts[t];
	}

	// 2) 이번 프레임 오브젝트 버퍼에서 total 칸 받기 (SignalAndAdvance 가 프레임마다 0 으로 되돌린다)
	CFrameResource* pFrameResource = m_GameInstance->Get_Current_FrameResource();
	m_ObjectBase = pFrameResource->Alloc_Objects(total);
	if (m_ObjectBase < 0)
		return;	// MAX_OBJECT_DATA 초과: 이번 프레임은 안 그린다

	// 3) 나무마다 자기 종류 구간의 다음 칸에 쓴다
	_uint cursor[TREE_TYPE_COUNT] = {};
	for (auto& TI : m_TreeInfos)
	{
		Make_TransformMatrix(TI);

		ObjectData data{};
		XMStoreFloat4x4(&data.World, XMMatrixTranspose(m_TransformCom->Get_WorldMatrix()));	// CBBinding::Set_WorldMatrix 와 같이 전치 (HLSL column_major)
		data.MaterialIndex = m_MaterialIndex;
		// UVScaleOffset 기본값 (1,1,0,0) = 예전 m_TexCoordTransformCom(단위 행렬)과 같다

		const _uint slot = m_ObjectBase + m_DrawRanges[TI.TreeType].First + cursor[TI.TreeType]++;
		pFrameResource->m_ObjectBuffer->CopyData(slot, data);
	}
}

void CTree::Render()
{
	if (m_ObjectBase < 0)
		return;

	for (int t = 0; t < TREE_TYPE_COUNT; ++t)
	{
		const DrawRange& range = m_DrawRanges[t];
		if (range.Count == 0)
			continue;

		// slot 13 (b4) gObjectBase = 이 종류의 첫 칸. 셰이더가 gObjectData[gObjectBase + SV_InstanceID] 로 읽는다
		m_GameInstance->Get_CommandList()->SetGraphicsRoot32BitConstant(13, m_ObjectBase + range.First, 0);

		// 메시 인덱스는 예전과 같다: 종류 0, 1 은 메시 1 과 3, 나머지는 메시 1
		m_VIBuffers[t]->Render(1, range.Count);
		if (t == 0 || t == 1)
			m_VIBuffers[t]->Render(3, range.Count);
	}
}

void CTree::Set_Col_Tree(int index, _float2 ColPos)
{
	m_TreeInfos[index].isColl = true;
	m_TreeInfos[index].ColPos = ColPos;
}

void CTree::Save_TreeInfos()
{
	struct SaveInfo {
		int TT;
		_float3 Pos;
		float Scale;
		float Angle;
	};
	SaveInfo SI{};

	std::ofstream fout("../bin/Models/Tree/TreeInfos", std::ios::binary);

	for (auto& TI : m_TreeInfos)
	{
		SI.TT = TI.TreeType;
		SI.Pos = _float3(TI.Position);
		SI.Scale = TI.fScale;
		SI.Angle = TI.fAngle;
		fout.write((const char*)&SI, sizeof(SaveInfo));
	}
}

void CTree::Load_TreeInfos()
{
	struct SaveInfo {
		int TT;
		_float3 Pos;
		float Scale;
		float Angle;
	};
	SaveInfo SI{};

	std::ifstream fin("../bin/Models/Tree/TreeInfos", std::ios::binary);

	m_TreeInfos.reserve(150);

	TreeInfo ti;

	// 머티리얼은 나무 전부 같은 것 하나 (예전에는 나무마다 CBBinding 을 복제해 같은 인덱스를 넣었다)
	MaterialData MD{};
	XMStoreFloat4x4(&MD.MatTransform, XMMatrixIdentity());
	MD.DiffuseMapIndex = CGameInstance::Get_Instance()->Add_Texture("BarkD", L"../bin/Models/Tree/Dead_Tree_02_Bark_Base_Color.dds");
	MD.NormalMapIndex = CGameInstance::Get_Instance()->Add_Texture("BarkN", L"../bin/Models/Tree/Dead_Tree_02_Bark_Normal.dds");
	m_MaterialIndex = CGameInstance::Get_Instance()->Add_Material("BarkMat", MD);

	for (int i = 0; i<150; ++i)
	{
		fin.read((char*)&SI, sizeof(SaveInfo));
		ti.TreeType = SI.TT;
		ti.Position.x = SI.Pos.x;
		ti.Position.z = SI.Pos.z;
		ti.Position.y = SI.Pos.y;
		ti.fAngle = SI.Angle;
		ti.fScale = SI.Scale;

		if (ti.TreeType >= TREE_TYPE_COUNT)
			ti.TreeType = 0;	// 파일이 깨졌을 때 m_DrawRanges / m_VIBuffers 밖을 읽지 않게

		m_TreeInfos.push_back(ti);
	}
}

void CTree::Free()
{
	for (auto& VIBuffer : m_VIBuffers)
		Safe_Release(VIBuffer);

	// CBBinding 은 더 이상 없다 (오브젝트 버퍼는 FrameResource 소유)

	__super::Free();
}

CTree* CTree::Create()
{
	CTree* pInstance = new CTree;
	pInstance->Initialize_Prototype();
	return pInstance;
}

CRenderObject* CTree::Clone(void* pArg)
{
	CTree* pInstance = new CTree(*this);
	pInstance->Initialize(pArg);
	return pInstance;
}

CTree::TreeInfo::TreeInfo()
{
}

CTree::TreeInfo::TreeInfo(_uint type, _float2 pos)
{
	TreeType = type; Position = _float3(pos.x,0.f,pos.y); 
}
