#include "Client_pch.h"
#include "MainApp.h"
#include "ModelBaker.h"
#include "DefaultObj.h"
#include "Camera_Free.h"
#include "BoxObj.h"
#include "Tank.h"
#include "Terrain.h"
#include "Effect.h"
#include "UICrossHair.h"
#include "WinningTeam.h"
#include "Tree.h"
#include "Grass.h"
#include "UIHP.h"
#include "UIReloading.h"
#include "UISelectPos.h"
#include "UIDamaged.h"
#include "UIKill.h"
#include "UITeamPercent.h"
#include "Drone.h"
#include "Camera_Drone.h"
#include "BulletPath.h"
#include "Zet.h"
#include "UINumber.h"
#include "UISkillBox.h"
#include "AirDrop.h"
#include "UI_DEFEAT.h"
#include "UI_VICTORY.h"
#include "FMOD_Manager.h"
#include "UITime.h"
#include "Ping.h"
#include "UICompass.h"
#include "SmokeEffect.h"
#include "Character.h"
#include "SkinnedModel.h"
#include "OfflineMatch.h"
/*-----------------
	For Server
-----------------*/
#include "Client_Globals.h"
#include "ClientPacketHandler.h"
#include "Network_Manager.h"

/*----------------
	For Lobby
---------------*/
#include "GameLobby.h"

IMPLEMENT_SINGLETON(CMainApp)

bool RunLobbyWindowLoop(HINSTANCE hInstance, int showCmd);
LRESULT CALLBACK LobbyWndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam);
HWND g_hWnd;



LRESULT CALLBACK
MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	// CreateWindow가 완료되기 전에는 mhMainWnd는 유효하지 않습니다.
	// 하지만 CreateWindow가 완료되기 전에 메세지 (예를 들어 WM_CREATE)를
	// 받을 수 있기 때문에 hwnd를 전달합니다.
	return CMainApp::Get_Instance()->MsgProc(hwnd, msg, wParam, lParam);
}

/*---------------------------------------------------------------------------
	FBX → .bin 굽기 (개발용, D3D 없이 돈다)

		00.MainApp.exe -bake

	로 실행하면 로비도 창도 안 띄우고 모델만 구운 뒤 바로 끝난다.
	모델(FBX)을 새로 넣거나 바꿨을 때 한 번만 돌리면 된다.
	여기 목록은 아래 Initialize 의 AddPrototype 과 반드시 같아야 한다
	(피벗행렬/type 이 다르면 모양이 틀어진다).
---------------------------------------------------------------------------*/
static void Bake_All_Models()
{
	CModelBaker::Bake_Tank_Meshes("../bin/Models/Tank/M1A2.fbx", "../bin/Models/Tank/",
		XMMatrixScaling(0.01f, 0.01f, 0.01f));

	const _matrix TreePivot = XMMatrixRotationX(XMConvertToRadians(-90.f));
	CModelBaker::Bake_MeshModel("../bin/Models/Tree/Dead_Trunk_1.FBX", "../bin/Models/Tree/Dead_Trunk_1.bin", TreePivot, 0);
	CModelBaker::Bake_MeshModel("../bin/Models/Tree/Dead_Trunk_2.FBX", "../bin/Models/Tree/Dead_Trunk_2.bin", TreePivot, 0);
	CModelBaker::Bake_MeshModel("../bin/Models/Tree/Dead_Tree_3.FBX", "../bin/Models/Tree/Dead_Tree_3.bin", TreePivot, 0);
	CModelBaker::Bake_MeshModel("../bin/Models/Tree/Dead_Tree_4.FBX", "../bin/Models/Tree/Dead_Tree_4.bin", TreePivot, 0);
	CModelBaker::Bake_MeshModel("../bin/Models/Tree/Dead_Tree_5.FBX", "../bin/Models/Tree/Dead_Tree_5.bin", TreePivot, 0);
	CModelBaker::Bake_MeshModel("../bin/Models/Tree/Dead_Tree_6.FBX", "../bin/Models/Tree/Dead_Tree_6.bin", TreePivot, 0);

	CModelBaker::Bake_MeshModel("../bin/Models/Drone/Drone.fbx", "../bin/Models/Drone/Drone.bin",
		XMMatrixScaling(0.01f, 0.01f, 0.01f), 1);

	CModelBaker::Bake_MeshModel("../bin/Models/Zet/Zet1.fbx", "../bin/Models/Zet/Zet1.bin",
		XMMatrixScaling(0.01f, 0.01f, 0.01f) * XMMatrixRotationY(3.141592f * 0.5f), 1);

	MessageBoxA(nullptr, "Model bake finished.", "ModelBaker", MB_OK);
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE prevInstance,
	PSTR cmdLine, int showCmd){
	//_CrtSetBreakAlloc(8420);
	//_CrtSetBreakAlloc(14455);
	//_CrtSetBreakAlloc(14461);

	if (nullptr != cmdLine && nullptr != strstr(cmdLine, "-bake"))
	{
		Bake_All_Models();
		return 0;
	}

	if (!RunLobbyWindowLoop(hInstance, showCmd))
	return 0;

	CMainApp* mainApp = CMainApp::Get_Instance();
	if (FAILED(mainApp->Initialize(hInstance)))
		return 0;

	return mainApp->Run();
}

CMainApp::CMainApp() : m_Timer(CTimer::Get_Instance()), m_Input_Dev(CRawInput::Get_Instance())
{
}

static const XMFLOAT3 g_RespawnPositions[8] =
{
	XMFLOAT3(RESPAWNPOS_1),
	XMFLOAT3(RESPAWNPOS_2),
	XMFLOAT3(RESPAWNPOS_3),
	XMFLOAT3(RESPAWNPOS_4),
	XMFLOAT3(RESPAWNPOS_5),
	XMFLOAT3(RESPAWNPOS_6),
	XMFLOAT3(RESPAWNPOS_7),
	XMFLOAT3(RESPAWNPOS_8),
};


