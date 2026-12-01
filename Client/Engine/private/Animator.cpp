#include "Animator.h"
#include "SkinnedModel.h"

HRESULT CAnimator::Initialize(CSkinnedModel* pModel)
{
	if (nullptr == pModel || 0 == pModel->Get_NumBones())
		return E_FAIL;

	m_pModel = pModel;
	Safe_AddRef(m_pModel);

	m_iNumBones = m_pModel->Get_NumBones();
	m_CurrentPose.resize(m_iNumBones);
	m_PreviousPose.resize(m_iNumBones);
	m_BlendA.resize(m_iNumBones);
	m_BlendB.resize(m_iNumBones);
	m_SnapshotPose.resize(m_iNumBones);
	m_FinalPose.resize(m_iNumBones);
	m_Globals.resize(m_iNumBones);
	m_Palette.resize(m_iNumBones);

	// 아무것도 재생하지 않으면 바인드 포즈 (T 포즈)
	Reset_To_BindPose(m_FinalPose);
	Build_Palette();
	return S_OK;
}

//---------------------------------------------------------------------------
// 재생 제어
//---------------------------------------------------------------------------
void CAnimator::Play(_int iClip, _float fFadeTime, _bool bSyncPhase)
{
	if (iClip < 0 || iClip >= static_cast<_int>(m_pModel->Get_NumClips()))
		return;
	if (MOTION_CLIP == m_Current.eType && iClip == m_Current.iClip)
		return;

	MOTION Next;
	Next.eType = MOTION_CLIP;
	Next.iClip = iClip;
	Next.fTime = bSyncPhase ? Get_NormalizedTime() * Get_ClipDuration(iClip) : 0.f;

	Start_Transition(Next, fFadeTime);
}

void CAnimator::Play_BlendSpace(_float fFadeTime, _bool bSyncPhase)
{
	if (m_BlendPoints.empty() || MOTION_BLEND1D == m_Current.eType)
		return;

	if (bSyncPhase)
		m_fBlendPhase = Get_NormalizedTime();

	MOTION Next;
	Next.eType = MOTION_BLEND1D;
	Start_Transition(Next, fFadeTime);
}

void CAnimator::Set_BlendSpace1D(const vector<BLEND1D_POINT>& Points)
{
	m_BlendPoints.clear();
	for (const BLEND1D_POINT& Point : Points)
		if (Point.iClip >= 0 && Point.iClip < static_cast<_int>(m_pModel->Get_NumClips()))
			m_BlendPoints.push_back(Point);

	sort(m_BlendPoints.begin(), m_BlendPoints.end(),
		[](const BLEND1D_POINT& a, const BLEND1D_POINT& b) { return a.fParam < b.fParam; });
}

void CAnimator::Start_Transition(const MOTION& Next, _float fFadeTime)
{
	if (fFadeTime <= 0.f || MOTION_NONE == m_Current.eType)
	{
		m_Current = Next;
		m_Previous = MOTION{};
		m_fFadeDuration = 0.f;
		return;
	}

	if (Is_Fading())
	{
		// 전환 도중에 또 바뀌면: 지금 화면의 포즈(이미 두 모션이 섞인 것)를 얼려서 거기서부터 섞는다
		// 셋 이상을 동시에 섞지 않아도 튀지 않는다
		m_SnapshotPose = m_FinalPose;
		m_Previous = MOTION{};
		m_Previous.eType = MOTION_SNAPSHOT;
	}
	else
	{
		m_Previous = m_Current;		// 이전 모션은 전환이 끝날 때까지 계속 재생된다
	}

	m_Current = Next;
	m_fFadeElapsed = 0.f;
	m_fFadeDuration = fFadeTime;
}

//---------------------------------------------------------------------------
// 매 프레임
//---------------------------------------------------------------------------
void CAnimator::Update(_float fTimeDelta)
{
	const _float dt = fTimeDelta * m_fPlaybackRate;

	Advance(m_Current, dt);
	if (Is_Fading())
		Advance(m_Previous, dt);
	if (MOTION_BLEND1D == m_Current.eType || MOTION_BLEND1D == m_Previous.eType)
		Advance_BlendPhase(dt);

	Evaluate(m_Current, m_CurrentPose);

	if (Is_Fading())
	{
		m_fFadeElapsed += dt;
		Evaluate(m_Previous, m_PreviousPose);
		Blend_Poses(m_PreviousPose, m_CurrentPose, Get_FadeWeight(), m_FinalPose);

		if (m_fFadeElapsed >= m_fFadeDuration)
		{
			m_Previous = MOTION{};
			m_fFadeDuration = 0.f;
		}
	}
	else
	{
		m_FinalPose = m_CurrentPose;
	}

	Build_Palette();
}

