#pragma once
#include "Client_Defines.h"
#include "RenderObject.h"

BEGIN(Engine)
class CSkinnedModel;
class CAnimator;
class CBBinding;
END

BEGIN(Client)

class CTerrain;

/*===========================================================================
    CCharacter : Mixamo 스키닝 캐릭터 (3주차 시연용)

    오프라인 맵에서 탱크 근처 원을 따라 걷고 뛴다. 두 가지 모드를 U 키로 오간다.
      속도 블렌드  : J/K 로 목표 속도를 바꾸면 실제 속도가 천천히 따라가고,
                    애니메이션은 그 속도로 Idle-Walk-Run 을 섞는다 (1D 블렌드 스페이스)
      상태 전환    : O 키로 Idle → Walk → Run → (다른 클립) 을 크로스페이드로 바꾼다
    I = 키프레임 보간 끄기/켜기, 9 = 슬로 모션, 0 = 크로스페이드 시간 바꾸기

    그리는 쪽: LateTick 에서 팔레트를 FrameResource 에 올리고, Render 에서 slot 10 에 그 주소를 건다.
    RG_SKINNED 그룹이라 그림자 / Forward / G-Buffer 패스가 각자 스키닝 PSO 로 Render 를 부른다.
===========================================================================*/
class CCharacter : public CRenderObject
{
public:
	CCharacter();
	CCharacter(CCharacter& rhs);
	virtual ~CCharacter() = default;

public:
	virtual HRESULT Initialize_Prototype() override;
	virtual HRESULT Initialize(void* pArg) override;
	virtual void Tick(float fTimeDelta) override;
	virtual void LateTick(float fTimeDelta) override;
	virtual void Render() override;

private:
	void Handle_Keys();
	void Update_Movement(float fTimeDelta);
	void Update_StatusText();
	void Add_BoneLines();		// 8주차: 부모 → 자식 선 + 관절마다 짧은 축 3개 (회전 보간 확인용)
	float Get_StateSpeed(int iClip) const;		// 상태 모드에서 클립마다 움직일 속도

private:
	CSkinnedModel*		m_pModel = nullptr;
	CAnimator*			m_pAnimator = nullptr;
	vector<CBBinding*>	m_MeshCBs;					// 메시마다 머티리얼이 달라서 오브젝트 상수 버퍼도 메시마다
	vector<_uint>		m_MeshMaterials;			// GPU 주도 렌더링: 메시별 ObjectData.MaterialIndex
	CTerrain*			m_pTerrain = nullptr;

	int					m_iIdle = -1, m_iWalk = -1, m_iRun = -1;
	vector<int>			m_StateCycle;				// O 키 순서: Idle, Walk, Run, 그 밖의 클립
	int					m_iStateCursor = 0;

	bool				m_bBlendMode = true;
	float				m_fTargetSpeed = 0.f;
	float				m_fSpeed = 0.f;
	float				m_fAngle = 0.f;				// 원 위의 위치 (라디안)
	float				m_fFadeTime = 0.2f;
	bool				m_bSlowMotion = false;
	bool				m_bShowBones = false;		// 8주차 F11: 뼈 디버그 선

	float				m_fScale = 1.f;				// 모델 높이를 CHARACTER_HEIGHT 로 맞추는 배율
	float				m_fFootOffset = 0.f;		// 바인드 포즈 발바닥(AABB 아래)을 지면에 붙이는 높이
	_float4x4			m_WorldMatrix;

	bool						m_bPaletteReady = false;
	D3D12_GPU_VIRTUAL_ADDRESS	m_PaletteAddress = 0;

public:
	void Free() override;
	static CCharacter* Create();
	CRenderObject* Clone(void* pArg) override;
};

END