HRESULT CMainApp::Initialize(HINSTANCE g_hInstance)
{
	Initialize_MainWindow(g_hInstance);
	m_GameInstance = CGameInstance::Get_Instance();
	m_Input_Dev->Initialize(m_hMainWnd);

	WindowInfo WI;
	WI.Wincx = m_ClientWidth;
	WI.Wincy = m_ClientHeight;
	WI.windowHandle = m_hMainWnd;
	WI.isFullScreen = m_FullscreenState;

	m_GameInstance->Initialize(WI, m_Input_Dev);



	m_PhysicsEngine = MyPhysicsEngine::CMyPhysicsEngine::Get_Instance();
	m_PhysicsEngine->Initialize_PhysX();
	m_PhysicsEngine->Add_Terrain_From_File("../bin/Models/Terrain/HeightD.png", 1.f, 1.f);
	m_PhysicsEngine->MyPhysicsEngine::CMyPhysicsEngine::Add_Tank(0.f,40.f,0.f);


	m_GameInstance->AddPrototype("TransformCom", CTransform::Create(GETDEVICE, GETCOMMANDLIST));
	m_GameInstance->AddPrototype("VIBuffer_GeosCom", CVIBuffer_Geos::Create(GETDEVICE, GETCOMMANDLIST));
	m_GameInstance->AddPrototype("TerrainCom", CVIBuffer_Terrain::Create(GETDEVICE, GETCOMMANDLIST, "../bin/Models/Terrain/Terrain4096.hgt"));
	m_GameInstance->AddPrototype("ModelCom", CModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), CModel::TYPE_ANIM, "../bin/Models/Tank/M1A2.fbx",
		XMMatrixScaling(0.01f, 0.01f, 0.01f)));
	m_GameInstance->AddPrototype("VIBuffer_QuadCom", CVIBuffer_Quad::Create(GETDEVICE, GETCOMMANDLIST));

	m_GameInstance->AddPrototype("TreeModel1", CMeshModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), "../bin/Models/Tree/Dead_Trunk_1.FBX", XMMatrixRotationX(XMConvertToRadians(-90.f))));
	m_GameInstance->AddPrototype("TreeModel2", CMeshModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), "../bin/Models/Tree/Dead_Trunk_2.FBX", XMMatrixRotationX(XMConvertToRadians(-90.f))));
	m_GameInstance->AddPrototype("TreeModel3", CMeshModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), "../bin/Models/Tree/Dead_Tree_3.FBX", XMMatrixRotationX(XMConvertToRadians(-90.f))));
	m_GameInstance->AddPrototype("TreeModel4", CMeshModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), "../bin/Models/Tree/Dead_Tree_4.FBX", XMMatrixRotationX(XMConvertToRadians(-90.f))));
	m_GameInstance->AddPrototype("TreeModel5", CMeshModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), "../bin/Models/Tree/Dead_Tree_5.FBX", XMMatrixRotationX(XMConvertToRadians(-90.f))));
	m_GameInstance->AddPrototype("TreeModel6", CMeshModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), "../bin/Models/Tree/Dead_Tree_6.FBX", XMMatrixRotationX(XMConvertToRadians(-90.f))));

	m_GameInstance->AddPrototype("DroneModel", CMeshModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), "../bin/Models/Drone/Drone.fbx",XMMatrixScaling(0.01f,0.01f,0.01f), 1));

	m_GameInstance->AddPrototype("ZetModel", CMeshModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), "../bin/Models/Zet/Zet1.fbx",  
		XMMatrixScaling(0.01f, 0.01f, 0.01f) * XMMatrixRotationY(3.141592 * 0.5f) ,1));

	m_GameInstance->Add_PrototypeObject("Camera", CCamera_Free::Create());
	m_GameInstance->Add_PrototypeObject("DefaultObject", CDefaultObj::Create());
	m_GameInstance->Add_PrototypeObject("Effect", CEffect::Create());
	m_GameInstance->Add_PrototypeObject("SmokeEffect", CSmokeEffect::Create());
	m_GameInstance->Add_PrototypeObject("Tank", CTank::Create());
	m_GameInstance->Add_PrototypeObject("Terrain", CTerrain::Create());
	m_GameInstance->Add_PrototypeObject("UICrossHair", CUICrossHair::Create());
	m_GameInstance->Add_PrototypeObject("UIHP", CUIHP::Create());
	m_GameInstance->Add_PrototypeObject("UIReloading", CUIReloading::Create());
	m_GameInstance->Add_PrototypeObject("UISelectPos", CUISelectPos::Create());
	m_GameInstance->Add_PrototypeObject("UIDamaged", CUIDamaged::Create());
	m_GameInstance->Add_PrototypeObject("UIKill", CUIKill::Create());
	m_GameInstance->Add_PrototypeObject("UITeamPercent", CUITeamPercent::Create());
	m_GameInstance->Add_PrototypeObject("UINumber", CUINumber::Create());
	m_GameInstance->Add_PrototypeObject("UISkillbox", CUISkillBox::Create());
	m_GameInstance->Add_PrototypeObject("UIAirDrop", CUI_AirDrop::Create());
	m_GameInstance->Add_PrototypeObject("DefeatUI", CUI_DEFEAT::Create());
	m_GameInstance->Add_PrototypeObject("VictoryUI", CUI_VICTORY::Create());
	m_GameInstance->Add_PrototypeObject("UITime", CUITime::Create());
	m_GameInstance->Add_PrototypeObject("UICompass", CUICompass::Create());

	m_GameInstance->Add_PrototypeObject("WinningTeam", CWinningTeam::Create());
	m_GameInstance->Add_PrototypeObject("Tree", CTree::Create());
	m_GameInstance->Add_PrototypeObject("Grass", CGrass::Create());	// 6주차 풀숲
	m_GameInstance->Add_PrototypeObject("Drone", CDrone::Create());
	m_GameInstance->Add_PrototypeObject("Zet", CZet::Create());
	m_GameInstance->Add_PrototypeObject("Camera_Drone", CCamera_Drone::Create());
	m_GameInstance->Add_PrototypeObject("BulletPath", CBulletPath::Create());

	m_GameInstance->Add_PrototypeObject("Ping", CPing::Create());

	// 3주차 스키닝 캐릭터. .skm 이 있을 때만 (Client/Tools/SkinBaker/bake_character.bat 으로 FBX 에서 굽는다)
	// 게임은 FBX/assimp 를 쓰지 않고 구운 바이너리만 읽는다. 같은 폴더의 .anm 클립도 전부 읽는다
	bool bHasCharacter = false;
	{
		const string strCharacterPath = "../bin/Models/Character/Character.skm";
		if (CModelBaker::Is_File_Exist(strCharacterPath))
		{
			CSkinnedModel* pCharacterModel = CSkinnedModel::Create(m_GameInstance->Get_Device(), m_GameInstance->Get_CommandList(), strCharacterPath);
			if (nullptr != pCharacterModel)
			{
				pCharacterModel->Load_Clips_In_Folder();
				m_GameInstance->AddPrototype("CharacterModel", pCharacterModel);
				m_GameInstance->Add_PrototypeObject("Character", CCharacter::Create());
				bHasCharacter = true;
			}
		}
	}

	auto* FM = FMOD_Manager::Get_Instance();
	if (!FM->Initialize(512, /*distanceScale*/1.0f)) {
		MessageBox(nullptr, L"FMOD init failed", L"Error", MB_OK);
		return E_FAIL;
	}


	FM->LoadSound("Tank_Engine_Sound", "../bin/Sounds/Engine.wav",  true, true, true);
	FM->LoadSound("Tank_Track_Sound", "../bin/Sounds/Track.wav",   true, true, true);

	// 3D 원샷 = 발사/폭발
	FM->LoadSound("Tank_Shot", "../bin/Sounds/CannonShot.wav", true, false, false);
	FM->LoadSound("Explosion", "../bin/Sounds/WeaponHit.wav", true, false, false);

	FM->LoadSound("AirDrop", "../bin/Sounds/AirDrop.wav",
		/*is3D=*/false, /*loop=*/false, /*stream=*/false);


	FM->LoadSound("KillSound", "../bin/Sounds/KILL.wav",
		/*is3D=*/false, /*loop=*/false, /*stream=*/false);
	FM->LoadSound("DeadSound", "../bin/Sounds/DEAD.wav",
		/*is3D=*/false, /*loop=*/false, /*stream=*/false);

	// 감쇠 세팅(필요에 맞게 조정)
	FM->SetSound3DDistance("Tank_Engine_Sound", 3.0f, 70.0f);
	FM->SetSound3DRolloff("Tank_Engine_Sound", AudioRolloff::Inverse);

	FM->SetSound3DDistance("Tank_Track_Sound", 3.0f, 30.0f);
	FM->SetSound3DRolloff("Tank_Track_Sound", AudioRolloff::Linear);

	FM->SetSound3DDistance("Tank_Shot",3.0f, 20.0f);
	FM->SetSound3DRolloff("Tank_Shot", AudioRolloff::Linear);

	FM->SetSound3DDistance("Explosion", 7.0f, 200.0f);
	FM->SetSound3DRolloff("Explosion", AudioRolloff::Inverse);



	FM->LoadSound("Drone_Fly_Sound", "../bin/Sounds/DroneFly.wav", true, true, true);
	FM->SetSound3DDistance("Drone_Fly_Sound", 3.0f, 70.0f);
	FM->SetSound3DRolloff("Drone_Fly_Sound", AudioRolloff::Inverse);





	m_GameInstance->AddObject("Terrain", "Terrain", nullptr);

	if (Network_Manager::GetInstance()->isConnected()) {

		const auto& roomPlayers = Network_Manager::GetInstance()->GetRoomPlayers();
		int myPos = Network_Manager::GetInstance()->GetMyInGame_Data().Position; // 내 포지션

		// map<조종수 포지션, 해당 탱크에 탑승할 플레이어들>
		std::map<int, std::vector<Room_Ready_Data>> tankSlotMap;

		for (size_t i = 0; i < roomPlayers.size(); ++i)
		{
			const Room_Ready_Data& player = roomPlayers[i];


			int pos = player.Position;
			int keyPos = (pos % 2 == 0) ? pos - 1 : pos; // 짝수는 조종수 포지션으로 매핑
			tankSlotMap[keyPos].push_back(player);
		}

		int tankIndex = 0;

		for (std::map<int, std::vector<Room_Ready_Data>>::iterator it = tankSlotMap.begin(); it != tankSlotMap.end(); ++it)
		{
			int driverPosition = it->first;
			const std::vector<Room_Ready_Data>& playerList = it->second;

			// 팀 구분
			bool isBlue = (driverPosition <= 8);

			// 탱크 위치 설정
			float x = 50.f * tankIndex;
			float y = 40.f;
			float z = isBlue ? 50.f : 150.f;

			_matrix tankMat = XMMatrixTranslation(x, y, z);
			m_GameInstance->AddObject("Tank", "Tank", &tankMat);

			_matrix DroneMat = XMMatrixTranslation(x, y + 50.f, z);
			m_GameInstance->AddObject("Drone", "Drone", &DroneMat);
		

			CTank* tank = dynamic_cast<CTank*>(m_GameInstance->GetGameObject("Tank", tankIndex));
			CDrone* drone = dynamic_cast<CDrone*>(m_GameInstance->GetGameObject("Drone", tankIndex));

			if (tank && drone)
			{
				tank->Set_Team(isBlue + 1);

				// 탑승자 중 내 플레이어 포지션 확인
				for (size_t j = 0; j < playerList.size(); ++j)
				{
					const Room_Ready_Data& player = playerList[j];
					if (player.Position == myPos)  // <-- ID 대신 포지션 비교
					{
						drone->Set_My_Drone();
						tank->set_MyPlayer();

						tank->Set_Team(3);
						if (player.Position % 2 == 0) {

							Network_Manager::GetInstance()->MyPosMode = POS_POSU;
							CStateMgr::Get_Instance()->Set_GameMode(GM_FPS);
							Network_Manager::GetInstance()->MyControlTarget = CONTROL_POSIN;
						}
						else {

							Network_Manager::GetInstance()->MyPosMode = POS_DRIVER;
							CStateMgr::Get_Instance()->Set_GameMode(GM_TPS);
							Network_Manager::GetInstance()->MyControlTarget = CONTROL_TANK;
						}

						/*  ★ 예전에는 자리 1번이면 무조건 POS_MASTER 로 덮었다.
							MASTER 는 혼자서 조종·조준·드론을 전부 하는 모드다(오프라인 테스트용).
							포수가 같이 탄 상태에서 이걸 쓰면 한 탱크의 포탑 주인이 둘이 된다:

							  - MASTER 는 LateTick 에서 RotPotap_And_Posin 으로 '자기 카메라'를 따라 포탑을 돌리고,
							  - ClientPacketHandler 의 마스터 분기가 비어 있어(//마스터 포지션)
							    포수가 보낸 포탑각을 그냥 버리며,
							  - 게다가 C_MOVEMENT 로 자기 포탑각을 실어 보내 서버에 있는 포수 값을 덮는다.

							그래서 2인 플레이에서 포수가 아무리 화면을 돌려도
							1번 화면에서는 포탑이 따라 돌지 않았다.

							이제 '이 탱크에 나 혼자일 때' 로 좁힌다. 혼자면 예전처럼 다 조작하고,
							둘이면 1번은 홀수라 위에서 정해진 POS_DRIVER 로 남는다.
							그러면 조종수는 차체만, 포수는 포탑만 주인이 되어 서로 덮어쓰지 않는다.   */
						if (player.Position == 1 && playerList.size() == 1) {
							Network_Manager::GetInstance()->MyPosMode = POS_MASTER;
							CStateMgr::Get_Instance()->Set_GameMode(GM_TPS);
							Network_Manager::GetInstance()->MyControlTarget = CONTROL_TANK;
						}

						Network_Manager::GetInstance()->SetMyTankIndex(tankIndex);
						if (tankIndex >= 0 && tankIndex < 8)
						{
							const XMFLOAT3& pos = g_RespawnPositions[tankIndex];
							tank->Set_MyPos(pos.x, pos.y, pos.z);
							XMFLOAT4X4 worldFloat4x4;
							XMStoreFloat4x4(&worldFloat4x4, tank->Get_WorldMatrix());
							drone->Set_My_DronePos_OnTank(worldFloat4x4);
						}
					}
				}
			}

			++tankIndex;
		}


		uint8 MyPos = Network_Manager::GetInstance()->myPosition;
	}
	else {
		Network_Manager::GetInstance()->MyPosMode = POS_MASTER;

		CStateMgr::Get_Instance()->Set_GameMode(GM_TPS);

		_matrix mat1 = XMMatrixTranslation(10.f, 40.f, 10.f);
		m_GameInstance->AddObject("Tank", "Tank", &mat1);
		dynamic_cast<CTank*>(m_GameInstance->GetGameObject("Tank", 0))->set_MyPlayer();
		dynamic_cast<CTank*>(m_GameInstance->GetGameObject("Tank", 0))->Set_MyPos(10.f, 40.f, 10.f);

		/* 적 AI 탱크 (빨강). 위치·포탑은 COfflineMatch 가 매 프레임 '남의 탱크' 경로로 넣는다.
		   예전엔 여기 탱크 하나를 그냥 세워 둬서, 아무도 위치를 안 넣어 주니 y=40 공중에 떠 있었다 */
		for (int i = 0; i < OFFLINE_AI_TANK_COUNT; ++i)
		{
			_matrix matAI = XMMatrixTranslation(0.f, 40.f, 150.f);
			m_GameInstance->AddObject("Tank", "Tank", &matAI);
		}



		CTank* tank = dynamic_cast<CTank*>(m_GameInstance->GetGameObject("Tank", 0));
		_matrix mat3 = XMMatrixTranslation(10.f, 80.f, 10.f);

		m_GameInstance->AddObject("Drone", "Drone", &mat3);
		dynamic_cast<CDrone*>(m_GameInstance->GetGameObject("Drone", 0))->Set_My_Drone();
		XMFLOAT4X4 worldFloat4x4;
		XMStoreFloat4x4(&worldFloat4x4, tank->Get_WorldMatrix());
		dynamic_cast<CDrone*>(m_GameInstance->GetGameObject("Drone", 0))->Set_My_DronePos_OnTank(worldFloat4x4);
	}


	_matrix matCamera = XMMatrixTranslation(0.f, 200.f, 0.f);
	m_GameInstance->AddObject("Camera", "Camera", &matCamera);

	m_GameInstance->AddObject("Camera_Drone", "Camera", nullptr);


	//TODOUI -> (모든 상황 전체 Render) 숫자 넣으면 그 숫자에 따라 출력되는 UI 만들기 (NumUI60X90),(NumUI30X40)
	//			TeamPercentUI변경
	//TODOUI -> (POSIN모드) -> AIR_STRIKE 스킬 UI, USEDRONE UI, AIRSTRIKE위에 쿨타임에 맞게 Render되는 빨간 쿨타임 박스 
	//TODOUI -> (Drone모드) -> FOLLW TANK UI, Drone화면UI, Drone모드에서 탱크 조준UI 지우기

	m_GameInstance->AddObject("UICrossHair", "UI", nullptr);
	m_GameInstance->AddObject("UIReloading", "UI", nullptr);
	m_GameInstance->AddObject("UIKill", "UI", nullptr);
	m_GameInstance->AddObject("UIDamaged", "UI", nullptr); //TODOUI Damaged와 Kill UI 줄이고, 이미지가 서로 바뀌어야 함
	m_GameInstance->AddObject("UITeamPercent", "UI", nullptr);
	m_GameInstance->AddObject("UISelectPos", "UI", nullptr);
	m_GameInstance->AddObject("UISkillbox", "UI", nullptr);
	m_GameInstance->AddObject("UIAirDrop", "UI", nullptr);
	m_GameInstance->AddObject("VictoryUI", "UI", nullptr);
	m_GameInstance->AddObject("DefeatUI", "UI", nullptr);
	m_GameInstance->AddObject("UINumber", "UINumber", nullptr); // 10	min
	m_GameInstance->AddObject("UINumber", "UINumber", nullptr);	// 1	min
	m_GameInstance->AddObject("UINumber", "UINumber", nullptr);	// 10	sec
	m_GameInstance->AddObject("UINumber", "UINumber", nullptr);	// 1	sec
	m_GameInstance->AddObject("UITime", "UI", nullptr);
	m_GameInstance->AddObject("UINumber", "UINumber", nullptr);	// 100	hp
	m_GameInstance->AddObject("UINumber", "UINumber", nullptr);	// 10	hp
	m_GameInstance->AddObject("UINumber", "UINumber", nullptr);	// 1	hp
	m_GameInstance->AddObject("UIHP", "UI", nullptr);//TODOUI -> HP바 변경, HP숫자 나오기
	m_GameInstance->AddObject("UICompass", "UI", nullptr);//TODOUI -> 알파값 만들기

	//m_GameInstance->AddObject("Effect", "Effect", &mat3);
	//_matrix mat4 = XMMatrixScaling(30.f,30.f,30.f) * XMMatrixTranslation(0.f, 100.f, 0.f);
	//m_GameInstance->AddObject("WinningTeam", "WinningTeam", &mat3);


	m_GameInstance->AddObject("Tree", "Tree", nullptr);
	m_GameInstance->AddObject("Grass", "Grass", nullptr);	// 6주차 풀숲 (지형 다음: 지형 높이를 읽는다)

	if (bHasCharacter)
		m_GameInstance->AddObject("Character", "Character", nullptr);



	XMMATRIX matZet = XMMatrixTranslation(20.f, 60.f, 20.f);
	m_GameInstance->AddObject("Zet", "Zet", &matZet);

	m_GameInstance->m_ShadowMap->Set_My_Tank_Index(Network_Manager::GetInstance()->GetMyTankIndex());

	/* 싱글플레이: 서버 대신 게임 규칙(피격, 점령, 에어드롭, 승패)과 적 AI 를 클라에서 돌린다 */
	if (!Network_Manager::GetInstance()->isConnected())
		COfflineMatch::Get_Instance()->Begin(OFFLINE_AI_TANK_COUNT);

	m_GameInstance->Execute_CommandList();

	m_GameInstance->Flush_CommandQueue();
	
	//((CUI_VICTORY*)m_GameInstance->GetGameObject("UI", 9))->set_render();
	//((CUI_DEFEAT*)m_GameInstance->GetGameObject("UI",10))->set_render();


	if (Network_Manager::GetInstance()->isConnected()) {
		auto sendBuffer = ClientPacketHandler::Make_C_LOADING_FINISH(1);
		Network_Manager::GetInstance()->Send(sendBuffer);
	}

	ShowCursor(FALSE);

	return S_OK;
}