void CAnimator::Advance(MOTION& Motion, _float fTimeDelta)
{
	if (MOTION_CLIP != Motion.eType)
		return;

	const _float fDuration = Get_ClipDuration(Motion.iClip);
	Motion.fTime += fTimeDelta;
	if (fDuration > 0.f)
	{
		Motion.fTime = fmodf(Motion.fTime, fDuration);		// 반복 재생
		if (Motion.fTime < 0.f)
			Motion.fTime += fDuration;
	}
}

void CAnimator::Advance_BlendPhase(_float fTimeDelta)
{
	// 섞이는 두 클립의 길이도 가중치대로 섞는다: Walk 1.0초, Run 0.7초를 반반 섞으면 한 주기 0.85초
	// 위상(0~1)을 같이 쓰니까 두 클립의 왼발이 항상 같은 순간에 땅에 닿는다
	_int iClipA, iClipB;
	_float fWeightB;
	Get_BlendSegment(iClipA, iClipB, fWeightB);
	if (iClipA < 0)
		return;

	const _float fDuration = Get_ClipDuration(iClipA) * (1.f - fWeightB) + Get_ClipDuration(iClipB) * fWeightB;
	if (fDuration <= 0.f)
		return;

	m_fBlendPhase += fTimeDelta / fDuration;
	m_fBlendPhase -= floorf(m_fBlendPhase);
}

void CAnimator::Evaluate(const MOTION& Motion, vector<BONE_POSE>& OutPose)
{
	switch (Motion.eType)
	{
	case MOTION_CLIP:
		Sample_Clip(Motion.iClip, Motion.fTime, OutPose);
		break;

	case MOTION_BLEND1D:
	{
		_int iClipA, iClipB;
		_float fWeightB;
		Get_BlendSegment(iClipA, iClipB, fWeightB);
		if (iClipA < 0)
		{
			Reset_To_BindPose(OutPose);
			break;
		}

		Sample_Clip(iClipA, m_fBlendPhase * Get_ClipDuration(iClipA), (iClipA == iClipB) ? OutPose : m_BlendA);
		if (iClipA != iClipB)
		{
			Sample_Clip(iClipB, m_fBlendPhase * Get_ClipDuration(iClipB), m_BlendB);
			Blend_Poses(m_BlendA, m_BlendB, fWeightB, OutPose);
		}
		break;
	}

	case MOTION_SNAPSHOT:
		OutPose = m_SnapshotPose;
		break;

	default:
		Reset_To_BindPose(OutPose);
		break;
	}
}

void CAnimator::Sample_Clip(_int iClip, _float fTime, vector<BONE_POSE>& OutPose)
{
	// 트랙이 없는 뼈(손가락 끝, 메시 노드 등)는 바인드 포즈를 그대로 쓴다
	Reset_To_BindPose(OutPose);
	m_pModel->Get_Clip(static_cast<_uint>(iClip))->Sample(fTime, m_bInterpolate, OutPose);
}

void CAnimator::Reset_To_BindPose(vector<BONE_POSE>& OutPose) const
{
	const vector<SKIN_BONE>& Bones = m_pModel->Get_Bones();
	for (_uint i = 0; i < m_iNumBones; ++i)
		OutPose[i] = Bones[i].BindPose;
}

void CAnimator::Blend_Poses(const vector<BONE_POSE>& A, const vector<BONE_POSE>& B, _float fWeightB, vector<BONE_POSE>& Out)
{
	// 뼈마다 위치/스케일은 Lerp, 회전은 Slerp. 행렬로 섞지 않는 이유는 AnimClip.h BONE_POSE 주석
	for (size_t i = 0; i < Out.size(); ++i)
	{
		XMStoreFloat3(&Out[i].vTranslation, XMVectorLerp(XMLoadFloat3(&A[i].vTranslation), XMLoadFloat3(&B[i].vTranslation), fWeightB));
		XMStoreFloat4(&Out[i].vRotation, XMQuaternionNormalize(XMQuaternionSlerp(XMLoadFloat4(&A[i].vRotation), XMLoadFloat4(&B[i].vRotation), fWeightB)));
		XMStoreFloat3(&Out[i].vScale, XMVectorLerp(XMLoadFloat3(&A[i].vScale), XMLoadFloat3(&B[i].vScale), fWeightB));
	}
}

