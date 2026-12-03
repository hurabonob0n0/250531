#pragma once

/* 애니메이션 클립 하나 (3주차 스키닝). .anm 파일(SkinBaker 가 FBX 에서 구운 것)을 읽는다.
   형식은 SkinnedBinary.h. 트랙 = 뼈 하나의 위치/회전/스케일 키 목록. */
#include "Base.h"
#include "SkinnedBinary.h"

BEGIN(Engine)

/* 뼈 하나의 로컬 포즈 (부모 기준). 행렬이 아니라 T/R/S 로 들고 있어야 두 포즈를 섞을 수 있다
   (행렬을 그대로 Lerp 하면 회전이 찌그러진다 → 회전은 쿼터니언 Slerp, 위치/스케일은 Lerp) */
struct BONE_POSE
{
	_float3		vTranslation = { 0.f, 0.f, 0.f };
	_float4		vRotation = { 0.f, 0.f, 0.f, 1.f };	// 쿼터니언 x y z w
	_float3		vScale = { 1.f, 1.f, 1.f };
};

class ENGINE_DLL CAnimClip final : public CBase
{
private:
	CAnimClip() = default;
	virtual ~CAnimClip() = default;

public:
	const string&	Get_Name() const { return m_strName; }
	_float			Get_Duration() const { return m_fDuration; }
	_uint			Get_NumTracks() const { return m_iNumTracksInFile; }
	_uint			Get_NumBoundTracks() const { return static_cast<_uint>(m_Tracks.size()); }

	/* fTime(초) 의 포즈를 Pose 에 쓴다. 트랙이 있는 뼈만 덮어쓰고 나머지는 호출한 쪽이 넣어 둔 값(바인드 포즈) 그대로.
	   bInterpolate = false 면 보간 없이 직전 키를 그대로 쓴다 (보간 on/off 비교용) */
	void Sample(_float fTime, _bool bInterpolate, vector<BONE_POSE>& Pose) const;

private:
	struct TRACK
	{
		_int					iBoneIndex = -1;	// 모델 스켈레톤의 뼈 번호 (로드할 때 이름으로 찾아 둔다)
		vector<ANM_VEC_KEY>		PosKeys;
		vector<ANM_QUAT_KEY>	RotKeys;
		vector<ANM_VEC_KEY>		ScaleKeys;
	};

	string			m_strName;
	_float			m_fDuration = 0.f;
	_uint			m_iNumTracksInFile = 0;
	vector<TRACK>	m_Tracks;		// 모델에 있는 뼈의 트랙만

private:
	HRESULT Load(const string& strPath, const vector<string>& BoneNames);

public:
	/* BoneNames = 이 클립을 붙일 모델의 뼈 이름 (CSkinnedModel 순서). 이름이 없는 트랙은 버린다 */
	static CAnimClip* Create(const string& strPath, const vector<string>& BoneNames);
	virtual void Free() override;
};

END
