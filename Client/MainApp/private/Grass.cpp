#include "Client_pch.h"
#include "Grass.h"
#include "Terrain.h"
#include "Tank.h"
#include "GameInstance.h"
#include "VIBuffer.h"
#include <random>

BEGIN(Client)

/* 덤불 메시: 풀잎 BLADES_PER_CLUMP 장. 정점은 위치가 아니라 '풀잎 매개변수'를 담는다 (Default.hlsl GRASS VS 참고)
     vPosition = (뿌리 x, 풀잎 길이, 뿌리 z)       vNormal  = (면 방향 x, 원래 휨, 면 방향 z)
     vTexcoord = (폭 방향 0/1, 끝 0.5 / 뿌리→끝 t)  vTangent = (뿌리 폭, 난수, 0)
   풀잎 하나 = 높이 단계 3개 x 좌우 2개 + 끝 1개 = 정점 7개, 삼각형 5개 */
class CVIBuffer_GrassClump final : public CVIBuffer
{
public:
	enum { BLADES_PER_CLUMP = 12, LEVELS = 3, VERTS_PER_BLADE = LEVELS * 2 + 1 };
	static constexpr float CLUMP_RADIUS = 0.45f;
	static constexpr float MAX_BLADE_HEIGHT = 0.95f;

private:
	CVIBuffer_GrassClump(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList) : CVIBuffer(pDevice, pCommandList) {}
	CVIBuffer_GrassClump(CVIBuffer_GrassClump& rhs) : CVIBuffer(rhs) {}
	virtual ~CVIBuffer_GrassClump() = default;

public:
	HRESULT Initialize_Prototype() override
	{
		std::mt19937 rng(20261221u);
		std::uniform_real_distribution<float> u01(0.f, 1.f);

		vector<VTXMESH> vertices;
		vector<std::uint16_t> indices;
		vertices.reserve(BLADES_PER_CLUMP * VERTS_PER_BLADE);
		indices.reserve(BLADES_PER_CLUMP * 15);

		for (int b = 0; b < BLADES_PER_CLUMP; ++b)
		{
			// 뿌리: 원판 안 (가운데가 조금 더 빽빽), 길이: 가운데 풀잎이 더 길다
			const float r = CLUMP_RADIUS * sqrtf(u01(rng)) * 0.9f;
			const float a = u01(rng) * XM_2PI;
			const float rootX = r * cosf(a), rootZ = r * sinf(a);
			const float centerness = 1.f - r / CLUMP_RADIUS;
			const float height = (0.35f + 0.45f * u01(rng) + 0.15f * centerness) * (MAX_BLADE_HEIGHT / 0.95f);
			// 면 방향: 바깥쪽 + 무작위, 원래 휨: 바깥 풀잎일수록 많이
			const float faceA = a + (u01(rng) - 0.5f) * 2.4f;
			const float lean = 0.12f + 0.35f * (1.f - centerness) + 0.15f * u01(rng);
			const float width = 0.055f + 0.04f * u01(rng);
			const float rnd = u01(rng);

			const std::uint16_t base = static_cast<std::uint16_t>(vertices.size());
			const float levels[LEVELS] = { 0.f, 0.4f, 0.75f };
			for (int l = 0; l < LEVELS; ++l)
			{
				for (int side = 0; side < 2; ++side)
				{
					VTXMESH v{};
					v.vPosition = XMFLOAT3(rootX, height, rootZ);
					v.vNormal = XMFLOAT3(cosf(faceA), lean, sinf(faceA));
					v.vTexcoord = XMFLOAT2(static_cast<float>(side), levels[l]);
					v.vTangent = XMFLOAT3(width, rnd, 0.f);
					vertices.push_back(v);
				}
			}
			VTXMESH tip{};
			tip.vPosition = XMFLOAT3(rootX, height, rootZ);
			tip.vNormal = XMFLOAT3(cosf(faceA), lean, sinf(faceA));
			tip.vTexcoord = XMFLOAT2(0.5f, 1.f);
			tip.vTangent = XMFLOAT3(width, rnd, 0.f);
			vertices.push_back(tip);

			for (int l = 0; l + 1 < LEVELS; ++l)
			{
				const std::uint16_t i0 = base + l * 2, i1 = i0 + 1, i2 = i0 + 2, i3 = i0 + 3;
				indices.insert(indices.end(), { i0, i2, i1, i1, i2, i3 });
			}
			const std::uint16_t last = base + (LEVELS - 1) * 2;
			indices.insert(indices.end(), { last, static_cast<std::uint16_t>(base + LEVELS * 2), static_cast<std::uint16_t>(last + 1) });
		}

		m_VertexNum = static_cast<UINT32>(vertices.size());
		m_VertexByteStride = sizeof(VTXMESH);
		m_VertexBufferByteSize = m_VertexByteStride * m_VertexNum;
		m_IndexNum = static_cast<UINT32>(indices.size());
		m_IndexFormat = DXGI_FORMAT_R16_UINT;
		m_IndexBufferByteSize = sizeof(std::uint16_t) * m_IndexNum;

		Create_Buffer(&m_VertexBufferGPU, &m_VertexBufferUploader, vertices.data(), m_VertexBufferByteSize);
		Create_Buffer(&m_IndexBufferGPU, &m_IndexBufferUploader, indices.data(), m_IndexBufferByteSize);
		m_PrimitiveType = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		return S_OK;
	}

