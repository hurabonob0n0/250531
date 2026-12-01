#include "AnimClip.h"

namespace
{
	/* 시간 t 를 사이에 둔 두 키 i0, i1 과 그 사이 비율을 찾는다.
	   키는 시간순이라 이분 탐색(upper_bound): t 보다 '큰' 첫 키가 i1, 그 앞이 i0.
	   클립 처음보다 앞이거나 끝보다 뒤면 그 끝 키 하나로 고정한다. */
	template<typename KEY>
	void Find_Keys(const vector<KEY>& Keys, _float t, size_t& i0, size_t& i1, _float& fRatio)
	{
		if (Keys.size() == 1 || t <= Keys.front().fTime)
		{
			i0 = i1 = 0;
			fRatio = 0.f;
			return;
		}
		if (t >= Keys.back().fTime)
		{
			i0 = i1 = Keys.size() - 1;
			fRatio = 0.f;
			return;
		}

		auto iter = upper_bound(Keys.begin(), Keys.end(), t,
			[](_float fValue, const KEY& Key) { return fValue < Key.fTime; });
		i1 = static_cast<size_t>(iter - Keys.begin());
		i0 = i1 - 1;
		fRatio = (t - Keys[i0].fTime) / (Keys[i1].fTime - Keys[i0].fTime);
	}

	_vector Load_Vec3(const float v[3]) { return XMVectorSet(v[0], v[1], v[2], 0.f); }
	_vector Load_Quat(const float q[4]) { return XMVectorSet(q[0], q[1], q[2], q[3]); }

	template<typename T>
	bool Read_Array(std::ifstream& fin, vector<T>& Out, uint32_t iCount)
	{
		Out.resize(iCount);
		if (iCount > 0)
			fin.read(reinterpret_cast<char*>(Out.data()), std::streamsize(sizeof(T) * iCount));
		return static_cast<bool>(fin);
	}
}

void CAnimClip::Sample(_float fTime, _bool bInterpolate, vector<BONE_POSE>& Pose) const
{
	size_t i0, i1;
	_float fRatio;

	for (const TRACK& Track : m_Tracks)
	{
		BONE_POSE& Out = Pose[Track.iBoneIndex];

		// 위치: 선형 보간 (Lerp)
		if (!Track.PosKeys.empty())
		{
			Find_Keys(Track.PosKeys, fTime, i0, i1, fRatio);
			_vector v = Load_Vec3(Track.PosKeys[i0].v);
			if (bInterpolate && i0 != i1)
				v = XMVectorLerp(v, Load_Vec3(Track.PosKeys[i1].v), fRatio);
			XMStoreFloat3(&Out.vTranslation, v);
		}

		// 회전: 구면 선형 보간 (Slerp). 쿼터니언을 성분별로 Lerp 하면 길이가 1에서 벗어나고 각속도가 일정하지 않다
		// XMQuaternionSlerp 는 내적이 음수면 한쪽 부호를 뒤집어 짧은 쪽으로 돈다 (q 와 -q 는 같은 회전)
		if (!Track.RotKeys.empty())
		{
			Find_Keys(Track.RotKeys, fTime, i0, i1, fRatio);
			_vector q = Load_Quat(Track.RotKeys[i0].q);
			if (bInterpolate && i0 != i1)
				q = XMQuaternionSlerp(q, Load_Quat(Track.RotKeys[i1].q), fRatio);
			XMStoreFloat4(&Out.vRotation, XMQuaternionNormalize(q));
		}

		// 스케일: Lerp
		if (!Track.ScaleKeys.empty())
		{
			Find_Keys(Track.ScaleKeys, fTime, i0, i1, fRatio);
			_vector s = Load_Vec3(Track.ScaleKeys[i0].v);
			if (bInterpolate && i0 != i1)
				s = XMVectorLerp(s, Load_Vec3(Track.ScaleKeys[i1].v), fRatio);
			XMStoreFloat3(&Out.vScale, s);
		}
	}
}

HRESULT CAnimClip::Load(const string& strPath, const vector<string>& BoneNames)
{
	std::ifstream fin(strPath, std::ios::binary);
	if (!fin.is_open())
	{
		MessageBoxA(nullptr, ("Failed to open animation clip:\n" + strPath).c_str(), "CAnimClip", MB_OK);
		return E_FAIL;
	}

	ANM_HEADER Header{};
	fin.read(reinterpret_cast<char*>(&Header), sizeof(Header));
	if (!fin || 0 != memcmp(Header.szMagic, ANM_MAGIC, 4) || ANM_VERSION != Header.iVersion)
	{
		MessageBoxA(nullptr, ("Not a .anm file or old version (bake it again with Tools/SkinBaker):\n" + strPath).c_str(), "CAnimClip", MB_OK);
		return E_FAIL;
	}

	m_strName = Header.szName;
	m_fDuration = Header.fDuration;
	m_iNumTracksInFile = Header.iNumTracks;

	// 뼈 이름 → 번호 (트랙 수만큼 찾으니 한 번 맵으로 만든다)
	unordered_map<string, _int> BoneIndex;
	for (size_t i = 0; i < BoneNames.size(); ++i)
		BoneIndex.emplace(BoneNames[i], static_cast<_int>(i));

	m_Tracks.reserve(Header.iNumTracks);
	for (uint32_t i = 0; i < Header.iNumTracks; ++i)
	{
		ANM_TRACK_HEADER TrackHeader{};
		fin.read(reinterpret_cast<char*>(&TrackHeader), sizeof(TrackHeader));

		TRACK Track;
		if (!Read_Array(fin, Track.PosKeys, TrackHeader.iNumPosKeys) ||
			!Read_Array(fin, Track.RotKeys, TrackHeader.iNumRotKeys) ||
			!Read_Array(fin, Track.ScaleKeys, TrackHeader.iNumScaleKeys))
		{
			MessageBoxA(nullptr, ("Animation clip is truncated:\n" + strPath).c_str(), "CAnimClip", MB_OK);
			return E_FAIL;
		}

		auto iter = BoneIndex.find(TrackHeader.szBoneName);
		if (iter == BoneIndex.end())
		{
			// 모델에 없는 뼈 (예: HeadTop_End 같은 끝 노드가 한쪽 파일에만 있는 경우). 그려지는 데 영향 없음
			OutputDebugStringA(("[CAnimClip] " + m_strName + ": no bone named " + TrackHeader.szBoneName + ", track skipped\n").c_str());
			continue;
		}

		Track.iBoneIndex = iter->second;
		m_Tracks.push_back(std::move(Track));
	}

	return S_OK;
}

CAnimClip* CAnimClip::Create(const string& strPath, const vector<string>& BoneNames)
{
	CAnimClip* pInstance = new CAnimClip();

	if (FAILED(pInstance->Load(strPath, BoneNames)))
	{
		Safe_Release(pInstance);
		return nullptr;
	}

	return pInstance;
}

void CAnimClip::Free()
{
	m_Tracks.clear();
}
