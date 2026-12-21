#include "Client_pch.h"
#include "Tree.h"
#include "Terrain.h"
#include "GameInstance.h"
#include <random>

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
	// 렌더 그룹 없음 (GPU 주도 렌더링 2단계): LateTick 에서 Submit_Instance 만 하고 렌더러가 ExecuteIndirect 로 그린다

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
	Generate_MeasureTrees();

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

	// [측정] F5: 나무 수 x1 → x10 → x100 → x1
	if (m_GameInstance->Key_Down(VK_F5))
	{
		m_MeasureScale = (m_MeasureScale == 1) ? 10 : (m_MeasureScale == 10) ? 100 : 1;
		Update_MeasureText();
		m_StaticDirty = true;	// 6주차: 그릴 나무 수가 바뀌었으니 정적 등록을 다시
	}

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
	// __super::LateTick 을 부르지 않는다: 그건 렌더 그룹 등록만 하는데, 나무는 Submit_Instance 로 그린다 (GPU 주도 렌더링 2단계)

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

	// 6주차: 서 있는 나무는 GPU 에 상주 (집합이 바뀐 프레임에만 다시 등록). 매 프레임은 쓰러지는 나무만 제출한다.
	// 쓰러진 나무를 지워도(위 erase) 정적 등록은 그대로다: 쓰러지기 시작할 때 이미 정적에서 뺐다
	if (m_StaticDirty)
		Register_Static();
	Submit_Falling();
}

ObjectData CTree::Make_ObjectData(TreeInfo& TI)
{
	Make_TransformMatrix(TI);

	ObjectData data{};
	XMStoreFloat4x4(&data.World, XMMatrixTranspose(m_TransformCom->Get_WorldMatrix()));	// CBBinding::Set_WorldMatrix 와 같이 전치 (HLSL column_major)
	data.MaterialIndex = m_MaterialIndex;
	// UVScaleOffset 기본값 (1,1,0,0) = 예전 m_TexCoordTransformCom(단위 행렬)과 같다
	return data;
}

void CTree::Submit_Tree(TreeInfo& TI, bool bStatic)
{
	const ObjectData data = Make_ObjectData(TI);
	// 메시 인덱스는 예전과 같다: 종류 0, 1 은 메시 1 과 3, 나머지는 메시 1
	CVIBuffer* meshes[2] = { m_VIBuffers[TI.TreeType]->Get_Mesh(1),
		(TI.TreeType == 0 || TI.TreeType == 1) ? m_VIBuffers[TI.TreeType]->Get_Mesh(3) : nullptr };
	for (CVIBuffer* pMesh : meshes)
	{
		if (pMesh == nullptr)
			continue;
		if (bStatic)
			m_RendererCom->Submit_Static(this, pMesh, data);	// 기본 SUBMIT_DESC = IP_DEFAULT, 그림자 + 메인
		else
			m_RendererCom->Submit_Instance(pMesh, data);
	}
}

// 서 있는 나무 전부를 정적으로 다시 등록한다. 행렬 계산·경계 구 계산은 여기서 한 번만 (예전에는 매 프레임 15,000번)
void CTree::Register_Static()
{
	m_StaticDirty = false;
	m_RendererCom->Clear_Static(this);
	m_ActiveCount = min(m_TreeInfos.size(), m_BaseCount * m_MeasureScale);
	for (size_t i = 0; i < m_ActiveCount; ++i)
	{
		if (!m_TreeInfos[i].isColl)
			Submit_Tree(m_TreeInfos[i], true);
	}
}

void CTree::Submit_Falling()
{
	for (size_t i = 0; i < m_ActiveCount && i < m_TreeInfos.size(); ++i)
	{
		if (m_TreeInfos[i].isColl)
			Submit_Tree(m_TreeInfos[i], false);	// ColTime 으로 매 프레임 기울기가 바뀐다 → 동적
	}
}

void CTree::Render()
{
	// 아무것도 안 한다: 렌더 그룹에 등록하지 않아 불리지 않는다 (Submit_Instances 참고)
}

void CTree::Set_Col_Tree(int index, _float2 ColPos)
{
	if (!m_TreeInfos[index].isColl)
		m_StaticDirty = true;	// 6주차: 이 나무를 정적에서 빼고 동적으로 (쓰러지는 동안 행렬이 바뀐다)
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
			ti.TreeType = 0;	// 파일이 깨졌을 때 m_VIBuffers 밖을 읽지 않게

		m_TreeInfos.push_back(ti);
	}
}

void CTree::Free()
{
	if (m_RendererCom != nullptr)
		m_RendererCom->Clear_Static(this);	// 6주차: 렌더러가 이 나무들을 계속 그리지 않게 (렌더러는 공유 객체라 나무보다 오래 산다)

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

// [측정] 처음 150그루 뒤에 x100 까지 쓸 나무를 미리 만든다. 고정 씨앗이라 measure-before 브랜치(예전 경로)와 배치가 같다
void CTree::Generate_MeasureTrees()
{
	m_BaseCount = m_TreeInfos.size();
	if (m_BaseCount == 0 || m_Terrain == nullptr)
		return;

	std::mt19937 rng(20261210u);
	std::uniform_int_distribution<int> typeDist(0, TREE_TYPE_COUNT - 1);
	std::uniform_real_distribution<float> posDist(-600.f, 600.f);
	std::uniform_real_distribution<float> scaleDist(0.5f, 1.f);
	std::uniform_real_distribution<float> angleDist(0.f, 360.f);

	m_TreeInfos.reserve(m_BaseCount * 100);
	for (size_t i = m_BaseCount; i < m_BaseCount * 100; ++i)
	{
		TreeInfo ti(static_cast<_uint>(typeDist(rng)), _float2(posDist(rng), posDist(rng)));
		ti.fScale = scaleDist(rng);
		ti.fAngle = angleDist(rng);
		ti.Set_Y(m_Terrain->Get_Terrain_Heights(ti.Position.x, ti.Position.z));
		m_TreeInfos.push_back(ti);
	}
	Update_MeasureText();
}

void CTree::Update_MeasureText()
{
	const size_t count = min(m_TreeInfos.size(), m_BaseCount * m_MeasureScale);
	m_RendererCom->Set_StatusMeasureText(L"나무 [F5]                   : x" + std::to_wstring(m_MeasureScale) + L" = " + std::to_wstring(count) + L"그루");
}

CTree::TreeInfo::TreeInfo()
{
}

CTree::TreeInfo::TreeInfo(_uint type, _float2 pos)
{
	TreeType = type; Position = _float3(pos.x,0.f,pos.y); 
}