	static CVIBuffer_GrassClump* Create(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList)
	{
		CVIBuffer_GrassClump* pInstance = new CVIBuffer_GrassClump(pDevice, pCommandList);
		if (FAILED(pInstance->Initialize_Prototype()))
		{
			MSG_BOX("Failed to Create : CVIBuffer_GrassClump");
			Safe_Release(pInstance);
		}
		return pInstance;
	}
	CComponent* Clone(void* pArg) override
	{
		CVIBuffer_GrassClump* pInstance = new CVIBuffer_GrassClump(*this);
		pInstance->Initialize(pArg);
		return pInstance;
	}
	void Free() override { __super::Free(); }
};

END

// 배치 조절값
static constexpr float GRASS_AREA_RADIUS = 292.f;	// 작전 구역 경계선(295~300m) 안쪽
static constexpr float GRASS_CELL = 0.7f;			// 격자 한 칸 = 덤불 후보 하나
static constexpr float GRASS_MAX_DISTANCE = 110.f;	// 이보다 먼 덤불은 컬링 CS 가 뺀다

// 값 노이즈 (풀밭 / 맨땅 구분): 격자점 난수를 부드럽게 보간
static float Hash2(int x, int y)
{
	std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return static_cast<float>((h ^ (h >> 16)) & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}
static float ValueNoise(float x, float y)
{
	const float fx = floorf(x), fy = floorf(y);
	const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
	float tx = x - fx, ty = y - fy;
	tx = tx * tx * (3.f - 2.f * tx);
	ty = ty * ty * (3.f - 2.f * ty);
	const float a = Hash2(ix, iy), b = Hash2(ix + 1, iy), c = Hash2(ix, iy + 1), d = Hash2(ix + 1, iy + 1);
	return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}
static float MeadowDensity(float x, float z)
{
	const float n = ValueNoise(x / 45.f, z / 45.f) * 0.65f + ValueNoise(x / 13.f + 17.3f, z / 13.f - 4.1f) * 0.35f;
	return min(max((n - 0.38f) / 0.22f, 0.f), 1.f);	// 0 = 맨땅, 1 = 빽빽한 풀밭
}

CGrass::CGrass() : CRenderObject()
{
}

CGrass::CGrass(CGrass& rhs) : CRenderObject(rhs)
{
}

HRESULT CGrass::Initialize_Prototype()
{
	__super::Initialize_Prototype();
	return S_OK;
}

HRESULT CGrass::Initialize(void* pArg)
{
	__super::Initialize(pArg);	// 렌더 그룹 없음: Submit_Static 으로 그린다

	m_Terrain = (CTerrain*)m_GameInstance->GetGameObject("Terrain", 0);
	m_ClumpBuffer = CVIBuffer_GrassClump::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList());
	if (m_ClumpBuffer == nullptr || m_Terrain == nullptr)
		return E_FAIL;

	// 경계 구: 뿌리 원판 + 가장 긴 풀잎이 바람·눌림으로 옆으로 누워도 들어가게
	m_ClumpLocalSphere = _float4(0.f, 0.4f, 0.f, CVIBuffer_GrassClump::CLUMP_RADIUS + CVIBuffer_GrassClump::MAX_BLADE_HEIGHT);

	MaterialData MD{};
	XMStoreFloat4x4(&MD.MatTransform, XMMatrixIdentity());
	MD.DiffuseAlbedo = _float4(1.f, 1.f, 1.f, 1.f);
	MD.FresnelR0 = _float3(0.03f, 0.03f, 0.03f);
	MD.Roughness = 0.8f;
	MD.DiffuseMapIndex = m_GameInstance->Add_Texture("GrassColor", L"../bin/Models/Grass/GrassColor.dds");
	MD.NormalMapIndex = m_GameInstance->Add_Texture("GrassNormal", L"../bin/Models/Grass/GrassNormal.dds");
	m_MaterialIndex = m_GameInstance->Add_Material("GrassMat", MD);

	Scatter_Clumps();

	CRenderer::GRASS_FIELD_DESC field{};
	field.TrampleOrigin = _float2(-300.f, -300.f);
	field.TrampleSize = 600.f;
	field.TrampleTexel = 0.5f;
	field.MaxDistance = GRASS_MAX_DISTANCE;
	field.FadeRange = 25.f;
	m_RendererCom->Set_GrassField(field);
	return S_OK;
}