// 12/22 시작하자마자 탱크가 지형 밑으로 떨어지던 문제.
// 물리 한 스텝에 프레임 시간을 그대로 넘겼는데, 첫 몇 프레임은 정적 오브젝트(풀숲·나무 약 95만 개) 정렬·업로드 때문에
// 한 프레임이 몇 초씩 걸린다 → PhysX 가 몇 초를 한 번에 적분해, 공중(y = 40)에서 떨어지던 탱크가 한 스텝에
// 수십 m 를 움직여 지형(heightfield)을 통과했다. heightfield 는 두께가 없어서 한 스텝에 건너뛰면 충돌을 못 잡는다.
// → 물리 한 스텝은 최대 1/30초. 긴 프레임에서는 물리가 실제 시간보다 느리게 가지만(잠깐 슬로 모션) 뚫리지 않는다
static const float PHYSICS_MAX_STEP = 1.f / 30.f;

float CMainApp::Clamp_PhysicsDelta(float dt)
{
	if (dt <= PHYSICS_MAX_STEP)
		return dt;
#if defined(DEBUG) | defined(_DEBUG)
	char msg[128];
	sprintf_s(msg, "[Physics] long frame %.3f s -> step clamped to %.3f s\n", dt, PHYSICS_MAX_STEP);
	OutputDebugStringA(msg);
#endif
	return PHYSICS_MAX_STEP;
}

