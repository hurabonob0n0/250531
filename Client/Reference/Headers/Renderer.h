#pragma once
#include "Component.h"
#include <functional>

BEGIN(Engine)

class CRenderObject;
class CVIBuffer;

class ENGINE_DLL CRenderer : public CComponent
{
public:
	enum RENDERGROUP { RG_PRIORITY, RG_NONLIGHT, RG_NONBLEND, RG_BLEND, RG_UI,RG_BULLETPATH, RG_SKINNED, RG_SUBMIT, RG_END };	// RG_SKINNED: skinned characters (week 3), own PSOs in shadow / forward / G-Buffer passes
	/* RG_SUBMIT: 그리지 않는 그룹. Render() 맨 앞(Build_IndirectDraws 직전)에 Render() 를 불러 준다 → 그 안에서 Submit_* 를 부른다.
	   카메라·그림자 행렬이 다 정해진 뒤에 컬링해서 제출해야 하는 오브젝트용 (지형 청크) */

	/* 간접 그리기의 셰이더 종류. 종류마다 PSO 가 달라서 ExecuteIndirect 도 따로 부른다 */
	enum INSTANCE_PIPELINE {
		IP_DEFAULT,		// Default.hlsl  (InstancedPSO / GBufferInstancedPSO / ShadowInstancedPSO): 나무, 탱크, 지형
		IP_POSNOR,		// Default3.hlsl (InstancedPosNorPSO / GBufferInstancedPosNorPSO): 드론, 제트기. 그림자 없음
		IP_SKINNED,		// Default.hlsl SKINNED (Instanced/GBufferInstanced/ShadowInstanced SkinnedPSO): 캐릭터. ExtraIndex = 본 팔레트 첫 칸
		IP_GRASS,		// Default.hlsl GRASS (GrassPSO / GBufferGrassPSO): 풀 덤불 (6주차). 메인 패스만, 정점 셰이더가 바람·눌림으로 풀잎을 휜다
		IP_END
	};
	/* 어느 패스에서 그릴지 (비트). 지형처럼 패스마다 컬링 결과가 다른 것만 나눠서 넘긴다 */
	enum PASS_MASK { PASS_SHADOW = 1, PASS_MAIN = 2, PASS_ALL = 3 };
	// 8주차 CSM: 그림자 패스가 캐스케이드마다 따로 컬링된다 (IPASS_SHADOW0 + i). PASS_SHADOW 비트가 있는 인스턴스는 캐스케이드 세 패스 모두에 들어간다
	enum INSTANCE_PASS { IPASS_SHADOW0, IPASS_SHADOW1, IPASS_SHADOW2, IPASS_MAIN, IPASS_END, IPASS_SHADOW = IPASS_SHADOW0 };

	/* Submit_Draw 의 추가 옵션. 기본값 = Submit_Instance 와 같다 */
	struct SUBMIT_DESC {
		const TrackDeformData*	pTrack = nullptr;			// 탱크 궤도만
		INSTANCE_PIPELINE		Pipeline = IP_DEFAULT;
		_uint					PassMask = PASS_ALL;
		UINT					IndexCount = 0;				// 0 = 인덱스 버퍼 전체. 지형 청크처럼 한 버퍼의 일부만 그릴 때
		UINT					StartIndex = 0;
		INT						BaseVertex = 0;
		const _float4*			pLocalSphere = nullptr;		// 3단계 컬링용 경계 구 (메시 공간, xyz 중심 w 반지름). nullptr = pMesh->Get_LocalSphere()
		float					MaxDistance = 0.f;			// 카메라에서 이보다 멀면 컬링 CS 가 뺀다 (풀 LOD). 0 = 제한 없음
		float					MinDistance = 0.f;			// 9주차: 이보다 가까우면 뺀다 (풀 먼 단계). 0 = 제한 없음
	};

