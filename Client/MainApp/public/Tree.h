#pragma once
#include "Client_Defines.h"
#include "RenderObject.h"

BEGIN(Engine)
class CMeshModel;
END

BEGIN(Client)

/* 나무 150그루. GPU 주도 렌더링 1단계 (RG_INSTANCED):
   예전에는 나무마다 CBBinding(b0) 하나 + Draw 1~2번 (그림자·메인 패스마다 반복)이었다.
   지금은 LateTick 에서 나무 데이터를 FrameResource 의 오브젝트 버퍼(StructuredBuffer<ObjectData>)에 종류별로 이어 붙이고,
   Render() 에서 종류(메시)마다 DrawIndexedInstanced 한 번. 셰이더는 gObjectData[gObjectBase + SV_InstanceID] 로 읽는다 */
class CTree : public CRenderObject
{
	enum { TREE_TYPE_COUNT = 6 };

	/* 종류 하나가 오브젝트 버퍼에서 차지하는 구간 (이번 프레임) */
	struct DrawRange {
		_uint First = 0;	// 이 나무의 첫 칸 = m_ObjectBase + First
		_uint Count = 0;
	};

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
	void Upload_ObjectData();	// LateTick: 이번 프레임 오브젝트 버퍼에 나무 데이터를 종류별로 채운다

private:
	vector< CMeshModel*> m_VIBuffers;

	class CTerrain* m_Terrain;

	vector<TreeInfo> m_TreeInfos;

	_uint		m_MaterialIndex = 0;			// 나무 전부 "BarkMat" 하나 (예전에는 CBBinding 150개에 같은 값을 넣었다)
	_int		m_ObjectBase = -1;				// 이번 프레임 오브젝트 버퍼 첫 칸. -1 = 못 받음 (안 그린다)
	DrawRange	m_DrawRanges[TREE_TYPE_COUNT];

	_uint		m_Test = 0;

public:
	void Free() override;
	static CTree* Create();
	CRenderObject* Clone(void* pArg);

};

END