int CMainApp::Run()
{
	MSG msg = { 0 };

	m_Timer->Reset();

	while (msg.message != WM_QUIT)
	{
		// 처리해야할 윈도우 메세지들이 있는지 확인합니다.
		if (PeekMessage(&msg, 0, 0, 0, PM_REMOVE))
		{
			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
		// 처리해야할 메세지가 없는 경우, 에니메이션과 게임을 처리합니다.
		else
		{
			m_Timer->Tick();

			bool isConnected = Network_Manager::GetInstance()->isConnected();
			bool isGameStart = Network_Manager::GetInstance()->GetGameStart();
			if (!m_AppPaused && (!isConnected || (isConnected && isGameStart)))
			{
				CalculateFrameStats();

				if (isConnected)
				{
					Network_Manager::GetInstance()->Dispatch(PacketQueueType::INGAME);
				}
				
				//CStateMgr::Set_GameMode((GameMode)(((int)CStateMgr::Get_GameMode()+1)%3));

				Update(m_Timer);
				m_PhysicsEngine->CMyPhysicsEngine::Update_PhysX(Clamp_PhysicsDelta(m_Timer->DeltaTime()));
				Late_Update(m_Timer);
				UpdateFMODListener();
				FMOD_Manager::Get_Instance()->Update();
				Draw();

				m_Input_Dev->UpdateKeyStates();
				m_Input_Dev->ResetPerFrame();


				RECT rect;
				GetClientRect(m_hMainWnd, &rect);         // 클라이언트 영역 좌표
				POINT center = {
					(rect.right - rect.left) / 2,
					(rect.bottom - rect.top) / 2
				};
				 
				// 클라이언트 좌표 → 스크린 좌표로 변환
				ClientToScreen(m_hMainWnd, &center);

				SetCursorPos(center.x, center.y);
			}
			else
			{
				Sleep(100);
			}
		}
	}
	RELEASE_INSTANCE(CMainApp);


	// Enable run-time memory check for debug builds.
#if defined(DEBUG) | defined(_DEBUG)
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

	return (int)msg.wParam;
}

LRESULT CMainApp::MsgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		// WM_ACTIVATE는 윈도우가 활성화 되거나 비활성화 될때 보내집니다.
		// 윈도우가 비활성화 되었을 때는 게임을 중지시키고
		// 다시 활성화 되었을 때는 게임을 다시 재게합니다.
	case WM_ACTIVATE:
		if (LOWORD(wParam) == WA_INACTIVE)
		{
			m_AppPaused = true;
			m_Timer->Stop();
		}
		else
		{
			m_AppPaused = false;
			m_Timer->Start();
		}
		return 0;

		// WM_SIZE는 사용자가 윈도우 크기를 변경할 때 보내집니다.
	case WM_SIZE:
		/*  ★ 여기서 m_ClientWidth/Height 를 덮으면 안 된다.
			그 둘은 창 크기가 아니라 '렌더 해상도(백버퍼)' 이고, 창을 줄였다고
			백버퍼가 따라 줄어드는 게 아니다. 예전 코드가 덮어쓰고 있었는데
			초기화가 끝난 뒤라 아무 데도 안 쓰여서 티가 안 났을 뿐이다.

			창 모드에서 사용자가 크기를 바꿨다면 그 크기를 기억해뒀다가
			전체 화면에서 돌아올 때 복원한다.                                  */
		if (!m_FullscreenState && wParam != SIZE_MINIMIZED)
		{
			m_WindowedWidth  = LOWORD(lParam);
			m_WindowedHeight = HIWORD(lParam);
		}
		return 0;

		// Alt + Enter : 전체 화면 <-> 창 모드
		// WM_KEYDOWN 이 아니라 WM_SYSKEYDOWN 으로 온다(Alt 가 눌려 있어서).
	case WM_SYSKEYDOWN:
		if (wParam == VK_RETURN && (lParam & (1 << 29)))
		{
			Toggle_Fullscreen();
			return 0;
		}
		break;		/* Alt+F4 는 DefWindowProc 가 WM_CLOSE 로 바꿔준다 - 가로채지 말 것 */

		/*  종료.

			게임 중에는 Run() 이 매 프레임 SetCursorPos 로 커서를 화면 한가운데로
			되돌린다(마우스 시점 조작 때문). 그래서 창의 X 버튼을 누를 수가 없었다.
			전체 화면일 때는 X 버튼 자체가 없다.
			그래서 키로 끄는 길을 하나 열어둔다.                                    */
	case WM_KEYDOWN:
		if (wParam == VK_ESCAPE)
		{
			/* 전체 화면이면 먼저 창 모드로 돌려놓는다. 안 그러면 확인 대화상자가
			   전체 화면 창 뒤에 가려 아무것도 못 하게 된다. */
			Apply_Fullscreen(false);

			/* 게임이 ShowCursor(FALSE) 로 커서를 숨겨놨다. 대화상자를 쓰려면 되돌려야 한다. */
			while (ShowCursor(TRUE) < 0) {}

			const int iAnswer = MessageBox(hwnd, L"게임을 종료할까요?", L"종료",
				MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);

			if (iAnswer == IDYES)
			{
				DestroyWindow(hwnd);		/* -> WM_DESTROY -> PostQuitMessage */
			}
			else
			{
				ShowCursor(FALSE);			/* 계속 하겠다면 다시 숨긴다 */
			}
			return 0;
		}
		break;

		// 윈도우가 파괴될 때 WM_DESTORY가 보내집니다.
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;

		// WM_MENUCAR는 메뉴가 활성화 될때 보내집니다.
		// 사용자가 니모닉, 가속기 키에 해당하지 않는 키를 누릅니다.
	case WM_MENUCHAR:
		// 알트 + 엔터를 입력시 비프음이 발생하는것을 방지합니다.
		return MAKELRESULT(0, MNC_CLOSE);

	case WM_INPUT:
		m_Input_Dev->Update_InputDev(lParam);
		return 0;

	case WM_KEYUP:

		return 0;
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}