	/* 풀숲 (6주차). CGrass 가 Initialize 에서 한 번 넘긴다 */
	struct GRASS_FIELD_DESC {
		_float2	TrampleOrigin = { -300.f, -300.f };	// 눌림 맵이 덮는 정사각형의 (최소 x, 최소 z) 모서리
		float	TrampleSize = 600.f;					// 한 변 (m)
		float	TrampleTexel = 0.5f;					// 텍셀 하나 (m)
		_float2	WindDirection = { 1.f, 0.35f };			// 월드 xz (정규화한다)
		float	WindStrength = 0.35f;					// 풀잎 끝이 바람에 밀리는 정도 (풀잎 길이 대비)
		float	MaxDistance = 110.f;					// 이보다 먼 덤불은 컬링 CS 가 빼고, 그 직전 FadeRange 동안 정점 셰이더가 풀잎을 줄인다
		float	FadeRange = 25.f;
		float	NearEnd = 0.f;							// 9주차 풀 LOD: 가까운 덤불(풀잎 많음)이 끝나는 거리. 0 = LOD 없음
		float	LodBand = 15.f;						// 가까운 → 먼 덤불로 풀잎이 하나씩 바뀌는 구간 길이 (NearEnd - LodBand ~ NearEnd)
		float	RecoverSeconds = 9.f;					// 완전히 눌린 풀이 다시 서는 데 걸리는 시간
	};

public:
	CRenderer(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList ,class CGameInstance* pGameInstance);
	CRenderer(CRenderer& rhs);
	virtual ~CRenderer() = default;

public:
	void AddtoRenderObjects(RENDERGROUP RG, CRenderObject* pRenderObject);
	void ResetRenderObjects();

public:
	void ChangePSO(const string& PSOName);

public:
	void Resize_RenderGroups();

public:
	HRESULT Initialize_Prototype() override;
	HRESULT Initialize(void* pArg) override;
	void Render();
	static const wchar_t* Get_RenderPathName();	// current render path (L key) for the window title
	static void Set_StatusExtraLines(const wstring& lines);
	static void Set_StatusMeasureText(const wstring& text);	// [measure] one status console line (tree count etc.)
	static void Set_StatusMeasureText2(const wstring& text);	// week 6: second line (grass clump count)
	static void Mark_FrameCpuStart();	// [measure] right after the fence wait (CGameInstance::Update). CPU time = here .. just before Present	// extra lines for the status console (e.g. animation state), one per \n

	/* GPU 주도 렌더링 2단계: 오브젝트는 Draw 를 직접 부르지 않고 "이 메시를 이 데이터로 하나 그려 달라" 고 제출만 한다.
	   LateTick 에서 부른다 (BeginFrame 뒤, Render 앞). 렌더러가 Render() 시작에서 메시별로 모아
	   오브젝트 버퍼 + 간접 인자 버퍼를 채우고, 그림자/메인 패스마다 ExecuteIndirect 한 번으로 전부 그린다.
	   pMesh 는 그 프레임이 끝날 때까지 살아 있어야 한다 (AddRef 안 함). 삼각형 리스트, 인덱스 버퍼 전체를 그린다.
	   pTrack: 탱크 궤도 메시만 넘긴다. 렌더러가 궤도 버퍼에 복사하고 data.ExtraIndex 를 채운다 (nullptr = 변형 없음)
	   묶는 기준은 메시 포인터가 아니라 정점 버퍼 GPU 주소: Clone 한 메시는 CVIBuffer 객체는 달라도 GPU 버퍼는 같아서 한 Draw 로 묶인다 */
	void Submit_Instance(CVIBuffer* pMesh, const ObjectData& data, const TrackDeformData* pTrack = nullptr);
	/* Submit_Instance 의 일반형: 셰이더 종류, 패스, 인덱스 구간까지 정한다. 같은 (종류, 정점·인덱스 버퍼, 구간) 끼리 한 인자로 묶인다 */
	void Submit_Draw(CVIBuffer* pMesh, const ObjectData& data, const SUBMIT_DESC& desc);
	// 8주차 디버그 선 (월드 좌표, 이번 프레임만). 깊이 테스트 없이 HDR RT 에 그린다. 캐릭터 뼈 보기(F11)가 쓴다
	void Add_DebugLine(const _float3& vFrom, const _float3& vTo, const _float4& vColor);

