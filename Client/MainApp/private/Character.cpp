#include "Client_pch.h"
#include "Character.h"
#include "GameInstance.h"
#include "Terrain.h"
#include "SkinnedModel.h"
#include "Animator.h"
#include "FrameResource.h"

namespace
{
	// 캐릭터 키 (월드 단위). 탱크 모델이 cm → 0.01 배라 월드 1 = 약 1m
	const float CHARACTER_HEIGHT = 1.8f;

	// Mixamo 캐릭터는 FBX(오른손 좌표계)에서 +Z 를 본다. SkinBaker 가 왼손 좌표계로 바꾸며 Z 를 뒤집으니 -Z 를 보게 된다
	// → 180도 돌려서 +Z 가 앞이 되게 한 다음 이동 방향으로 돌린다. 뒤로 걸으면(문워크) 0 으로 바꿀 것
	const float CHARACTER_MODEL_YAW_OFFSET = XM_PI;

	// 원 궤도 (오프라인 탱크 시작 위치 (10, 40, 10) 근처)
	const float CIRCLE_CENTER_X = 22.f;
	const float CIRCLE_CENTER_Z = 22.f;
	const float CIRCLE_RADIUS = 5.f;

	// 클립 하나가 100% 일 때의 이동 속도 (월드 단위/초). 발이 미끄러지면 여기를 조절
	const float WALK_SPEED = 1.5f;
	const float RUN_SPEED = 4.5f;

	const float FADE_TIMES[] = { 0.2f, 0.5f, 1.0f, 0.f };
}

CCharacter::CCharacter() : CRenderObject()
{
}

CCharacter::CCharacter(CCharacter& rhs) : CRenderObject(rhs)
{
}

HRESULT CCharacter::Initialize_Prototype()
{
	__super::Initialize_Prototype();
	return S_OK;
}

HRESULT CCharacter::Initialize(void* pArg)
{
	m_RG = CRenderer::RG_SKINNED;

	__super::Initialize(pArg);

	m_pModel = static_cast<CSkinnedModel*>(m_GameInstance->Get_Component("CharacterModel"));
	if (nullptr == m_pModel)
		return E_FAIL;

	m_pAnimator = CAnimator::Create(m_pModel);
	m_pTerrain = static_cast<CTerrain*>(m_GameInstance->GetGameObject("Terrain", 0));

	// 머티리얼: .skm 의 머티리얼마다 텍스처 2장(디퓨즈, 노멀)을 등록하고 MaterialData 를 만든다
	vector<_uint> MaterialIndices;
	for (_uint i = 0; i < m_pModel->Get_NumMaterials(); ++i)
	{
		const SKIN_MATERIAL& SkinMat = m_pModel->Get_Material(i);

		MaterialData MD{};
		MD.DiffuseAlbedo = SkinMat.vDiffuseColor;
		MD.FresnelR0 = _float3(0.04f, 0.04f, 0.04f);	// 비금속 (피부, 천)
		MD.Roughness = 0.6f;
		XMStoreFloat4x4(&MD.MatTransform, XMMatrixIdentity());
		MD.DiffuseMapIndex = m_GameInstance->Add_Texture(SkinMat.strDiffuseName, SkinMat.strDiffusePath.c_str());
		MD.NormalMapIndex = m_GameInstance->Add_Texture(SkinMat.strNormalName, SkinMat.strNormalPath.c_str());

		MaterialIndices.push_back(m_GameInstance->Add_Material("Character_m" + to_string(i), MD));
	}

	for (_uint i = 0; i < m_pModel->Get_NumMeshes(); ++i)
	{
		CBBinding* pCB = static_cast<CBBinding*>(m_GameInstance->Get_Component("CBBindingCom", nullptr));
		const _uint iMat = m_pModel->Get_MeshMaterialIndex(i);
		pCB->Set_MaterialIndex(iMat < MaterialIndices.size() ? MaterialIndices[iMat] : 0);
		m_MeshMaterials.push_back(iMat < MaterialIndices.size() ? MaterialIndices[iMat] : 0);
		pCB->Set_TexCoordMatrix(XMMatrixIdentity());
		m_MeshCBs.push_back(pCB);
	}

	// 모델 크기: 바인드 포즈 AABB 높이를 CHARACTER_HEIGHT 로 (Mixamo 는 cm 라서 보통 0.01 근처가 나온다)
	const _float3 vMin = m_pModel->Get_BoundsMin();
	const _float3 vMax = m_pModel->Get_BoundsMax();
	const float fHeight = vMax.y - vMin.y;
	m_fScale = (fHeight > 1e-4f) ? CHARACTER_HEIGHT / fHeight : 1.f;
	m_fFootOffset = -vMin.y * m_fScale;

	// 클립: Idle / Walk / Run 이름으로 찾고, 나머지는 O 키 순환 뒤쪽에
	m_iIdle = m_pModel->Find_Clip("Idle");
	m_iWalk = m_pModel->Find_Clip("Walk");
	m_iRun = m_pModel->Find_Clip("Run");
	for (int iClip : { m_iIdle, m_iWalk, m_iRun })
		if (iClip >= 0)
			m_StateCycle.push_back(iClip);
	for (_uint i = 0; i < m_pModel->Get_NumClips(); ++i)
		if (find(m_StateCycle.begin(), m_StateCycle.end(), static_cast<int>(i)) == m_StateCycle.end())
			m_StateCycle.push_back(static_cast<int>(i));

	// 블렌드 스페이스: 속도 0 = Idle, WALK_SPEED = Walk, RUN_SPEED = Run (있는 것만)
	vector<CAnimator::BLEND1D_POINT> Points;
	if (m_iIdle >= 0) Points.push_back({ m_iIdle, 0.f });
	if (m_iWalk >= 0) Points.push_back({ m_iWalk, WALK_SPEED });
	if (m_iRun >= 0)  Points.push_back({ m_iRun, RUN_SPEED });
	m_pAnimator->Set_BlendSpace1D(Points);

	if (!Points.empty())
		m_pAnimator->Play_BlendSpace(0.f);
	else if (!m_StateCycle.empty())
	{
		m_bBlendMode = false;
		m_pAnimator->Play(m_StateCycle[0], 0.f);
	}

	char szMsg[256];
	sprintf_s(szMsg, "[Character] bones %u, meshes %u, clips %u, scale %.4f (Idle %d, Walk %d, Run %d)\n",
		m_pModel->Get_NumBones(), m_pModel->Get_NumMeshes(), m_pModel->Get_NumClips(), m_fScale, m_iIdle, m_iWalk, m_iRun);
	OutputDebugStringA(szMsg);

	return S_OK;
}

