#pragma once
#include "Component.h"

BEGIN(Engine)

class CRenderObject;
class CVIBuffer;

class ENGINE_DLL CRenderer : public CComponent
{
public:
	enum RENDERGROUP { RG_PRIORITY, RG_NONLIGHT, RG_NONBLEND, RG_BLEND, RG_UI,RG_BULLETPATH, RG_SKINNED, RG_END };	// RG_SKINNED: skinned characters (week 3), own PSOs in shadow / forward / G-Buffer passes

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
	static void Set_StatusExtraLines(const wstring& lines);	// extra lines for the status console (e.g. animation state), one per \n

	/* GPU 주도 렌더링 2단계: 오브젝트는 Draw 를 직접 부르지 않고 "이 메시를 이 데이터로 하나 그려 달라" 고 제출만 한다.
	   LateTick 에서 부른다 (BeginFrame 뒤, Render 앞). 렌더러가 Render() 시작에서 메시별로 모아
	   오브젝트 버퍼 + 간접 인자 버퍼를 채우고, 그림자/메인 패스마다 ExecuteIndirect 한 번으로 전부 그린다.
	   pMesh 는 그 프레임이 끝날 때까지 살아 있어야 한다 (AddRef 안 함). 삼각형 리스트, 인덱스 버퍼 전체를 그린다.
	   pTrack: 탱크 궤도 메시만 넘긴다. 렌더러가 궤도 버퍼에 복사하고 data.ExtraIndex 를 채운다 (nullptr = 변형 없음)
	   묶는 기준은 메시 포인터가 아니라 정점 버퍼 GPU 주소: Clone 한 메시는 CVIBuffer 객체는 달라도 GPU 버퍼는 같아서 한 Draw 로 묶인다 */
	void Submit_Instance(CVIBuffer* pMesh, const ObjectData& data, const TrackDeformData* pTrack = nullptr);

private:
	vector<CRenderObject*> m_vRenderObjects[RG_END];
	int PassNum = 2;

	/* 2단계 간접 그리기 */
	struct SubmittedInstance {
		UINT64			Key;		// 정점 버퍼 GPU 주소 (정렬·묶기 기준)
		CVIBuffer*		pMesh;
		ObjectData		Data;
		bool			HasTrack;
		TrackDeformData	Track;
	};
	vector<SubmittedInstance>	m_SubmittedInstances;			// 이번 프레임 제출분. Build_IndirectDraws 가 비운다
	ID3D12CommandSignature*		m_InstancedCmdSignature = nullptr;	// VBV + IBV + 루트 상수(slot 13) + DrawIndexed
	_int						m_IndirectArgFirst = -1;		// 이번 프레임 인자 버퍼 첫 칸. -1 = 그릴 것 없음
	_uint						m_IndirectArgCount = 0;			// 인자 개수 = 메시 종류 수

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
	void Render_Instanced();	// 제출된 인스턴스 전부를 ExecuteIndirect 한 번으로. 부르는 쪽이 패스에 맞는 (Shadow/GBuffer)InstancedPSO 를 건다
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