	/* 정적 오브젝트 GPU 상주 (6주차): 움직이지 않는 것은 매 프레임 제출하지 않고 한 번만 등록한다.
	   등록하거나 지우면 다음 Render() 시작에서 정적 버퍼 전체를 다시 만든다 (GPU 를 기다리므로 로딩·드문 변경에만).
	   그 뒤로 매 프레임 CPU 는 아무것도 안 하고, GPU 가 컬링 → ExecuteIndirect 만 한다.
	   owner: 지울 때 쓰는 이름표 (보통 this). 오브젝트가 사라질 때 Clear_Static(this) 를 불러야 한다. pMesh 는 다시 만들 때까지 살아 있어야 한다.
	   탱크 궤도(pTrack)는 받지 않는다 (매 프레임 바뀌는 데이터는 Submit_Draw 로) */
	void Submit_Static(const void* owner, CVIBuffer* pMesh, const ObjectData& data, const SUBMIT_DESC& desc = SUBMIT_DESC{});
	void Clear_Static(const void* owner);
	size_t Get_StaticCount() const { return m_StaticInstances.size(); }

	/* 풀숲 (6주차): 눌림 맵을 만든다 (한 번). 그 뒤로 매 프레임 Render() 가 Compute 로 회복 + 발자국 찍기 */
	void Set_GrassField(const GRASS_FIELD_DESC& desc);
	/* 이번 프레임 풀을 누르는 것 (탱크). LateTick 에서 매 프레임 부른다. fTimeDelta 로 회복과 바람 시간을 진행한다 */
	void Set_GrassStampers(const GrassStamper* pStampers, _uint count, float fTimeDelta);

	/* 7주차 볼류메트릭 연막 (CS2 연막탄 방식). center = 터진 자리, groundHeight(x, z) = 지면 높이 (땅 밑 복셀은 막힌 칸).
	   CPU 가 복셀 격자에서 다익스트라 플러드 필 → 채워지는 순서(순위)를 Texture3D 로 올린다.
	   셰이더는 시간이 갈수록 순위가 작은 칸부터 채우고(퍼짐), 노이즈로 휘고 깎아서 레이마칭한다. 반환: 슬롯 (-1 실패) */
	_int Spawn_Smoke(const _float3& center, const std::function<float(float, float)>& groundHeight);
	/* 포탄이 지나간 선분 / 폭발 구(a == b) 둘레를 잠깐 비운다. id 가 같고 막 만든 구멍이면 이어 붙인다 (포탄 하나 = 구멍 하나). 연막 밖이면 무시 */
	void Add_SmokeHole(unsigned long long id, const _float3& a, const _float3& b, float radius);
	void Clear_Smokes();
	void Set_SmokeCarvers(const SmokeCarver* pCarvers, _uint count);	// 7주차: 이번 프레임에 연막을 헤치는 탱크들 (CGrass 가 매 프레임)

	/* RG_UI 를 그리는 중인가. 두 그룹(RG_NONBLEND + RG_UI)에 같이 등록한 오브젝트가 Render() 안에서 어느 그룹인지 구분할 때 쓴다.
	   (RG_NONBLEND 는 그림자 캐스케이드마다 + 메인 패스에서 여러 번 불리므로 호출 횟수로 구분하면 안 된다) */
	bool Is_RenderingUI() const { return m_bRenderingUI; }

	/* 9주차 전투 이펙트 파티클 (포 발사·포탄 폭발). 게임이 Emit_Particle 로 하나씩 내면 렌더러가 수명 동안 움직여 그린다.
	   위치는 매 프레임 쌓지 않고 나이로 바로 계산한다 (항력·중력 해석해) → 프레임레이트와 상관없이 같은 궤적.
	   반투명 다음에 뒤→앞으로 정렬해 프리멀티플라이드 알파 한 패스. 씬 깊이·연막 앞뒤 거리로 PS 가 직접 가린다 */
	enum PARTICLE_TYPE : _uint {
		PT_SMOKE,		// 연기 덩어리 (알파, 해·하늘빛을 받는다)
		PT_FIRE,		// 불덩이: 흰노랑 → 주황 → 빨강 → 그을음으로 식는다 (빛 + 알파)
		PT_FLASH,		// 섬광 (가산): 가운데 빛 + 빛줄기
		PT_SPARK,		// 불꽃 튐 (가산): 속도 방향으로 늘인 선
		PT_DIRT,		// 튀어 오르는 흙 (알파, 덩어리 가장자리)
		PT_DEBRIS,		// 작은 파편 (알파, 각진 조각)
		PT_DUST,		// 땅 먼지 (알파, 옅은 흙색)
		PT_END
	};
	struct PARTICLE_DESC {
		_float3	Position = { 0.f, 0.f, 0.f };
		_float3	Velocity = { 0.f, 0.f, 0.f };	// m/s
		float	Size0 = 1.f, Size1 = 1.f;		// 지름 (m): 시작 → 끝 (처음에 빨리 커지고 끝에 천천히)
		float	Life = 1.f;						// 초
		float	Delay = 0.f;					// 이만큼 뒤에 나타난다 (초)
		float	Drag = 0.f;						// 1/s. 속도가 exp(-Drag x t) 로 준다
		float	Gravity = 0.f;					// 9.8 m/s² 의 배수. 음수면 떠오른다 (뜨거운 연기)
		_float4	Color = { 1.f, 1.f, 1.f, 1.f };	// rgb 색, a = 불투명도 (불·섬광·불꽃은 밝기)
		_uint	Type = PT_SMOKE;
		float	Stretch = 0.f;					// 속도 방향으로 늘이는 정도 (초). 0 = 동그란 빌보드
		float	Rotation = 0.f, Spin = 0.f;		// 라디안, 라디안/초
		float	Seed = 0.f;						// 모양 노이즈 (0 이면 낼 때 정한다)
	};
	void Emit_Particle(const PARTICLE_DESC& desc);
	size_t Get_ParticleCount() const { return m_Particles.size(); }

private:
	vector<CRenderObject*> m_vRenderObjects[RG_END];
	int PassNum = 2;
	bool m_bRenderingUI = false;