void CAnimator::Build_Palette()
{
	const vector<SKIN_BONE>& Bones = m_pModel->Get_Bones();
	const _vector vZero = XMVectorZero();

	for (_uint i = 0; i < m_iNumBones; ++i)
	{
		const BONE_POSE& Pose = m_FinalPose[i];

		// 로컬 = S * R * T (DirectX 행 벡터 순서: 먼저 스케일, 회전, 마지막에 이동)
		_matrix Local = XMMatrixAffineTransformation(XMLoadFloat3(&Pose.vScale), vZero,
			XMLoadFloat4(&Pose.vRotation), XMLoadFloat3(&Pose.vTranslation));

		// 전역 = 로컬 * 부모 전역. 부모는 항상 앞 번호라 이미 계산되어 있다
		_matrix Global = (Bones[i].iParent < 0) ? Local : Local * XMLoadFloat4x4(&m_Globals[Bones[i].iParent]);
		XMStoreFloat4x4(&m_Globals[i], Global);

		// 팔레트 = Offset * 전역: 정점(메시 공간) → 뼈 공간(Offset) → 지금 포즈의 모델 공간(전역)
		// HLSL 은 기본 column_major 라 CPU 에서 전치해서 올린다 (상수 버퍼, 인스턴스 버퍼와 같은 규칙)
		XMStoreFloat4x4(&m_Palette[i], XMMatrixTranspose(XMLoadFloat4x4(&Bones[i].Offset) * Global));
	}
}

//---------------------------------------------------------------------------
// 조회
//---------------------------------------------------------------------------
_float CAnimator::Get_ClipDuration(_int iClip) const
{
	if (iClip < 0 || iClip >= static_cast<_int>(m_pModel->Get_NumClips()))
		return 0.f;
	return m_pModel->Get_Clip(static_cast<_uint>(iClip))->Get_Duration();
}

_float CAnimator::Get_FadeWeight() const
{
	if (!Is_Fading())
		return 1.f;

	// smoothstep: 시작과 끝에서 천천히 → 선형보다 전환 순간이 덜 티 난다
	_float t = m_fFadeElapsed / m_fFadeDuration;
	t = (t < 0.f) ? 0.f : (t > 1.f ? 1.f : t);
	return t * t * (3.f - 2.f * t);
}

_float CAnimator::Get_NormalizedTime() const
{
	switch (m_Current.eType)
	{
	case MOTION_CLIP:
	{
		const _float fDuration = Get_ClipDuration(m_Current.iClip);
		return (fDuration > 0.f) ? m_Current.fTime / fDuration : 0.f;
	}
	case MOTION_BLEND1D:
		return m_fBlendPhase;
	default:
		return 0.f;
	}
}

void CAnimator::Get_BlendSegment(_int& iClipA, _int& iClipB, _float& fWeightB) const
{
	iClipA = iClipB = -1;
	fWeightB = 0.f;
	if (m_BlendPoints.empty())
		return;

	if (m_fBlendParam <= m_BlendPoints.front().fParam)
	{
		iClipA = iClipB = m_BlendPoints.front().iClip;
		return;
	}
	if (m_fBlendParam >= m_BlendPoints.back().fParam)
	{
		iClipA = iClipB = m_BlendPoints.back().iClip;
		return;
	}

	for (size_t i = 0; i + 1 < m_BlendPoints.size(); ++i)
	{
		const BLEND1D_POINT& P0 = m_BlendPoints[i];
		const BLEND1D_POINT& P1 = m_BlendPoints[i + 1];
		if (m_fBlendParam < P1.fParam)
		{
			iClipA = P0.iClip;
			iClipB = P1.iClip;
			fWeightB = (m_fBlendParam - P0.fParam) / (P1.fParam - P0.fParam);
			return;
		}
	}
}

CAnimator* CAnimator::Create(CSkinnedModel* pModel)
{
	CAnimator* pInstance = new CAnimator();

	if (FAILED(pInstance->Initialize(pModel)))
	{
		MSG_BOX("Failed to Created : CAnimator");
		Safe_Release(pInstance);
	}

	return pInstance;
}

void CAnimator::Free()
{
	Safe_Release(m_pModel);
}