HRESULT CMainApp::Initialize_MainWindow(HINSTANCE g_hInstance)
{
	m_hAppInst = g_hInstance;

	WNDCLASS wc;
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = MainWndProc;
	wc.cbClsExtra = 0;
	wc.cbWndExtra = 0;
	wc.hInstance = m_hAppInst;
	wc.hIcon = LoadIcon(0, IDI_APPLICATION);
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)GetStockObject(NULL_BRUSH);
	wc.lpszMenuName = 0;
	wc.lpszClassName = L"MainWnd";

	if (!RegisterClass(&wc))
	{
		MessageBox(0, L"RegisterClass Failed.", 0, 0);
		return false;
	}

	/*  예전에는 여기서 창을 1920x1080 WS_POPUP 으로 만들고 CW_USEDEFAULT 에 놓았다.
		화면이 그보다 작은 노트북에서는 창이 화면 밖으로 나가 잘렸다.
		(테두리가 없어서 옮기거나 줄일 수도 없었다)

		이제 이 모니터에 들어가는 크기로 만든다. 렌더 해상도는 1920x1080 그대로라
		화면이 작아도 잘리는 게 아니라 전체가 축소되어 보인다.                      */
	Calc_WindowedSize(&m_WindowedWidth, &m_WindowedHeight);

	RECT R = { 0, 0, m_WindowedWidth, m_WindowedHeight };
	AdjustWindowRect(&R, WS_OVERLAPPEDWINDOW, false);

	const int iOuterW = R.right - R.left;
	const int iOuterH = R.bottom - R.top;

	/* 작업 영역(작업 표시줄 제외) 한가운데에 놓는다. */
	RECT WorkArea = {};
	SystemParametersInfo(SPI_GETWORKAREA, 0, &WorkArea, 0);

	m_WindowedPosX = WorkArea.left + ((WorkArea.right - WorkArea.left) - iOuterW) / 2;
	m_WindowedPosY = WorkArea.top + ((WorkArea.bottom - WorkArea.top) - iOuterH) / 2;

	if (m_WindowedPosX < WorkArea.left)	m_WindowedPosX = WorkArea.left;
	if (m_WindowedPosY < WorkArea.top)	m_WindowedPosY = WorkArea.top;

	m_hMainWnd = CreateWindow(L"MainWnd", m_MainWndCaption.c_str(),
		WS_OVERLAPPEDWINDOW, m_WindowedPosX, m_WindowedPosY,
		iOuterW, iOuterH, 0, 0, m_hAppInst, 0);

	/*RECT R = { 0, 0, m_ClientWidth, m_ClientHeight };
	AdjustWindowRect(&R, WS_OVERLAPPEDWINDOW, false);
	int width = R.right - R.left;
	int height = R.bottom - R.top;

	m_hMainWnd = CreateWindow(L"MainWnd", m_MainWndCaption.c_str(),
		WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, width, height, 0, 0, m_hAppInst, 0);*/

	if (!m_hMainWnd)
	{
		MessageBox(0, L"CreateWindow Failed.", 0, 0);
		return E_FAIL;
	}

	ShowWindow(m_hMainWnd, SW_SHOW);
	UpdateWindow(m_hMainWnd);

	return S_OK;
}