	/* 2단계 간접 그리기 */
	struct SubmittedInstance {
		/* 정렬·묶기 기준: 종류 → 정점 버퍼 → 인덱스 버퍼 → 구간 → 패스 순서 (이 값이 모두 같으면 한 인자의 인스턴스) */
		_uint			Pipeline;
		UINT64			VBKey;		// 정점 버퍼 GPU 주소
		UINT64			IBKey;		// 인덱스 버퍼 GPU 주소
		UINT			StartIndex;
		UINT			IndexCount;
		INT				BaseVertex;
		_uint			PassMask;
		CVIBuffer*		pMesh;
		ObjectData		Data;
		bool			HasTrack;
		TrackDeformData	Track;
		_float4			WorldSphere;	// 3단계: 월드 공간 경계 구 (컬링 CS 입력)
		float			MaxDistance;	// 6주차: 거리 컷 (0 = 없음)
		float			MinDistance;	// 9주차: 가까우면 컷 (0 = 없음)
	};
	/* 6주차 정적 인스턴스: SubmittedInstance 에서 궤도만 뺀 것 + 주인. 묶기 규칙은 똑같다 (같은 이름의 멤버로 같은 템플릿 함수를 쓴다) */
	struct StaticInstance {
		_uint			Pipeline;
		UINT64			VBKey;
		UINT64			IBKey;
		UINT			StartIndex;
		UINT			IndexCount;
		INT				BaseVertex;
		_uint			PassMask;
		CVIBuffer*		pMesh;
		ObjectData		Data;
		_float4			WorldSphere;
		float			MaxDistance;
		float			MinDistance;
		const void*		Owner;
	};
	struct ARG_RANGE { _int First = -1; _uint Count = 0; };		// 인자 버퍼 안에서 (패스, 종류) 하나의 구간
	vector<SubmittedInstance>	m_SubmittedInstances;			// 이번 프레임 제출분. Build_IndirectDraws 가 비운다
	ID3D12CommandSignature*		m_InstancedCmdSignature = nullptr;	// VBV + IBV + 루트 상수(slot 13) + DrawIndexed
	ARG_RANGE					m_ArgRanges[IPASS_END][IP_END];	// 이번 프레임 인자 구간. Count 0 = 그릴 것 없음
	ARG_RANGE					m_ArgTotal;						// 3단계: 이번 프레임 인자 전체 구간 (템플릿 → GPU 인자 버퍼 복사 범위)
	ARG_RANGE					m_CullRanges[IPASS_END];		// 3단계: 패스별 컬링 입력 구간 (m_CullInstanceBuffer)

