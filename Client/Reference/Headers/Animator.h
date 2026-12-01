#pragma once

/*===========================================================================
    CAnimator : 스키닝 모델 한 마리의 애니메이션 재생기 (3주차)

    한 프레임의 흐름 (Update)
      1) 재생 중인 '모션'의 시간을 dt 만큼 진행한다
         모션 = 클립 하나 | 1D 블렌드 스페이스(Idle-Walk-Run) | 멈춘 포즈(스냅샷)
      2) 모션마다 로컬 포즈(뼈별 T/R/S)를 만든다. 클립은 키프레임 사이를 Lerp/Slerp
      3) 전환 중이면 이전 모션 포즈와 새 모션 포즈를 섞는다 (크로스페이드)
      4) 로컬 → 전역: 전역[i] = 로컬[i] * 전역[부모]  (부모가 항상 앞 번호라 한 번에 된다)
      5) 팔레트[i] = Offset[i] * 전역[i]  → 정점 셰이더가 정점에 곱한다

    포즈를 섞는 곳은 두 군데
      - 크로스페이드: 클립 A 에서 B 로 바꿀 때 0.2초 동안 A 와 B 를 같이 재생하며 가중치를 0→1
      - 1D 블렌드 스페이스: 속도 같은 값 하나로 이웃한 두 클립을 섞는다 (속도 1.0 = Walk 70% + Run 30% 같은 식)
        걷기/달리기는 길이가 달라서 그냥 섞으면 발이 엇갈린다 → '정규화 시간(0~1, 위상)'을 공유한다
===========================================================================*/
#include "Base.h"
#include "AnimClip.h"

BEGIN(Engine)

class CSkinnedModel;

class ENGINE_DLL CAnimator final : public CBase
{
public:
	enum MOTION_TYPE { MOTION_NONE, MOTION_CLIP, MOTION_BLEND1D, MOTION_SNAPSHOT };

	struct BLEND1D_POINT
	{
		_int	iClip;
		_float	fParam;		// 이 클립이 100% 가 되는 값 (예: 속도 0 = Idle, 1.5 = Walk, 4.5 = Run)
	};

private:
	CAnimator() = default;
	virtual ~CAnimator() = default;

public:
	/* 클립 하나로 전환. fFadeTime 동안 지금 포즈와 섞는다 (0 이면 바로 바뀜)
	   bSyncPhase = true 면 새 클립을 처음부터가 아니라 지금과 같은 정규화 시간에서 시작 (걷기 → 달리기 발 맞춤) */
	void Play(_int iClip, _float fFadeTime = 0.2f, _bool bSyncPhase = false);

	/* 1D 블렌드 스페이스로 전환 (Set_BlendSpace1D 로 먼저 점들을 넣어 둘 것) */
	void Play_BlendSpace(_float fFadeTime = 0.2f, _bool bSyncPhase = true);
	void Set_BlendSpace1D(const vector<BLEND1D_POINT>& Points);	// fParam 오름차순으로 정렬해서 저장
	void Set_BlendParameter(_float fValue) { m_fBlendParam = fValue; }

	void Set_Interpolation(_bool bEnable) { m_bInterpolate = bEnable; }
	_bool Get_Interpolation() const { return m_bInterpolate; }
	void Set_PlaybackRate(_float fRate) { m_fPlaybackRate = fRate; }
	_float Get_PlaybackRate() const { return m_fPlaybackRate; }

	void Update(_float fTimeDelta);

public:
	/* HLSL 로 바로 올릴 수 있게 전치해 둔 팔레트 (뼈 개수만큼) */
	const vector<_float4x4>& Get_Palette() const { return m_Palette; }
	/* 뼈의 모델 공간 행렬 (무기를 손에 붙이는 등) */
	_matrix Get_BoneGlobal(_uint iBone) const { return XMLoadFloat4x4(&m_Globals[iBone]); }

public:	// 상태 표시용
	MOTION_TYPE	Get_CurrentType() const { return m_Current.eType; }
	_int		Get_CurrentClip() const { return m_Current.iClip; }
	_int		Get_PreviousClip() const { return m_Previous.iClip; }
	MOTION_TYPE	Get_PreviousType() const { return m_Previous.eType; }
	_bool		Is_Fading() const { return MOTION_NONE != m_Previous.eType && m_fFadeDuration > 0.f; }
	_float		Get_FadeWeight() const;				// 새 모션 쪽 가중치 0~1 (전환 중이 아니면 1)
	_float		Get_NormalizedTime() const;			// 지금 모션의 위상 0~1
	void		Get_BlendSegment(_int& iClipA, _int& iClipB, _float& fWeightB) const;

private:
	struct MOTION
	{
		MOTION_TYPE	eType = MOTION_NONE;
		_int		iClip = -1;
		_float		fTime = 0.f;		// 클립 모션의 재생 위치(초)
	};

	CSkinnedModel*			m_pModel = nullptr;
	_uint					m_iNumBones = 0;

	MOTION					m_Current;
	MOTION					m_Previous;			// 크로스페이드 중에만 MOTION_NONE 이 아니다
	_float					m_fFadeElapsed = 0.f;
	_float					m_fFadeDuration = 0.f;

	vector<BLEND1D_POINT>	m_BlendPoints;
	_float					m_fBlendParam = 0.f;
	_float					m_fBlendPhase = 0.f;	// 블렌드 스페이스가 공유하는 정규화 시간

	_bool					m_bInterpolate = true;
	_float					m_fPlaybackRate = 1.f;

	// 매 프레임 쓰는 버퍼 (할당을 피하려고 미리 뼈 개수만큼 잡아 둔다)
	vector<BONE_POSE>		m_CurrentPose;
	vector<BONE_POSE>		m_PreviousPose;
	vector<BONE_POSE>		m_BlendA;
	vector<BONE_POSE>		m_BlendB;
	vector<BONE_POSE>		m_SnapshotPose;
	vector<BONE_POSE>		m_FinalPose;
	vector<_float4x4>		m_Globals;
	vector<_float4x4>		m_Palette;

private:
	HRESULT Initialize(CSkinnedModel* pModel);
	void Start_Transition(const MOTION& Next, _float fFadeTime);
	void Advance(MOTION& Motion, _float fTimeDelta);
	void Advance_BlendPhase(_float fTimeDelta);
	void Evaluate(const MOTION& Motion, vector<BONE_POSE>& OutPose);
	void Sample_Clip(_int iClip, _float fTime, vector<BONE_POSE>& OutPose);
	void Reset_To_BindPose(vector<BONE_POSE>& OutPose) const;
	void Build_Palette();
	_float Get_ClipDuration(_int iClip) const;

	static void Blend_Poses(const vector<BONE_POSE>& A, const vector<BONE_POSE>& B, _float fWeightB, vector<BONE_POSE>& Out);

public:
	static CAnimator* Create(CSkinnedModel* pModel);
	virtual void Free() override;
};

END