void CCharacter::Tick(float fTimeDelta)
{
	Handle_Keys();
	Update_Movement(fTimeDelta);

	// 블렌드 모드에서는 '실제 속도'가 블렌드 값이다 → 몸이 빨라지는 만큼 동작도 Walk 에서 Run 으로 넘어간다
	m_pAnimator->Set_BlendParameter(m_fSpeed);
	m_pAnimator->Update(m_bSlowMotion ? fTimeDelta * 0.2f : fTimeDelta);

	Update_StatusText();
}

void CCharacter::Handle_Keys()
{
	// U : 속도 블렌드 ↔ 상태 전환
	if (m_GameInstance->Key_Down('U'))
	{
		m_bBlendMode = !m_bBlendMode;
		if (m_bBlendMode)
			m_pAnimator->Play_BlendSpace(m_fFadeTime);
		else if (!m_StateCycle.empty())
		{
			// 지금 속도에 가장 가까운 클립에서 시작
			m_iStateCursor = 0;
			if (m_fSpeed > (WALK_SPEED + RUN_SPEED) * 0.5f && m_iRun >= 0)
				m_iStateCursor = static_cast<int>(find(m_StateCycle.begin(), m_StateCycle.end(), m_iRun) - m_StateCycle.begin());
			else if (m_fSpeed > WALK_SPEED * 0.5f && m_iWalk >= 0)
				m_iStateCursor = static_cast<int>(find(m_StateCycle.begin(), m_StateCycle.end(), m_iWalk) - m_StateCycle.begin());
			m_pAnimator->Play(m_StateCycle[m_iStateCursor], m_fFadeTime, true);
		}
	}

	if (m_bBlendMode)
	{
		// J / K : 목표 속도 -/+ 0.5
		if (m_GameInstance->Key_Down('J'))
			m_fTargetSpeed = max(0.f, m_fTargetSpeed - 0.5f);
		if (m_GameInstance->Key_Down('K'))
			m_fTargetSpeed = min(RUN_SPEED, m_fTargetSpeed + 0.5f);
	}
	else if (!m_StateCycle.empty())
	{
		// O : 다음 클립으로 크로스페이드. 걷기/달리기끼리는 위상을 맞춰 발이 엇갈리지 않게
		if (m_GameInstance->Key_Down('O'))
		{
			m_iStateCursor = (m_iStateCursor + 1) % static_cast<int>(m_StateCycle.size());
			const int iNext = m_StateCycle[m_iStateCursor];
			const bool bLocomotion = (iNext == m_iWalk || iNext == m_iRun);
			const int iCur = m_pAnimator->Get_CurrentClip();
			const bool bFromLocomotion = (iCur == m_iWalk || iCur == m_iRun);
			m_pAnimator->Play(iNext, m_fFadeTime, bLocomotion && bFromLocomotion);
		}
		m_fTargetSpeed = Get_StateSpeed(m_StateCycle[m_iStateCursor]);
	}

	// I : 키프레임 보간 끄기/켜기 (끄면 30fps 키가 그대로 보여 뚝뚝 끊긴다. 슬로 모션과 같이 보면 잘 보인다)
	if (m_GameInstance->Key_Down('I'))
		m_pAnimator->Set_Interpolation(!m_pAnimator->Get_Interpolation());

	// 9 : 슬로 모션 0.2배
	// F11 : 뼈 디버그 선 (몸 위에 겹쳐 그린다)
	if (m_GameInstance->Key_Down(VK_F11))
		m_bShowBones = !m_bShowBones;

	if (m_GameInstance->Key_Down('9'))
		m_bSlowMotion = !m_bSlowMotion;

	// 0 : 크로스페이드 시간 0.2 → 0.5 → 1.0 → 0(끔)
	if (m_GameInstance->Key_Down('0'))
	{
		const int iCount = static_cast<int>(sizeof(FADE_TIMES) / sizeof(FADE_TIMES[0]));
		int i = 0;
		while (i < iCount && FADE_TIMES[i] != m_fFadeTime)
			++i;
		m_fFadeTime = FADE_TIMES[(i + 1) % iCount];
	}
}