	/* 6주차 정적 오브젝트 GPU 상주 */
	vector<StaticInstance>		m_StaticInstances;				// 등록된 것 전부 (CPU 사본. 다시 만들 때만 읽는다)
	bool						m_StaticDirty = false;			// 다음 Render() 시작에서 정적 버퍼를 다시 만든다
	bool						m_StaticCopyPending = false;	// 스테이징 → Default 힙 복사를 이번 커맨드 리스트에 기록해야 한다
	ID3D12Resource*				m_StaticObjectBuffer = nullptr;	// Default 힙 ObjectData x 개수. 그릴 때 slot 12 를 이걸로 바꾼다
	ID3D12Resource*				m_StaticCullBuffer = nullptr;	// Default 힙 CullInstance x (패스별 개수 합). 컬링 CS slot 1
	ID3D12Resource*				m_StaticStaging = nullptr;		// 업로드 힙: [오브젝트][컬링 입력] 한 번에 복사
	UINT64						m_StaticObjectBytes = 0, m_StaticCullBytes = 0;
	CUploadBuffer<IndirectDrawArgs>* m_StaticArgTemplate = nullptr;	// 정적 인자 템플릿 (InstanceCount 0). 매 프레임 GPU 인자 버퍼의 정적 구역으로 복사
	_uint						m_StaticArgCount = 0;
	ARG_RANGE					m_StaticArgRanges[IPASS_END][IP_END];	// First = GPU 인자 버퍼 안 절대 칸 (MAX_INDIRECT_DRAWS 부터)
	ARG_RANGE					m_StaticCullRanges[IPASS_END];			// m_StaticCullBuffer 안 구간
	ARG_RANGE					m_StaticCullSubRanges[IPASS_END][IP_END];	// 디버그 보기(Z)용: 종류별 컬링 입력 구간

	/* 6주차 풀숲 */
	ID3D12Resource*				m_TrampleBuffer = nullptr;		// Default 힙 float4 x 폭 x 폭. 프레임마다 Compute 가 읽고 쓴다 (모든 프레임이 같은 버퍼)
	GRASS_FIELD_DESC			m_GrassField{};
	_uint						m_TrampleWidth = 0;				// 0 = 풀숲 없음
	bool						m_TrampleReset = true;
	ID3D12Resource*				m_TrackMarkTex = nullptr;		// 6주차 바퀴 자국 맵 Texture2D (TRACK_MAP_SIZE², 600m). 지난 자국 위에 계속 찍는다
	D3D12_RESOURCE_STATES		m_TrackMarkState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	bool						m_TrackMarkReset = true;
	GrassStamper				m_GrassStampers[MAX_GRASS_STAMPERS] = {};
	_uint						m_GrassStamperCount = 0;
	float						m_GrassDeltaTime = 0.f;			// 이번 프레임 회복량 계산용 (Set_GrassStampers 가 넣고 Dispatch 가 0 으로)
	float						m_GrassTime = 0.f;				// 바람 위상

