#pragma once
#include "Client_Defines.h"
#include "RenderObject.h"

BEGIN(Engine)
class CMeshModel;
END

BEGIN(Client)

/* 나무 150그루. GPU 주도 렌더링
   예전: 나무마다 CBBinding(b0) 하나 + Draw 1~2번 (그림자·메인 패스마다 반복)
   1단계: 오브젝트 버퍼(StructuredBuffer<ObjectData>)에 종류별로 채우고 종류마다 DrawIndexedInstanced
   2단계: Draw 를 직접 안 부른다. LateTick 에서 나무마다 CRenderer::Submit_Instance(메시, 데이터) 만 하고,
          렌더러가 모든 제출분을 메시별로 모아 ExecuteIndirect 한 번으로 그린다. 렌더 그룹에도 등록 안 함
   6주차(지금) 정적 오브젝트 GPU 상주: 서 있는 나무는 Submit_Static 으로 한 번만 등록한다 (렌더러가 Default 힙에 올려 두고
          매 프레임 컬링 CS 만 돌린다). 매 프레임 제출하는 것은 쓰러지는 나무(isColl)뿐.
          나무 집합이 바뀔 때(F5, 쓰러지기 시작)만 다시 등록 = 렌더러가 GPU 를 기다린 뒤 버퍼를 다시 만든다 */
class CTree : public CRenderObject
{
	enum { TREE_TYPE_COUNT = 6 };

	struct TreeInfo {
		TreeInfo();
		TreeInfo(_uint type, _float2 pos);
		_uint TreeType;
		_float3 Position;
		float fAngle;
		float fScale;
		bool isColl = false;
		float ColTime = 0.f;
		_float2 ColPos;

		void Set_Y(float y) { Position.y = y; }
	};

public:
	CTree();
	CTree(CTree& rhs);
	virtual ~CTree() = default;

public:
	virtual HRESULT Initialize_Prototype();
	virtual HRESULT Initialize(void* pArg);
	virtual void Tick(float fTimeDelta);
	virtual void LateTick(float fTimeDelta);
	virtual void Render();

public:
	void Set_Col_Tree(int index, _float2 ColPos );

private:
	void Make_TransformMatrix(TreeInfo TI) {
		m_TransformCom->Identity();
		m_TransformCom->Set_Scale(0.01f * TI.fScale);

		m_TransformCom->Turn(m_TransformCom->Get_State(CTransform::STATE_UP), XMConvertToRadians(TI.fAngle));

		_vector fallAxis = XMVector3Cross( XMVector4Normalize(XMVectorSet(-1.f, 0.f, -1.f, 0.f)), XMVector4Normalize(m_TransformCom->Get_State(CTransform::STATE_UP)));

		m_TransformCom->Turn(fallAxis, XMConvertToRadians(TI.ColTime) * 30.f);
		
		m_TransformCom->Set_State(CTransform::STATE_POSITION, XMVectorSet(TI.Position.x, TI.Position.y, TI.Position.z, 1.f));
	}

private:
	void Save_TreeInfos();
	void Load_TreeInfos();
	ObjectData Make_ObjectData(TreeInfo& TI);
	void Submit_Tree(TreeInfo& TI, bool bStatic);	// 종류 0, 1 은 메시 두 개
	void Register_Static();		// 서 있는 나무 전부 Submit_Static (집합이 바뀔 때만)
	void Submit_Falling();		// LateTick: 쓰러지는 나무만 Submit_Instance
	void Generate_MeasureTrees();	// [측정] F5 용 추가 나무 (고정 씨앗, measure-before 브랜치와 같은 배치)
	void Update_MeasureText();

private:
	vector< CMeshModel*> m_VIBuffers;

	class CTerrain* m_Terrain;

	vector<TreeInfo> m_TreeInfos;

	_uint		m_MaterialIndex = 0;			// 나무 전부 "BarkMat" 하나 (예전에는 CBBinding 150개에 같은 값을 넣었다)

	_uint		m_Test = 0;

	// [측정] F5: 나무 수 x1 / x10 / x100. 처음 150그루 + 미리 만든 추가분 중 앞에서부터 m_ActiveCount 개만 그린다
	size_t		m_BaseCount = 0;
	size_t		m_ActiveCount = 0;
	_uint		m_MeasureScale = 1;

	bool		m_StaticDirty = true;		// 6주차: 다음 LateTick 에서 정적 등록을 다시 한다

public:
	void Free() override;
	static CTree* Create();
	CRenderObject* Clone(void* pArg);

};

END