float CCharacter::Get_StateSpeed(int iClip) const
{
	if (iClip == m_iWalk) return WALK_SPEED;
	if (iClip == m_iRun)  return RUN_SPEED;
	return 0.f;
}

void CCharacter::Update_Movement(float fTimeDelta)
{
	const float dt = m_bSlowMotion ? fTimeDelta * 0.2f : fTimeDelta;

	// 실제 속도는 목표 속도를 지수적으로 따라간다 (급가속하면 블렌드가 순간 이동처럼 보인다)
	// 상태 모드에서는 크로스페이드 시간에 맞춰 따라가게 한다
	const float fResponse = m_bBlendMode ? 2.5f : (m_fFadeTime > 0.f ? 3.f / m_fFadeTime : 100.f);
	m_fSpeed += (m_fTargetSpeed - m_fSpeed) * min(1.f, dt * fResponse);

	// 원을 따라 이동. 진행 방향 = 원의 접선
	m_fAngle += (m_fSpeed / CIRCLE_RADIUS) * dt;
	const float x = CIRCLE_CENTER_X + cosf(m_fAngle) * CIRCLE_RADIUS;
	const float z = CIRCLE_CENTER_Z + sinf(m_fAngle) * CIRCLE_RADIUS;
	const float fDirX = -sinf(m_fAngle);
	const float fDirZ = cosf(m_fAngle);
	const float fYaw = atan2f(fDirX, fDirZ);

	const float fGround = m_pTerrain ? m_pTerrain->Get_Terrain_Heights(x, z) : 40.f;

	const _matrix World = XMMatrixScaling(m_fScale, m_fScale, m_fScale)
		* XMMatrixRotationY(CHARACTER_MODEL_YAW_OFFSET + fYaw)
		* XMMatrixTranslation(x, fGround + m_fFootOffset, z);
	XMStoreFloat4x4(&m_WorldMatrix, World);
	m_TransformCom->Set_WorldMatrix(World);
}