// 격자 한 칸에 덤불 하나 후보 → 칸 안에서 흔들고, 풀밭 밀도만큼 남긴다. 고정 씨앗이라 실행할 때마다 같다
void CGrass::Scatter_Clumps()
{
	std::mt19937 rng(20261221u);
	std::uniform_real_distribution<float> u01(0.f, 1.f);

	const int cells = static_cast<int>(ceilf(GRASS_AREA_RADIUS * 2.f / GRASS_CELL));
	m_Clumps.clear();
	m_Clumps.reserve(320000);
	for (int gz = 0; gz < cells; ++gz)
	{
		for (int gx = 0; gx < cells; ++gx)
		{
			const float jx = u01(rng), jz = u01(rng), keep = u01(rng), yaw = u01(rng), sc = u01(rng);
			const float x = -GRASS_AREA_RADIUS + (gx + jx) * GRASS_CELL;
			const float z = -GRASS_AREA_RADIUS + (gz + jz) * GRASS_CELL;
			if (x * x + z * z > GRASS_AREA_RADIUS * GRASS_AREA_RADIUS)
				continue;
			const float density = MeadowDensity(x, z);
			if (keep >= density)
				continue;

			// 풀밭 가장자리일수록 작게 (맨땅으로 자연스럽게 이어지게)
			const float scale = (0.55f + 0.6f * sc) * (0.6f + 0.4f * density);
			const float y = m_Terrain->Get_Terrain_Heights(x, z);
			const _matrix World = XMMatrixScaling(scale, scale, scale) * XMMatrixRotationY(yaw * XM_2PI) * XMMatrixTranslation(x, y - 0.03f, z);

			ObjectData data{};
			XMStoreFloat4x4(&data.World, XMMatrixTranspose(World));	// HLSL column_major
			data.MaterialIndex = m_MaterialIndex;
			m_Clumps.push_back(data);
		}
	}

	wchar_t msg[96];
	swprintf_s(msg, L"[Grass] %zu clumps (%zu blades)\n", m_Clumps.size(), m_Clumps.size() * CVIBuffer_GrassClump::BLADES_PER_CLUMP);
	OutputDebugStringW(msg);
}

void CGrass::Register_Static()
{
	m_StaticDirty = false;
	m_RendererCom->Clear_Static(this);
	if (!m_Visible)
		return;

	CRenderer::SUBMIT_DESC desc{};
	desc.Pipeline = CRenderer::IP_GRASS;
	desc.PassMask = CRenderer::PASS_MAIN;			// 그림자는 안 드리운다 (8192² 섀도우맵에 풀잎 수십만 장은 비싸고, 얇아서 거의 안 보인다)
	desc.pLocalSphere = &m_ClumpLocalSphere;
	desc.MaxDistance = GRASS_MAX_DISTANCE;
	for (const ObjectData& data : m_Clumps)
		m_RendererCom->Submit_Static(this, m_ClumpBuffer, data, desc);

	m_RendererCom->Set_StatusMeasureText2(L"풀 [G]                     : " + (m_Visible ? std::to_wstring(m_Clumps.size()) + L"덤불 (풀잎 "
		+ std::to_wstring(m_Clumps.size() * CVIBuffer_GrassClump::BLADES_PER_CLUMP) + L"장)" : wstring(L"끔")));
}

