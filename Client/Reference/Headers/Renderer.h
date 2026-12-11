#pragma once
#include "Component.h"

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
		IP_END
	};
	/* 어느 패스에서 그릴지 (비트). 지형처럼 패스마다 컬링 결과가 다른 것만 나눠서 넘긴다 */
	enum PASS_MASK { PASS_SHADOW = 1, PASS_MAIN = 2, PASS_ALL = 3 };
	enum INSTANCE_PASS { IPASS_SHADOW, IPASS_MAIN, IPASS_END };

	/* Submit_Draw 의 추가 옵션. 기본값 = Submit_Instance 와 같다 */
	struct SUBMIT_DESC {
		const TrackDeformData*	pTrack = nullptr;			// 탱크 궤도만
		INSTANCE_PIPELINE		Pipeline = IP_DEFAULT;
		_uint					PassMask = PASS_ALL;
		UINT					IndexCount = 0;				// 0 = 인덱스 버퍼 전체. 지형 청크처럼 한 버퍼의 일부만 그릴 때
		UINT					StartIndex = 0;
		INT						BaseVertex = 0;
		const _float4*			pLocalSphere = nullptr;		// 3단계 컬링용 경계 구 (메시 공간, xyz 중심 w 반지름). nullptr = pMesh->Get_LocalSphere()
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

private:
	vector<CRenderObject*> m_vRenderObjects[RG_END];
	int PassNum = 2;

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
	};
	struct ARG_RANGE { _int First = -1; _uint Count = 0; };		// 인자 버퍼 안에서 (패스, 종류) 하나의 구간
	vector<SubmittedInstance>	m_SubmittedInstances;			// 이번 프레임 제출분. Build_IndirectDraws 가 비운다
	ID3D12CommandSignature*		m_InstancedCmdSignature = nullptr;	// VBV + IBV + 루트 상수(slot 13) + DrawIndexed
	ARG_RANGE					m_ArgRanges[IPASS_END][IP_END];	// 이번 프레임 인자 구간. Count 0 = 그릴 것 없음
	ARG_RANGE					m_ArgTotal;						// 3단계: 이번 프레임 인자 전체 구간 (템플릿 → GPU 인자 버퍼 복사 범위)
	ARG_RANGE					m_CullRanges[IPASS_END];		// 3단계: 패스별 컬링 입력 구간 (m_CullInstanceBuffer)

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
	void Bind_ObjectBuffer();		// DefaultRS slot 12: this frame object buffer, slot 13: object base = 0, slot 14: track deform buffer
	void Bind_DefaultRS_for_MainPass();	// DefaultRS + PassCB(0) + shadow map + texture table + debug mode
	void Bind_TrackRig();				// DefaultRS slot 11: tank track rig buffer (TrackLinkMove in Common.hlsl)
	void Handle_DebugKeys();			// debug view / bloom / tonemap / forward-deferred keys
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