void CCharacter::LateTick(float fTimeDelta)
{
	// GPU 주도 렌더링: RG_SKINNED 에 등록하지 않고 아래에서 메시마다 제출한다 (IP_SKINNED, ExecuteIndirect)

	// 본 팔레트를 이번 프레임 FrameResource 버퍼의 내 구간에 쓴다
	// 그림자 패스와 메인 패스가 같은 팔레트를 쓰므로 한 번만 올린다
	CFrameResource* pFrame = m_GameInstance->Get_Current_FrameResource();
	const vector<_float4x4>& Palette = m_pAnimator->Get_Palette();
	const _int iFirst = pFrame->Alloc_BonePalette(static_cast<_uint>(Palette.size()));
	m_bPaletteReady = (iFirst >= 0);
	if (m_bPaletteReady)
	{
		pFrame->m_BonePaletteBuffer->CopyRange(iFirst, Palette.data(), static_cast<UINT>(Palette.size()));
		m_PaletteAddress = pFrame->Get_BonePaletteAddress(static_cast<_uint>(iFirst));
	}

	if (!m_bPaletteReady)
		return;

	if (m_bShowBones)
		Add_BoneLines();

	// 메시마다 제출. 셰이더는 gBonePalette[ExtraIndex + 뼈 번호] 로 이 캐릭터 구간을 읽는다
	ObjectData data{};
	XMStoreFloat4x4(&data.World, XMMatrixTranspose(XMLoadFloat4x4(&m_WorldMatrix)));	// CBBinding::Set_WorldMatrix 와 같이 전치
	data.ExtraIndex = static_cast<UINT>(iFirst);

	// 3단계 컬링용 경계 구: 정점 버퍼의 바인드 포즈 구는 애니메이션으로 팔다리가 벗어날 수 있어서
	// 모델 전체 바인드 포즈 AABB 를 감싸는 구에 여유(1.5배)를 준다 (모델 공간 → 렌더러가 m_WorldMatrix 로 옮긴다)
	const _float3 vMin = m_pModel->Get_BoundsMin();
	const _float3 vMax = m_pModel->Get_BoundsMax();
	const _float3 vHalf((vMax.x - vMin.x) * 0.5f, (vMax.y - vMin.y) * 0.5f, (vMax.z - vMin.z) * 0.5f);
	const _float4 vSphere((vMin.x + vMax.x) * 0.5f, (vMin.y + vMax.y) * 0.5f, (vMin.z + vMax.z) * 0.5f,
		sqrtf(vHalf.x * vHalf.x + vHalf.y * vHalf.y + vHalf.z * vHalf.z) * 1.5f);

	CRenderer::SUBMIT_DESC desc{};
	desc.Pipeline = CRenderer::IP_SKINNED;
	desc.pLocalSphere = &vSphere;
	for (_uint i = 0; i < m_pModel->Get_NumMeshes(); ++i)
	{
		data.MaterialIndex = m_MeshMaterials[i];
		m_RendererCom->Submit_Draw(m_pModel->Get_Mesh(i), data, desc);
	}
}

// 뼈 = 애니메이터의 모델 공간 전역 행렬 × 월드. 부모 → 자식 선(노랑) + 관절 축(빨강 X, 초록 Y, 파랑 Z)
// 부모가 스킨 뼈가 아닌 노드(루트, 메시 노드: Offset 이 단위 행렬)면 선을 안 그린다 → 발밑 원점에서 골반으로 가는 선이 안 생긴다
void CCharacter::Add_BoneLines()
{
	const vector<SKIN_BONE>& Bones = m_pModel->Get_Bones();
	const _matrix World = XMLoadFloat4x4(&m_WorldMatrix);
	const _float4 vBoneColor(1.6f, 1.3f, 0.1f, 1.f);
	const _float4 vAxisColor[3] = { _float4(1.5f, 0.1f, 0.1f, 1.f), _float4(0.1f, 1.5f, 0.1f, 1.f), _float4(0.2f, 0.4f, 1.6f, 1.f) };
	const float fAxisLength = 0.06f;	// 월드 6cm

	vector<_float3> Joints(Bones.size());
	for (size_t i = 0; i < Bones.size(); ++i)
	{
		const _matrix G = m_pAnimator->Get_BoneGlobal(static_cast<_uint>(i)) * World;
		XMStoreFloat3(&Joints[i], G.r[3]);

		const int iParent = Bones[i].iParent;
		const bool bParentIsBone = iParent >= 0 && !XMMatrixIsIdentity(XMLoadFloat4x4(&Bones[iParent].Offset));
		if (bParentIsBone)
			m_RendererCom->Add_DebugLine(Joints[iParent], Joints[i], vBoneColor);

		if (XMMatrixIsIdentity(XMLoadFloat4x4(&Bones[i].Offset)))
			continue;	// 스킨 뼈만 축을 그린다
		for (int a = 0; a < 3; ++a)
		{
			_float3 vTip;
			XMStoreFloat3(&vTip, G.r[3] + XMVector3Normalize(G.r[a]) * fAxisLength);
			m_RendererCom->Add_DebugLine(Joints[i], vTip, vAxisColor[a]);
		}
	}
}