void CGrass::Tick(float fTimeDelta)
{
	__super::Tick(fTimeDelta);

	if (m_GameInstance->Key_Down('G'))
	{
		m_Visible = !m_Visible;
		m_StaticDirty = true;
	}
}

void CGrass::LateTick(float fTimeDelta)
{
	// __super::LateTick 안 부름 (렌더 그룹 등록 안 함)
	if (m_StaticDirty)
		Register_Static();
	Submit_Stampers(fTimeDelta);
}

// 탱크마다 차체 사각형 하나 (PhysX chassisDims 3.8 x 9.6 m). 앞 방향 = STATE_LOOK, 전진/후진 = 지난 프레임 위치와 비교
// 7주차: 같은 탱크를 연막 헤치기용 상자(SmokeCarver, 높이·속도 포함)로도 넘긴다
void CGrass::Submit_Stampers(float fTimeDelta)
{
	GrassStamper stampers[MAX_GRASS_STAMPERS];
	_uint count = 0;
	SmokeCarver carvers[MAX_SMOKE_CARVERS];
	_uint carverCount = 0;

	const int tankCount = m_GameInstance->GetLayerSize("Tank");
	if (static_cast<int>(m_PrevTankPos.size()) < tankCount)
		m_PrevTankPos.resize(tankCount, _float2(FLT_MAX, FLT_MAX));

	for (int i = 0; i < tankCount && count < MAX_GRASS_STAMPERS; ++i)
	{
		CTank* pTank = dynamic_cast<CTank*>(m_GameInstance->GetGameObject("Tank", i));
		if (pTank == nullptr || !pTank->_isSpawn)
			continue;

		_float4x4 W;
		XMStoreFloat4x4(&W, pTank->Get_WorldMatrix());
		const _float2 pos(W._41, W._43);
		_vector vLook = XMVector2Normalize(XMVectorSet(W._31, W._33, 0.f, 0.f));
		_float2 fwd;
		XMStoreFloat2(&fwd, vLook);

		float moveSign = 0.f;
		_float2 velocity(0.f, 0.f);
		const _float2 prev = m_PrevTankPos[i];
		if (prev.x != FLT_MAX)
		{
			const float along = (pos.x - prev.x) * fwd.x + (pos.y - prev.y) * fwd.y;
			if (fabsf(along) > 0.0005f)
				moveSign = (along > 0.f) ? 1.f : -1.f;
			if (fTimeDelta > 1e-4f)
				velocity = _float2((pos.x - prev.x) / fTimeDelta, (pos.y - prev.y) / fTimeDelta);
		}
		m_PrevTankPos[i] = pos;

		if (carverCount < MAX_SMOKE_CARVERS)
		{
			// 높이: 탱크 원점에서 아래로 2m ~ 위로 3.2m (원점이 바닥이든 차체 중심이든 포탑까지 덮게)
			SmokeCarver& c = carvers[carverCount++];
			c.Center = _float3(pos.x, W._42 + 0.6f, pos.y);
			c.HalfLength = 4.8f;
			c.HalfWidth = 2.1f;
			c.HalfHeight = 2.6f;
			c.Forward = fwd;
			c.Velocity = _float3(velocity.x, 0.f, velocity.y);
			c.Pad = 0.f;
		}

		GrassStamper& s = stampers[count++];
		s.Position = pos;
		s.Forward = fwd;
		s.HalfLength = 4.6f;
		s.HalfWidth = 1.95f;
		s.TrackWidth = 0.75f;
		s.MoveSign = moveSign;
	}
	m_RendererCom->Set_GrassStampers(stampers, count, fTimeDelta);
	m_RendererCom->Set_SmokeCarvers(carvers, carverCount);
}

void CGrass::Render()
{
}

void CGrass::Free()
{
	if (m_RendererCom != nullptr)
		m_RendererCom->Clear_Static(this);
	Safe_Release(m_ClumpBuffer);
	__super::Free();
}

CGrass* CGrass::Create()
{
	CGrass* pInstance = new CGrass;
	pInstance->Initialize_Prototype();
	return pInstance;
}

CRenderObject* CGrass::Clone(void* pArg)
{
	CGrass* pInstance = new CGrass(*this);
	pInstance->Initialize(pArg);
	return pInstance;
}