/*===========================================================================
	창 크기 / 전체 화면

	렌더 해상도(백버퍼)는 늘 1920x1080 이다. 여기서 바꾸는 건 창 크기뿐이고,
	백버퍼를 창에 맞춰 늘리고 줄이는 건 DXGI 가 한다(FLIP_DISCARD + 스트레치).

	이렇게 나눈 이유:
	  - UI 위치, 뷰포트, 조준선이 전부 1920x1080 기준으로 짜여 있다.
	    백버퍼를 창 크기에 맞추면 그게 전부 어긋난다.
	  - 백버퍼를 바꾸려면 ResizeBuffers + RTV/깊이버퍼 재생성이 필요한데,
	    지금 WM_SIZE 는 값만 저장하고 아무것도 재생성하지 않는다.

	전체 화면은 테두리 없는 창(borderless)이다. SetFullscreenState 를 쓰는
	독점 전체화면은 해상도를 실제로 바꿔서 알트탭이 느리고, 모드 전환 때마다
	버퍼를 다시 만들어야 한다. 얻는 게 없다.
===========================================================================*/
void CMainApp::Calc_WindowedSize(int* pOutWidth, int* pOutHeight) const
{
	/* 작업 표시줄을 뺀 실제로 쓸 수 있는 영역 */
	RECT WorkArea = {};
	SystemParametersInfo(SPI_GETWORKAREA, 0, &WorkArea, 0);

	int iAvailW = WorkArea.right - WorkArea.left;
	int iAvailH = WorkArea.bottom - WorkArea.top;

	/* 창 테두리와 제목 표시줄이 먹는 만큼을 빼둔다(안 빼면 아슬아슬하게 넘친다) */
	RECT Frame = { 0, 0, 100, 100 };
	AdjustWindowRect(&Frame, WS_OVERLAPPEDWINDOW, false);

	iAvailW -= (Frame.right - Frame.left) - 100;
	iAvailH -= (Frame.bottom - Frame.top) - 100;

	/* 렌더 해상도보다 큰 창은 의미가 없다(늘려봐야 흐려지기만 한다) */
	if (iAvailW > m_ClientWidth)		iAvailW = m_ClientWidth;
	if (iAvailH > m_ClientHeight)	iAvailH = m_ClientHeight;

	/* 16:9 를 유지한 채 들어가는 최대 크기. 가로/세로 중 더 빡빡한 쪽에 맞춘다. */
	const double dScale = min(double(iAvailW) / m_ClientWidth,
							  double(iAvailH) / m_ClientHeight);

	*pOutWidth  = int(m_ClientWidth  * dScale);
	*pOutHeight = int(m_ClientHeight * dScale);

	/* 너무 작아지면 조작이 불가능하므로 하한을 둔다 */
	if (*pOutWidth  < 640) *pOutWidth  = 640;
	if (*pOutHeight < 360) *pOutHeight = 360;
}