void CCharacter::Render()
{
	if (!m_bPaletteReady)
		return;

	// slot 10 = 이 캐릭터의 팔레트 (Common.hlsl gBonePalette)
	m_GameInstance->Get_CommandList()->SetGraphicsRootShaderResourceView(10, m_PaletteAddress);

	for (_uint i = 0; i < m_pModel->Get_NumMeshes(); ++i)
	{
		m_MeshCBs[i]->Set_On_Shader();
		m_pModel->Render(i);
	}
}

void CCharacter::Update_StatusText()
{
	const auto ClipName = [this](int iClip) -> wstring {
		if (iClip < 0) return L"-";
		const string& name = m_pModel->Get_Clip(static_cast<_uint>(iClip))->Get_Name();
		return wstring(name.begin(), name.end());
	};

	wchar_t szLine[4][192];

	if (m_bBlendMode)
	{
		int iA, iB;
		float fW;
		m_pAnimator->Get_BlendSegment(iA, iB, fW);
		if (iA == iB)
			swprintf_s(szLine[0], L" 캐릭터 모드     [U]          : 속도 블렌드  →  %s 100%%", ClipName(iA).c_str());
		else
			swprintf_s(szLine[0], L" 캐릭터 모드     [U]          : 속도 블렌드  →  %s %.0f%% + %s %.0f%%",
				ClipName(iA).c_str(), (1.f - fW) * 100.f, ClipName(iB).c_str(), fW * 100.f);
		swprintf_s(szLine[1], L" 속도            [J/K]        : 목표 %.1f  현재 %.2f  (Walk %.1f, Run %.1f)", m_fTargetSpeed, m_fSpeed, WALK_SPEED, RUN_SPEED);
	}
	else
	{
		swprintf_s(szLine[0], L" 캐릭터 모드     [U]          : 상태 전환 (크로스페이드)  →  %s", ClipName(m_pAnimator->Get_CurrentClip()).c_str());
		swprintf_s(szLine[1], L" 다음 클립       [O]          : 순서 %d/%zu, 이동 속도 %.2f", m_iStateCursor + 1, m_StateCycle.size(), m_fSpeed);
	}

	if (m_pAnimator->Is_Fading())
	{
		const wstring From = (CAnimator::MOTION_SNAPSHOT == m_pAnimator->Get_PreviousType()) ? L"(멈춘 포즈)"
			: (CAnimator::MOTION_BLEND1D == m_pAnimator->Get_PreviousType()) ? L"(블렌드)" : ClipName(m_pAnimator->Get_PreviousClip());
		swprintf_s(szLine[2], L" 크로스페이드    [0]          : %.1f초   전환 중 %s → 새 모션 %.0f%%",
			m_fFadeTime, From.c_str(), m_pAnimator->Get_FadeWeight() * 100.f);
	}
	else
		swprintf_s(szLine[2], L" 크로스페이드    [0]          : %.1f초%s", m_fFadeTime, m_fFadeTime <= 0.f ? L" (끔: 바로 바뀜)" : L"");

	swprintf_s(szLine[3], L" 보간 [I] %s   재생 [9] %.1fx   위상 %.2f   뼈 보기 [F11] %s",
		m_pAnimator->Get_Interpolation() ? L"켬 (Lerp/Slerp)" : L"끔 (직전 키)", m_bSlowMotion ? 0.2f : 1.f, m_pAnimator->Get_NormalizedTime(),
		m_bShowBones ? L"켬" : L"끔");

	wstring Text;
	for (int i = 0; i < 4; ++i)
	{
		if (i) Text += L'\n';
		Text += szLine[i];
	}
	CRenderer::Set_StatusExtraLines(Text);
}

CCharacter* CCharacter::Create()
{
	CCharacter* pInstance = new CCharacter;
	pInstance->Initialize_Prototype();
	return pInstance;
}

CRenderObject* CCharacter::Clone(void* pArg)
{
	CCharacter* pInstance = new CCharacter(*this);
	if (FAILED(pInstance->Initialize(pArg)))
	{
		MSG_BOX("Failed to Cloned : CCharacter");
		Safe_Release(pInstance);
	}
	return pInstance;
}

void CCharacter::Free()
{
	CRenderer::Set_StatusExtraLines(L"");

	for (auto& pCB : m_MeshCBs)
		Safe_Release(pCB);
	m_MeshCBs.clear();

	Safe_Release(m_pAnimator);
	Safe_Release(m_pModel);

	__super::Free();
}