	/* 7주차 볼류메트릭 연막 */
	struct SMOKE {
		bool	Active = false;
		float	SpawnTime = 0.f;							// m_GrassTime 기준
		_float3	Origin{};									// 복셀 격자 최소 모서리 (월드)
		_float3	BoundsMin{}, BoundsMax{};					// 채운 복셀 + 여유 (레이가 걷는 상자)
		_uint	Filled = 0;
	};
	struct SMOKE_HOLE {
		unsigned long long Id = 0;							// 포탄 하나 = 구멍 하나 (0 = 폭발처럼 한 번)
		_float3	A{}, B{};
		float	Radius = 0.f;
		float	Start = -100.f, Time = -100.f;				// 처음 뚫은 시각 (반지름이 벌어짐), 마지막으로 늘린 시각 (다시 메워짐)
	};
	SMOKE						m_Smokes[MAX_SMOKES];
	SMOKE_HOLE					m_SmokeHoles[MAX_SMOKE_HOLES];
	ID3D12Resource*				m_SmokeVoxelTex = nullptr;		// Texture3D R16F (80 x 40 x 80·MAX_SMOKES): 플러드 필 순위 / 예산 (2 = 빈 칸)
	ID3D12Resource*				m_SmokeVoxelUpload = nullptr;	// 업로드 힙: 슬롯마다 구역 (행 256B 정렬). 연막이 터질 때 CPU 가 쓴다
	BYTE*						m_SmokeUploadMapped = nullptr;
	D3D12_RESOURCE_STATES		m_SmokeVoxelState = D3D12_RESOURCE_STATE_COPY_DEST;
	_uint						m_SmokeUploadMask = 0;			// 다음 Render() 에서 복사할 슬롯 (비트)
	ID3D12Resource*				m_SmokeNoiseTex = nullptr;		// Texture3D RGBA8 128³, 반복되는 노이즈 (처음 한 번 Compute 로)
	bool						m_SmokeNoiseReady = false;
	class CRenderTarget*		m_SmokeTarget = nullptr;		// 절반 해상도 RGBA16F: rgb 산란광, a 투과율
	class CRenderTarget*		m_SmokeDepthTarget = nullptr;	// 9주차 절반 해상도 R16G16F: 연막이 시작·끝나는 거리 (파티클이 연막 뒤인지 본다)
	bool						m_SmokeDrawn = false;			// 9주차 이번 프레임 연막을 그렸나 (아니면 파티클이 연막 텍스처를 안 읽는다)
	_uint						m_SmokeActiveCount = 0;			// 상태 콘솔
	float						m_LastSmokeFillMs = 0.f;		// 상태 콘솔: 마지막 플러드 필 CPU 시간
	_uint						m_LastSmokeFilled = 0;
	_uint						m_SmokeSpawnSerial = 0;			// 던진 횟수: 플러드 필 흔들기 씨앗 (던질 때마다 모양이 조금씩 다르게)
	float						m_LastSmokeDrop = 0.f;			// 상태 콘솔: 마지막 연막이 흘러내린 깊이 (터진 높이 - 가장 낮은 채운 칸)
	SmokeCarver					m_SmokeCarvers[MAX_SMOKE_CARVERS] = {};
	_uint						m_SmokeCarverCount = 0;
	ID3D12Resource*				m_SmokeCarveTex = nullptr;		// Texture3D RGBA16F (40 x 20 x 40·MAX_SMOKES): x 파인 정도, yzw 밀린 거리(m)
	D3D12_RESOURCE_STATES		m_SmokeCarveState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	_uint						m_SmokeCarveResetMask = 0;		// 새 연막 슬롯: 다음 Compute 에서 0 으로
	float						m_SmokeCarveLastTime = -1.f;

	/* 8주차: GPU 타이머 (D3D12 타임스탬프 쿼리). 패스 경계에서 EndQuery → Present 직전 ResolveQueryData → 읽기 전용 버퍼.
	   같은 프레임 리소스 칸을 다시 쓸 때(펜스 대기 뒤) 그 칸에 남은 3프레임 전 결과를 읽는다 → GPU 를 기다리지 않는다 */
public:
	enum GPU_TIMER { GT_FRAME, GT_COMPUTE, GT_SHADOW, GT_SCENE, GT_LIGHTING, GT_SSAO, GT_SMOKE, GT_TRANSPARENT, GT_POST, GT_BLOOM, GT_UI, GT_HIZ, GT_END };
private:
	ID3D12QueryHeap*			m_TimestampHeap = nullptr;			// TIMESTAMP 쿼리 (프레임 칸 3 x 타이머 x 2)
	ID3D12Resource*				m_TimestampReadback = nullptr;		// READBACK 힙, 같은 배치 (UINT64)
	UINT64						m_TimestampFreq = 0;				// 큐의 틱/초
	const void*					m_GpuTimerFrameKeys[g_NumFrameResources] = {};	// 프레임 리소스 포인터 → 칸 번호 (FrameResourceMgr 의 순서를 그대로 따라간다)
	_uint						m_GpuTimerSlot = 0;					// 이번 프레임 칸
	_uint						m_GpuTimerUsed = 0;					// 이번 프레임에 Begin 한 타이머 비트
	bool						m_GpuTimerPending[g_NumFrameResources] = {};	// 그 칸에 Resolve 해 둔 결과가 있는지
	double						m_GpuTimerSumMs[GT_END] = {};
	_uint						m_GpuTimerSamples = 0;
	double						m_GpuTimerAvgMs[GT_END] = {};		// 상태 콘솔이 0.25초마다 평균을 낸다