void CMainApp::Apply_Fullscreen(bool isFullscreen)
{
	if (!m_hMainWnd || m_FullscreenState == isFullscreen)
		return;

	if (isFullscreen)
	{
		/* 돌아올 자리를 기억해둔다 */
		RECT WndRect = {};
		if (GetWindowRect(m_hMainWnd, &WndRect))
		{
			m_WindowedPosX = WndRect.left;
			m_WindowedPosY = WndRect.top;
		}

		/* 여러 모니터를 쓸 수 있으므로 '지금 창이 올라가 있는' 모니터를 쓴다 */
		HMONITOR hMonitor = MonitorFromWindow(m_hMainWnd, MONITOR_DEFAULTTONEAREST);

		MONITORINFO MonitorInfo = {};
		MonitorInfo.cbSize = sizeof(MonitorInfo);
		if (!GetMonitorInfo(hMonitor, &MonitorInfo))
			return;

		SetWindowLongPtr(m_hMainWnd, GWL_STYLE, WS_VISIBLE | WS_POPUP);

		const RECT& Mon = MonitorInfo.rcMonitor;
		SetWindowPos(m_hMainWnd, HWND_TOP,
			Mon.left, Mon.top,
			Mon.right - Mon.left, Mon.bottom - Mon.top,
			SWP_FRAMECHANGED | SWP_SHOWWINDOW);
	}
	else
	{
		SetWindowLongPtr(m_hMainWnd, GWL_STYLE, WS_VISIBLE | WS_OVERLAPPEDWINDOW);

		RECT R = { 0, 0, m_WindowedWidth, m_WindowedHeight };
		AdjustWindowRect(&R, WS_OVERLAPPEDWINDOW, false);

		SetWindowPos(m_hMainWnd, HWND_NOTOPMOST,
			m_WindowedPosX, m_WindowedPosY,
			R.right - R.left, R.bottom - R.top,
			SWP_FRAMECHANGED | SWP_SHOWWINDOW);
	}

	m_FullscreenState = isFullscreen;
}

void CMainApp::Toggle_Fullscreen()
{
	Apply_Fullscreen(!m_FullscreenState);
}



void CMainApp::Update(const CTimer* Timer)
{
	m_GameInstance->Update(m_Timer);

	/* 오브젝트 Tick 뒤, LateTick 앞: AI 가 넣은 위치를 탱크 LateTick 의 보간이 이번 프레임에 바로 쓴다 */
	if (!Network_Manager::GetInstance()->isConnected())
		COfflineMatch::Get_Instance()->Tick(m_Timer->DeltaTime());
}

void CMainApp::Late_Update(const CTimer* Timer)
{
	m_GameInstance->Late_Update(m_Timer);
}

void CMainApp::Draw()
{
	m_GameInstance->Draw();
}

void CMainApp::CalculateFrameStats()
{
	static int frameCnt = 0;
	static float timeElapsed = 0.0f;

	++frameCnt;

	// 1초 동안의 평균을 계산합니다.
	if ((m_Timer->TotalTime() - timeElapsed >= 1.0f))
	{
		float fps = (float)frameCnt; // fps = frameCnt / 1;
		float mspf = 1000.0f / fps;

		wstring fpsStr = to_wstring(fps);
		wstring mpsfStr = to_wstring(mspf);
		wstring ClientId = to_wstring(g_PlayerID);

		// 렌더 경로(L 키)와 점광원 개수(P 키 테스트 조명 + 발사/폭발)를 같이 띄워 측정할 때 바로 확인
		wstring windowText = m_MainWndCaption +
			L"    fps: " + fpsStr +
			L"   mfps: " + mpsfStr +
			L"   ClientID: " + ClientId +
			L"   |   " + m_GameInstance->Get_RenderPathName() +
			L"   point lights: " + to_wstring(m_GameInstance->Get_PointLightCount());

		SetWindowText(m_hMainWnd, windowText.c_str());

		// 다음 평균을 위해 초기화 합니다.
		frameCnt = 0;
		timeElapsed += 1.0f;
	}
}



void CMainApp::Free()
{
	/*  ★ 창을 닫아도 프로세스가 작업 관리자에 남던 원인이 여기 있었다.

		수신 스레드가 recv() 에 막힌 채 살아 있고 소켓도 열려 있었다.
		Network_Manager::Disconnect() 가 shutdown -> closesocket -> join 까지
		제대로 하도록 짜여 있는데, 아무도 부르지 않아서 한 번도 실행되지 않았다.
		그 상태로 프로세스를 끝내면 종료 처리 중에 스레드가 강제로 끊기면서
		락을 쥔 채 죽어, DLL 정리 단계에서 서로를 기다리며 멈춰 선다.

		FMOD 도 자기 스레드를 들고 있으므로 같이 정리한다.
		순서가 중요하다 - 네트워크와 소리를 먼저 끊고 엔진을 내린다.               */
	Network_Manager::GetInstance()->Disconnect();
	Network_Manager::DestroyInstance();

	FMOD_Manager::Get_Instance()->Destroy_Instance();

	/* 커서를 창에 가둬 놨을 수 있으니 반드시 풀어준다(안 풀면 종료 후에도 갇힌다). */
	ClipCursor(nullptr);
	while (ShowCursor(TRUE) < 0) {}

	m_GameInstance->Release_Engine();
	m_PhysicsEngine->Release_Instance();
	FMOD_Manager::Destroy_Instance();	// Shutdown + delete, after objects holding channels are freed

	Safe_Release(m_Timer);
	Safe_Release(m_Input_Dev);
	Safe_Release(m_GameInstance);
}

