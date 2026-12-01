#pragma once
#include "Base.h"

BEGIN(Engine)

class CGraphic_Dev : public CBase
{
	DECLARE_SINGLETON(CGraphic_Dev)

private:
	CGraphic_Dev();
	virtual ~CGraphic_Dev() = default;

public:
	ID3D12GraphicsCommandList*	Get_CommandList() { return m_CommandList; }
	ID3D12CommandQueue*			Get_CommandQueue() { return m_CommandQueue; }
	ID3D12Device*				Get_Device() { return m_Device; }
	UINT						Get_CBVUAVSRVHeapSize() { return m_CbvSrvUavDescriptorSize; }
	UINT						Get_DSVSize() { return m_DsvDescriptorSize; }
	void Execute_CommandList();

public:
	void Set_ViewPort_and_ScissorRect() {
		m_CommandList->RSSetViewports(1, &m_ScreenViewport);
		m_CommandList->RSSetScissorRects(1, &m_ScissorRect);
	}

#pragma region Initialize GraphicDev
public:
	void Initialize(WindowInfo windowInfo);

private:
	void CreateCommandObjects();
	void CreateSwapChain();
	void CreateRtvAndDsvDescriptorHeaps();


public:
	void Set_WindowInfo(WindowInfo windowInfo);
	void OnResize();

#pragma endregion

public: // For SwapChain
	ID3D12Resource* CurrentBackBuffer() const;
	D3D12_CPU_DESCRIPTOR_HANDLE CurrentBackBufferView() const;
	D3D12_CPU_DESCRIPTOR_HANDLE DepthStencilView() const;
	// 메인 깊이 버퍼 리소스 (R24G8_TYPELESS). Deferred 라이팅 패스가 SRV 로 읽는다. 평소 상태는 DEPTH_WRITE
	ID3D12Resource* Get_DepthStencilBuffer() const { return m_DepthStencilBuffer; }
	// 엔진 오프스크린 RT용 RTV 칸 (0 ~ RTV_ENGINE_RESERVED-1). 백버퍼 RTV 바로 뒤에 있다
	D3D12_CPU_DESCRIPTOR_HANDLE EngineRtv(UINT slot) const;
	// 렌더 해상도 (= 백버퍼 크기). 창 크기와는 다르다 (MainApp WM_SIZE 주석 참고)
	UINT Get_ClientWidth() const { return static_cast<UINT>(m_ClientWidth); }
	UINT Get_ClientHeight() const { return static_cast<UINT>(m_ClientHeight); }

public: //For 

	void LogAdapters();
	void LogAdapterOutputs(IDXGIAdapter* adapter);
	void LogOutputDisplayModes(IDXGIOutput* output, DXGI_FORMAT format);

public: //For Draw
	// clearDepth = false: 깊이를 지우지 않는다. Deferred 의 G-Buffer 썸네일이 백버퍼 패스에서 이번 프레임 깊이를 읽기 때문
	// (백버퍼 패스의 합성/복사/UI PSO 는 모두 깊이 테스트를 안 해서 지울 필요가 원래 없다)
	void Set_BackBuffer_and_DSV(bool clearDepth = true);
	void Present();

private:
	bool						m4xMsaaState = false;
	UINT						m4xMsaaQuality = 0;

	IDXGIFactory4*				m_dxgiFactory = nullptr;
	IDXGISwapChain*				m_SwapChain = nullptr;
	ID3D12Device*				m_Device = nullptr;

	ID3D12CommandQueue*			m_CommandQueue = nullptr;
	ID3D12CommandAllocator*		m_CommandListAlloc = nullptr;
	ID3D12GraphicsCommandList*	m_CommandList = nullptr;

	static const int            SwapChainBufferCount = 2;
	int                         m_CurrBackBuffer = 0;
	ID3D12Resource*				m_SwapChainBuffer[SwapChainBufferCount]{ nullptr };
	ID3D12Resource*				m_DepthStencilBuffer = nullptr;

	ID3D12DescriptorHeap*		m_RtvHeap = nullptr;
	ID3D12DescriptorHeap*		m_DsvHeap = nullptr;

	D3D12_VIEWPORT              m_ScreenViewport;
	D3D12_RECT                  m_ScissorRect;

	UINT                        m_RtvDescriptorSize = 0;
	UINT                        m_DsvDescriptorSize = 0;
	UINT                        m_CbvSrvUavDescriptorSize = 0;

	D3D_DRIVER_TYPE             m_d3dDriverType = D3D_DRIVER_TYPE_HARDWARE;
	DXGI_FORMAT                 m_BackBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
	DXGI_FORMAT                 m_DepthStencilFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

	//Window Info
	int                         m_ClientWidth = 1920;
	int                         m_ClientHeight = 1080;
	HWND                        m_hMainWnd = nullptr;
	bool                        m_isFullScreen = false;

public:
	void Free()override;
};

END