	/* 8주차: Compute Bloom 체인. 단계마다 Down(다운샘플 → 블러 결과) / Temp(가로 블러 임시 → 업샘플 누적) 텍스처 2장.
	   단계마다 따로 만든 텍스처라 상태 전환을 텍스처 단위로 한다 (밉 하나짜리 리소스 → 서브리소스 배리어가 필요 없다) */
	struct BLOOM_TEX
	{
		ID3D12Resource*			Res = nullptr;
		D3D12_RESOURCE_STATES	State = D3D12_RESOURCE_STATE_COMMON;
		UINT					Width = 0, Height = 0;
	};
	BLOOM_TEX					m_BloomDown[BLOOM_CHAIN_LEVELS];
	BLOOM_TEX					m_BloomTemp[BLOOM_CHAIN_LEVELS];
	UINT						m_BloomChainW = 0, m_BloomChainH = 0;	// 만들 때 기준 전체 해상도
	bool Create_BloomChain(UINT fullW, UINT fullH);
	void Release_BloomChain();
	// HDR RT(PIXEL|NON_PIXEL 읽기 상태) → 최종 Bloom SRV. B 키 보기 1 이면 prefilter 결과만
	D3D12_GPU_DESCRIPTOR_HANDLE Render_BloomCS(class CRenderTarget* pHDR, bool prefilterOnly);

	/* 8주차: Hi-Z 가림 컬링. 씬 뒤 깊이로 max 피라미드를 만들고 다음 프레임 메인 패스 컬링이 쓴다 */
	ID3D12Resource*				m_HiZ = nullptr;
	UINT						m_HiZScreenW = 0, m_HiZScreenH = 0, m_HiZMips = 0;
	bool						m_HiZValid = false;			// 이번 크기로 한 번이라도 만들었고 카메라가 있었는지
	_float4x4					m_HiZViewProj{};			// 피라미드를 만든 프레임의 메인 카메라 ViewProj
	ID3D12Resource*				m_CullStatsBuffer = nullptr;	// u3: [동적 통과, 동적 가림, 정적 통과, 정적 가림]
	ID3D12Resource*				m_CullStatsZero = nullptr;		// 매 프레임 0 으로 되돌릴 때 복사할 원본 (업로드 힙)
	ID3D12Resource*				m_CullStatsReadback = nullptr;	// 프레임 칸마다 16B
	bool						m_CullStatsPending[g_NumFrameResources] = {};
	UINT						m_CullStats[4] = {};
	bool Create_HiZ(UINT screenW, UINT screenH);
	void Build_HiZ();
	bool Create_CullStats();
	void Read_CullStats();

	/* 8주차: 디버그 선. Add_DebugLine 으로 모은 것을 Render 가 이번 프레임 버퍼에 올려 그리고 비운다 */
	vector<DebugLineVertex>		m_DebugLines;
	void Render_DebugLines();

	/* 9주차 전투 이펙트 파티클 */
	struct PARTICLE { PARTICLE_DESC Desc; float SpawnTime; };
	vector<PARTICLE>			m_Particles;
	vector<ParticleGPU>			m_ParticleUpload;		// 이번 프레임 살아 있는 것 (정렬 전)
	vector<std::pair<float, _uint>> m_ParticleOrder;	// (카메라 거리², m_ParticleUpload 칸) → 먼 것부터
	_uint						m_ParticleSeed = 1u;
	void Render_Particles();	// 반투명 다음. 깊이를 SRV 로 읽고 DSV 없이 HDR RT 에

	/* 8주차: SSAO (Deferred 전용). 절반 해상도 R8 2장: 0 결과, 1 블러 임시 */
	ID3D12Resource*				m_SsaoTex[2] = {};
	D3D12_RESOURCE_STATES		m_SsaoState[2] = {};
	UINT						m_SsaoW = 0, m_SsaoH = 0;
	bool Create_SsaoTextures(UINT w, UINT h);
	void Release_Ssao();
	void Dispatch_Ssao();			// G-Buffer 다음, 라이팅 전 (깊이·노멀을 Compute 가 읽는 상태에서)

