#pragma once
#include "Component.h"

BEGIN(Engine)

class CRenderObject;

class ENGINE_DLL CRenderer : public CComponent
{
public:
	enum RENDERGROUP { RG_PRIORITY, RG_NONLIGHT, RG_NONBLEND, RG_BLEND, RG_UI,RG_BULLETPATH, RG_SKINNED, RG_INSTANCED, RG_END };	// RG_SKINNED: skinned characters (week 3), own PSOs in shadow / forward / G-Buffer passes. RG_INSTANCED: object buffer instancing (GPU-driven step 1), same idea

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

private:
	vector<CRenderObject*> m_vRenderObjects[RG_END];
	int PassNum = 2;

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
	void Render_Instanced();	// RG_INSTANCED. Caller sets the instanced PSO for the pass (Shadow/GBuffer)InstancedPSO
	void Bind_ObjectBuffer();		// DefaultRS slot 12: this frame object buffer, slot 13: object base = 0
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