bool RunLobbyWindowLoop(HINSTANCE hInstance, int showCmd)
{
	HWND hWnd;
	MSG msg = { 0 };

	// 윈도우 클래스 등록
	WNDCLASS wc = {};
	wc.lpfnWndProc = LobbyWndProc;
	wc.hInstance = hInstance;
	wc.lpszClassName = L"LobbyWnd";
	RegisterClass(&wc);

	/*  예전엔 1024x880 을 그대로 창 크기로 줬다. 두 가지가 문제였다.
		 - AdjustWindowRect 를 안 해서 테두리와 제목 표시줄만큼 클라이언트가 작았다.
		 - 세로 768 노트북에서는 창이 화면을 넘어가 아래쪽 버튼이 안 보였다.
		이제 화면에 들어가는 크기로 만들고, 모자라면 비율을 유지한 채 줄인다.
		그리는 쪽(GameLobby::Render)이 StretchBlt 로 맞춰 늘린다.               */
	RECT WorkArea = {};
	SystemParametersInfo(SPI_GETWORKAREA, 0, &WorkArea, 0);

	RECT Frame = { 0, 0, 100, 100 };
	AdjustWindowRect(&Frame, WS_OVERLAPPEDWINDOW, false);

	const int iFrameW = (Frame.right - Frame.left) - 100;
	const int iFrameH = (Frame.bottom - Frame.top) - 100;

	const int iAvailW = (WorkArea.right - WorkArea.left) - iFrameW;
	const int iAvailH = (WorkArea.bottom - WorkArea.top) - iFrameH;

	double dScale = min(double(iAvailW) / LOBBY_WINCX, double(iAvailH) / LOBBY_WINCY);
	if (dScale > 1.0)
		dScale = 1.0;			/* 원본보다 키우지는 않는다 */

	RECT rc{ 0, 0, int(LOBBY_WINCX * dScale), int(LOBBY_WINCY * dScale) };
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, false);

	hWnd = CreateWindow(L"LobbyWnd", L"게임 로비", WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, 0, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, hInstance, nullptr);

	ShowWindow(hWnd, showCmd);
	UpdateWindow(hWnd);

	g_hWnd = hWnd;
	
	GameLobby Game_Lobby;

	Game_Lobby.Initialize(hWnd);

	constexpr double desiredFPS = 60.0;
	constexpr double desiredFrameTime = 1000.0 / desiredFPS; // 16.66 ms

	bool bStartGame = false;

	while (true)
	{
		auto frameStart = chrono::high_resolution_clock::now();
		if (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT)
				break;

			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
		else
		{
			Game_Lobby.Update();
			Game_Lobby.Late_Update();
			Game_Lobby.Render();
			if (Game_Lobby.GameStart())
			{
				DestroyWindow(hWnd);
				bStartGame = true;
				break;
			}
		}
		//auto frameEnd = chrono::high_resolution_clock::now();
		//auto elapsed = chrono::duration_cast<chrono::milliseconds>(frameEnd - frameStart).count();

		//if (elapsed < desiredFrameTime)
		//{
		//	Sleep(static_cast<DWORD>(desiredFrameTime - elapsed));
		//}
	}

	Game_Lobby.Release();
	return bStartGame;
}

LRESULT CALLBACK LobbyWndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
		/*  ★ 로비 창을 닫아도 프로세스가 안 죽던 원인이 여기였다.

			WM_DESTROY 에서 PostQuitMessage 가 주석 처리돼 있어서, 창을 닫으면
			창만 사라지고 WM_QUIT 은 나오지 않았다. 그러면 RunLobbyWindowLoop 의
			while(true) 가 이미 파괴된 창에 계속 그리면서 영원히 돌고,
			프로세스가 작업 관리자에 남는다.

			WM_DESTROY 가 아니라 WM_CLOSE 에서 끝내는 이유:
			게임을 시작할 때 우리가 직접 DestroyWindow(hWnd) 를 부르는데,
			WM_DESTROY 에서 종료를 걸면 그때도 WM_QUIT 이 큐에 남아
			이어서 도는 인게임 루프가 시작하자마자 빠져나온다.
			WM_CLOSE 는 사용자가 X 를 누르거나 Alt+F4 했을 때만 오므로 둘이 구분된다.
			(주석 처리해 둔 것도 아마 이 문제를 겪고 그런 것으로 보인다)          */
	case WM_CLOSE:
		DestroyWindow(hWnd);
		PostQuitMessage(0);
		return 0;

	case WM_DESTROY:
		break;
	}
	return DefWindowProc(hWnd, message, wParam, lParam);
}


void CMainApp::UpdateFMODListener()
{
    const bool isDrone = (Network_Manager::GetInstance()->MyControlTarget == CONTROL_DRONE);

    XMMATRIX worldMat;
    if (isDrone) {
        auto* cam = static_cast<CCamera_Drone*>(m_GameInstance->GetGameObject("Camera", 1));
        if (!cam) return;
        worldMat = cam->Get_WorldMatrix();
    } else {
        auto* cam = static_cast<CCamera_Free*>(m_GameInstance->GetGameObject("Camera", 0));
        if (!cam) return;
        worldMat = cam->Get_WorldMatrix();
    }

    // 2) 월드 행렬 → 오디오 포즈 (FMOD_VECTOR)
    FMOD_VECTOR pos{}, fwd{}, up{};
    ExtractFMODPoseFromWorld(worldMat, pos, fwd, up);

    // 3) 도플러용 속도 (카메라 전환 시 스파이크 방지)
    static FMOD_VECTOR prevPos{0,0,0};
    static bool hasPrev = false;
    static bool prevDrone = isDrone;
    FMOD_VECTOR vel{0,0,0};

    if (prevDrone != isDrone) {
        prevPos = pos;
        hasPrev = true;
        prevDrone = isDrone;
    }

    float dt = m_Timer->DeltaTime();
    if (hasPrev && dt > 0.f) {
        vel.x = (pos.x - prevPos.x) / dt;
        vel.y = (pos.y - prevPos.y) / dt;
        vel.z = (pos.z - prevPos.z) / dt;
    }
    prevPos = pos; hasPrev = true;

    // 4) FMOD 리스너 갱신 (오버로드 추가 필요)
    FMOD_Manager::Get_Instance()->SetListener(pos, vel, fwd, up);
}


void CMainApp::ExtractFMODPoseFromWorld(const XMMATRIX& world,
	FMOD_VECTOR& outPos,
	FMOD_VECTOR& outForward,
	FMOD_VECTOR& outUp)
{
	XMFLOAT4X4 m; XMStoreFloat4x4(&m, world);
	outPos = { m._41, m._42, m._43 };
	outForward = { m._31, m._32, m._33 }; // +Z forward 기준
	outUp = { m._21, m._22, m._23 };

	// 필요시 정규화:
	auto norm = [](FMOD_VECTOR& v) {
		float L = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
		if (L > 1e-6f) { v.x /= L; v.y /= L; v.z /= L; }
		};
	norm(outForward);
	norm(outUp);
}