	void Create_GpuTimers();
	void Read_GpuTimers();			// Render() 시작: 이 칸에 남은 결과 읽기 (펜스 대기가 끝난 칸이라 GPU 가 다 썼다)
	void Begin_GpuTimer(GPU_TIMER t);
	void End_GpuTimer(GPU_TIMER t);
	void Resolve_GpuTimers();		// Present 직전: 안 쓴 타이머도 채우고(초기화 안 된 쿼리 Resolve 금지) 읽기 버퍼로

private:
	class CGameInstance* m_GameInstance;

private:
	void Render_Priority();
	void Render_NonLight();
	void Render_NonBlend();
	void Render_Blend();
	void Render_UI();
	void Render_BulletPath();
	void Render_Skinned();	// RG_SKINNED. Caller sets the skinned PSO for the pass
	void Render_Instanced(INSTANCE_PIPELINE ePipeline, INSTANCE_PASS ePass);	// (종류, 패스) 의 인자 전부를 ExecuteIndirect 한 번으로. 부르는 쪽이 맞는 PSO 를 건다
	void Run_Submitters();		// RG_SUBMIT 오브젝트의 Render() = 제출
	void Dispatch_Culling();
	void Render_CullDebug();	// 3단계 디버그: Z 키 = 경계 구(초록 보임 / 빨강 잘림), Q 키로 고정한 컬링 절두체(노랑)	// 3단계: 인자 템플릿 복사 → 컬링 CS (패스마다) → 배리어. Render() 의 커맨드 리스트 리셋 직후
	void Build_IndirectDraws();	// Render() 시작: 제출분을 메시별로 정렬 → 오브젝트 버퍼 + 간접 인자 버퍼 채우기
	HRESULT Create_CommandSignatures();
	void Build_StaticDraws();		// 6주차: 정적 인스턴스 → 정렬·묶기 → 스테이징 + 정적 인자 템플릿 (GPU 대기 후 버퍼를 새로 만든다)
	void Upload_StaticBuffers();	// 6주차: 스테이징 → Default 힙 복사 기록 (Build_StaticDraws 다음 커맨드 리스트에서 한 번)
	void Release_StaticBuffers();
	void Dispatch_GrassTrample();	// 6주차: 눌림 맵 Compute (회복 + 발자국). 컬링 다음, 그래픽 패스 전
	void Bind_GrassParams();		// 6주차: DefaultRS slot 16 지면 상수, slot 17 눌림 맵, slot 18 바퀴 자국 맵 (메인 패스 시작에 한 번)
	void Create_TrackMarkMap();		// 6주차: 바퀴 자국 텍스처 + SRV/UAV (Set_GrassField 에서)
	void Dispatch_TrackMarks();		// 6주차: 탱크마다 차체 둘레 사각형만 Dispatch → 궤도 밑 텍셀에 자국
	bool Create_SmokeResources();	// 7주차: 처음 연막이 터질 때 복셀·노이즈 텍스처, 업로드 버퍼, 절반 해상도 RT
	void Prepare_Smoke();			// 7주차: 노이즈 생성(한 번) + 새 연막 복셀 복사 + 탱크가 헤친 자리(매 프레임). 컬링 다음, 그래픽 패스 전
	void Dispatch_SmokeCarve();		// 7주차: 파임/밀림 Compute (회복 + 탱크 상자로 다시 파기)
	void Render_Smoke(UINT pointLightCount);	// 7주차: 레이마칭(절반 해상도) → 깊이 맞춰 HDR RT 에 합성. 스카이 다음, 반투명 전
	void Release_Smoke();
	void Bind_ObjectBuffer();		// DefaultRS slot 12: this frame object buffer, slot 13: object base = 0, slot 14: track deform buffer
	void Bind_DefaultRS_for_MainPass();	// DefaultRS + PassCB(0) + shadow map + texture table + debug mode
	void Bind_TrackRig();				// DefaultRS slot 11: tank track rig buffer (TrackLinkMove in Common.hlsl)
	void Handle_DebugKeys();			// debug view / bloom / tonemap / forward-deferred keys
	void Handle_ShadowKeys();			// 8주차: F2 그림자맵 크기, F3 PCF 반경 (Render() 맨 앞, 커맨드 기록 전 - 자원을 새로 만들 수 있게)
	void Render_Scene_Forward();		// old path: everything lit while drawing, into the HDR RT
	void Render_Scene_Deferred();		// G-Buffer pass -> lighting pass -> sky + transparent forward, into the HDR RT
	void Render_GBufferThumbnails();	// H key: small G-Buffer views at the top left of the back buffer
	void Update_StatusConsole();		// console window: render path, point lights, bloom, tonemap, debug view

private:
	//Todo : 나중에 PSO, RootSignature, FrameResource 등등 렌더링에 필요한 것들을 모두 모아놓고 Render()함수 안에서 처리하도록 만든다.

public:
	static CRenderer* Create(ID3D12Device* pDevice, ID3D12GraphicsCommandList* pCommandList,class CGameInstance* pInstance);
	CComponent* Clone(void* pArg) override;
	void Free() override;
};

END
