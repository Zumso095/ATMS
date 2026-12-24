#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Game/AsyncAction_IsGameModeReady.h"
#include "Game/LomGameModeManagerComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/Package.h"

namespace LomGameModeTests
{
	// These paths terminate before game feature activation and need no GameInstance or world context.
	struct FModeFixture
	{
		UWorld* World = nullptr;
		ULomGameModeManagerComponent* Manager = nullptr;
		int32 ReadyCount = 0;
		int32 OutcomeCount = 0;
		ELomGameModeLoadState Outcome = ELomGameModeLoadState::Idle;
		ELomGameModeLoadState StateDuringCallback = ELomGameModeLoadState::Idle;

		~FModeFixture()
		{
			if (World)
			{
				World->DestroyWorld(false);
			}
		}

		bool Create(FAutomationTestBase& Test)
		{
			World = UWorld::CreateWorld(EWorldType::Game, false);
			if (!Test.TestNotNull(TEXT("Isolated game world"), World))
			{
				return false;
			}
			AGameStateBase* Owner = World->SpawnActor<AGameStateBase>();
			if (!Test.TestNotNull(TEXT("Game state owner"), Owner) ||
				!Test.TestTrue(TEXT("Game state has authority"), Owner->HasAuthority()))
			{
				return false;
			}

			Manager = NewObject<ULomGameModeManagerComponent>(Owner);
			Manager->RegisterComponent();
			if (!Test.TestTrue(TEXT("Manager registered in the test world"),
				Manager->IsRegistered() && Manager->GetWorld() == World && Manager->GetOwner() == Owner))
			{
				return false;
			}

			Manager->OnGameModeDefinitionReady.AddLambda([this]() { ++ReadyCount; });
			Manager->OnLoadEnded.AddLambda([this](ELomGameModeLoadState Result)
			{
				++OutcomeCount;
				Outcome = Result;
				StateDuringCallback = Manager->GetLoadState();
			});
			return Test.TestTrue(TEXT("Fresh manager is idle"), Manager->GetLoadState() == ELomGameModeLoadState::Idle);
		}

		void CheckTerminalState(FAutomationTestBase& Test, ELomGameModeLoadState Expected)
		{
			Test.TestEqual(TEXT("One immediate outcome"), OutcomeCount, 1);
			Test.TestTrue(TEXT("Delegate reports the expected outcome"), Outcome == Expected);
			Test.TestTrue(TEXT("State committed before notification"), StateDuringCallback == Expected);
			Test.TestTrue(TEXT("Late observer sees the terminal state"), Manager->GetLoadState() == Expected);
			Test.TestFalse(TEXT("Mode never became ready"), Manager->IsGameModeDefReady);

			Manager->StartGameMode();
			Manager->GameModeLoadCompleted();
			Manager->EndGameMode();
			Manager->EndGameMode();
			Manager->StartGameMode();
			Test.TestTrue(TEXT("Restart, stale completion and shutdown preserve outcome"),
				Manager->GetLoadState() == Expected);
			Test.TestFalse(TEXT("Stale completion cannot set readiness"), Manager->IsGameModeDefReady);

			Manager->DestroyComponent();
			Test.TestEqual(TEXT("No duplicate outcome through destruction"), OutcomeCount, 1);
			Test.TestEqual(TEXT("No legacy ready notification"), ReadyCount, 0);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomGameModeMissingDefinitionTest,
	"Lom.GameMode.MissingDefinitionFailsOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomGameModeMissingDefinitionTest::RunTest(const FString& Parameters)
{
	LomGameModeTests::FModeFixture Fixture;
	if (!Fixture.Create(*this))
	{
		return false;
	}

	AddExpectedError(TEXT("Missing DefaultGameModeDefinition"), EAutomationExpectedErrorFlags::Contains, 1);
	Fixture.Manager->SetGameModeDefinition(nullptr);
	Fixture.CheckTerminalState(*this, ELomGameModeLoadState::Failed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomGameModeCancelBeforeStartTest,
	"Lom.GameMode.CancelBeforeStartOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomGameModeCancelBeforeStartTest::RunTest(const FString& Parameters)
{
	LomGameModeTests::FModeFixture Fixture;
	if (!Fixture.Create(*this))
	{
		return false;
	}

	Fixture.Manager->EndGameMode();
	Fixture.CheckTerminalState(*this, ELomGameModeLoadState::Cancelled);
	return true;
}

namespace LomGameModeTests
{
	enum class ECheckResult { Wait, Pass, Fail };

	static bool IsWorldReady(ENetMode Mode, bool bLoaded, int32 Players, int32 Possessed, int32 LocalReady)
	{
		return bLoaded && Players == 2 && Possessed == (Mode == NM_Client ? 1 : 2)
			&& LocalReady == (Mode == NM_DedicatedServer ? 0 : 1);
	}

	static ECheckResult EvaluateCheck(bool bTerminalFailure, bool bReady, double Now, double Deadline)
	{
		if (bTerminalFailure || Now >= Deadline) return ECheckResult::Fail;
		if (bReady) return ECheckResult::Pass;
		return ECheckResult::Wait;
	}

	struct FPIECheck
	{
		TArray<TWeakObjectPtr<UWorld>> Worlds;
		double Deadline = FPlatformTime::Seconds() + 15.0;
		bool bTravel = false;
		bool bWaiting = false;
	};

	static FTSTicker::FDelegateHandle PendingTicker;
	static FDelegateHandle TearDownHandle;
	static TWeakObjectPtr<UWorld> TravelRequestedFrom;

	static void ClearCheckHandles()
	{
		FWorldDelegates::OnWorldBeginTearDown.Remove(TearDownHandle);
		TearDownHandle.Reset();
		PendingTicker.Reset();
	}

	// Never follow a replacement PIE world. A new map needs its own explicit check.
	static bool PollPIE(FPIECheck& Check)
	{
		if (!GEngine || Check.Worlds.IsEmpty())
		{
			UE_LOG(LogTemp, Display, TEXT("MODE01 FAIL no PIE worlds"));
			return false;
		}
		UWorld* Server = nullptr;
		int32 Servers = 0;
		int32 Clients = 0;
		TSet<int32> ServerPlayers;
		TSet<int32> LocalPlayers;
		FString Map;
		FString Reasons;
		FString Details;
		bool bTerminalFailure = false;
		for (const TWeakObjectPtr<UWorld>& WeakWorld : Check.Worlds)
		{
			UWorld* World = WeakWorld.Get();
			if (!World || World->bIsTearingDown || !GEngine->GetWorldContextFromWorld(World))
			{
				UE_LOG(LogTemp, Display, TEXT("MODE01 FAIL PIE world changed or ended"));
				return false;
			}
			const FString CurrentMap = UGameplayStatics::GetCurrentLevelName(World, true);
			if (Map.IsEmpty()) Map = CurrentMap;
			if (Map != CurrentMap)
			{
				Reasons += TEXT(" maps differ");
				bTerminalFailure = true;
			}
			const bool bClient = World->GetNetMode() == NM_Client;
			if (bClient) ++Clients;
			else
			{
				Server = World;
				++Servers;
			}
			AGameStateBase* State = World->GetGameState();
			const auto* Manager = State ? State->FindComponentByClass<ULomGameModeManagerComponent>() : nullptr;
			const bool bLoaded = Manager && Manager->GetLoadState() == ELomGameModeLoadState::Ready
				&& Manager->IsGameModeDefReady;
			if (Manager && (Manager->GetLoadState() == ELomGameModeLoadState::Failed
				|| Manager->GetLoadState() == ELomGameModeLoadState::Cancelled))
			{
				bTerminalFailure = true;
				Reasons += TEXT(" mode failed or cancelled");
			}
			int32 Possessed = 0;
			int32 LocalReady = 0;
			for (auto It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				if (!IsValid(PC)) continue;
				if (PC->IsLocalController())
				{
					if (UAsyncAction_IsGameModeReady::IsLocalPlayerReady(PC, 2)) ++LocalReady;
					else Reasons += TEXT(" local player not ready");
				}
				if (!IsValid(PC->GetPawn()) || (bClient && !PC->IsLocalController())) continue;
				if (const APlayerState* Player = PC->GetPlayerState<APlayerState>())
				{
					++Possessed;
					if (!bClient) ServerPlayers.Add(Player->GetPlayerId());
					if (PC->IsLocalController()) LocalPlayers.Add(Player->GetPlayerId());
				}
			}
			const int32 Players = State ? State->PlayerArray.Num() : 0;
			if (!IsWorldReady(World->GetNetMode(), bLoaded, Players, Possessed, LocalReady))
			{
				Reasons += FString::Printf(TEXT(" incomplete world %s"), *World->GetMapName());
			}
			Details += FString::Printf(TEXT("MODE01 map=%s ready=%d players=%d possessed=%d localReady=%d\n"),
				*World->GetMapName(), bLoaded, Players, Possessed, LocalReady);
		}
		const bool bNetwork = Server && ((Server->GetNetMode() == NM_DedicatedServer && Clients == 2)
			|| (Server->GetNetMode() == NM_ListenServer && Clients == 1));
		if (!bNetwork || Servers != 1)
		{
			bTerminalFailure = true;
			Reasons += TEXT(" expected dedicated + two clients or listen + one client");
		}
		if (ServerPlayers.Num() != 2 || LocalPlayers.Num() != 2) Reasons += TEXT(" missing distinct player IDs");
		for (int32 Id : LocalPlayers)
		{
			if (!ServerPlayers.Contains(Id)) Reasons += TEXT(" player ID mismatch");
		}
		const ECheckResult Result = EvaluateCheck(bTerminalFailure, Reasons.IsEmpty(), FPlatformTime::Seconds(), Check.Deadline);
		if (Result == ECheckResult::Wait && Check.bWaiting) return true;
		UE_LOG(LogTemp, Display, TEXT("%s"), *Details);
		if (Result == ECheckResult::Wait)
		{
			Check.bWaiting = true;
			UE_LOG(LogTemp, Display, TEXT("MODE01 WAIT up to 15s:%s"), *Reasons);
			return true;
		}
		if (Result == ECheckResult::Fail)
		{
			UE_LOG(LogTemp, Display, TEXT("MODE01 servers=%d clients=%d FAIL %s:%s"), Servers, Clients,
				bTerminalFailure ? TEXT("invalid state") : TEXT("timeout"), *Reasons);
			return false;
		}
		UE_LOG(LogTemp, Display, TEXT("MODE01 servers=%d clients=%d PASS mode and both players ready"), Servers, Clients);
		// Explicit, fixed route for a dedicated in-process PIE test only.
		if (Check.bTravel && TravelRequestedFrom.Get() != Server
			&& Server && Server->GetNetMode() == NM_DedicatedServer
			&& Server->GetPackage()->GetName() == FString(TEXT("/Game/AllienTookMyStaff/Maps/"))
				+ Server->StreamingLevelsPrefix + TEXT("ExampleSceneUFO"))
		{
			const bool bStarted = Server->ServerTravel(
				TEXT("/Game/AllienTookMyStaff/content_1/levels/rancho_level/main/rancho_with_props_final"));
			if (bStarted) TravelRequestedFrom = Server;
			UE_LOG(LogTemp, Display, TEXT("MODE01 lobby travel requested=%d"), bStarted);
		}
		return false;
	}

	static void CheckPIE(const TArray<FString>& Args)
	{
		if (PendingTicker.IsValid())
		{
			UE_LOG(LogTemp, Display, TEXT("MODE01 WAIT existing check active, duplicate command ignored"));
			return;
		}
		const TSharedRef<FPIECheck> Check = MakeShared<FPIECheck>();
		Check->bTravel = Args.Num() == 1 && Args[0] == TEXT("travel");
		if (GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* World = Context.World();
				if (IsValid(World) && World->WorldType == EWorldType::PIE) Check->Worlds.Add(World);
			}
		}
		if (PollPIE(*Check))
		{
			TearDownHandle = FWorldDelegates::OnWorldBeginTearDown.AddLambda([Check](UWorld* Ending)
			{
				if (!Check->Worlds.Contains(TWeakObjectPtr<UWorld>(Ending))) return;
				FTSTicker::GetCoreTicker().RemoveTicker(PendingTicker);
				ClearCheckHandles();
				UE_LOG(LogTemp, Display, TEXT("MODE01 FAIL PIE world ended during player wait"));
			});
			PendingTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Check](float)
			{
				if (PollPIE(*Check)) return true;
				ClearCheckHandles();
				return false;
			}), 0.25f);
		}
	}

	static FAutoConsoleCommand CheckCommand(TEXT("Lom.GameMode.CheckPIE"),
		TEXT("Check readiness and possession across two-player PIE worlds. Optional: travel from dedicated lobby to ranch."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&CheckPIE));

	// Exercise the actual async factory, activation and ticker on the two local players.
	// The optional third wait is cancelled by stopping PIE after the timeout check passes.
	static void Readiness(const TArray<FString>& Args)
	{
		TArray<APlayerController*> Controllers;
		if (GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* World = Context.World();
				if (!IsValid(World) || World->WorldType != EWorldType::PIE || World->GetNetMode() == NM_DedicatedServer)
					continue;
				for (auto It = World->GetPlayerControllerIterator(); It; ++It)
				{
					APlayerController* PC = It->Get();
					if (UAsyncAction_IsGameModeReady::IsLocalPlayerReady(PC, 2)) Controllers.Add(PC);
				}
			}
		}
		if (Controllers.Num() != 2)
		{
			UE_LOG(LogTemp, Display, TEXT("MODE01 async FAIL run after two-player CheckPIE passes"));
			return;
		}

		struct FResults
		{
			int32 Ready = 0;
			int32 TimedOut = 0;
			bool bFailed = false;
		};
		const auto Results = MakeShared<FResults>();
		for (APlayerController* PC : Controllers)
		{
			const int32 ExpectedReady = Results->Ready + 1;
			auto* Immediate = UAsyncAction_IsGameModeReady::WaitForGameModeAndLocalPlayer(PC, 2, 5.f, PC);
			Immediate->OnCompletedForTests = [Results](ELomGameModeLoadState Outcome)
			{
				Results->bFailed |= Outcome != ELomGameModeLoadState::Ready;
				++Results->Ready;
			};
			Immediate->Activate();
			Results->bFailed |= Results->Ready != ExpectedReady;
			Immediate->Finish(); // stale completion must not notify a second time
			Results->bFailed |= Results->Ready != ExpectedReady;

			constexpr float Timeout = 0.25f;
			auto* Missing = UAsyncAction_IsGameModeReady::WaitForGameModeAndLocalPlayer(PC, MAX_int32, Timeout);
			Missing->OnCompletedForTests = [Results, Start = FPlatformTime::Seconds()](ELomGameModeLoadState Outcome)
			{
				Results->bFailed |= Outcome != ELomGameModeLoadState::Failed || FPlatformTime::Seconds() - Start < Timeout;
				++Results->TimedOut;
			};
			Missing->Activate();

			if (Args.Num() == 1 && Args[0] == TEXT("teardown"))
			{
				auto* Pending = UAsyncAction_IsGameModeReady::WaitForGameModeAndLocalPlayer(PC, MAX_int32, 60.f, PC);
				Pending->OnCompletedForTests = [Map = PC->GetWorld()->GetMapName()](ELomGameModeLoadState Outcome)
				{
					UE_LOG(LogTemp, Display, TEXT("MODE01 async teardown map=%s %s"), *Map,
						Outcome == ELomGameModeLoadState::Cancelled ? TEXT("PASS") : TEXT("FAIL"));
				};
				Pending->Activate();
			}
		}
		Results->bFailed |= Results->Ready != 2 || Results->TimedOut != 0;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Results, Deadline = FPlatformTime::Seconds() + 3.0](float)
			{
				const bool bExpired = FPlatformTime::Seconds() >= Deadline;
				if (!bExpired && Results->TimedOut < 2) return true;
				const bool bPass = !bExpired && !Results->bFailed && Results->Ready == 2 && Results->TimedOut == 2;
				UE_LOG(LogTemp, Display, TEXT("MODE01 async ready=%d timeout=%d %s"),
					Results->Ready, Results->TimedOut, bPass ? TEXT("PASS") : TEXT("FAIL"));
				return false;
			}), 0.1f);
	}

	static FAutoConsoleCommand ReadinessCommand(TEXT("Lom.GameMode.Readiness"),
		TEXT("After CheckPIE passes, test the real local player async action. Optional: teardown, then stop PIE."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Readiness));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomGameModeLatePlayersTest,
	"Lom.GameMode.LatePlayersBecomeReady",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomGameModeLatePlayersTest::RunTest(const FString& Parameters)
{
	using namespace LomGameModeTests;
	TestTrue(TEXT("Mode alone does not complete the check"),
		EvaluateCheck(false, IsWorldReady(NM_Client, true, 0, 0, 0), 0, 15) == ECheckResult::Wait);
	TestTrue(TEXT("Late replication completes the check"),
		EvaluateCheck(false, IsWorldReady(NM_Client, true, 2, 1, 1), 2, 15) == ECheckResult::Pass);
	TestTrue(TEXT("Listen host ready"), IsWorldReady(NM_ListenServer, true, 2, 2, 1));
	TestTrue(TEXT("Dedicated server has no local player"), IsWorldReady(NM_DedicatedServer, true, 2, 2, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomGameModePlayerFailureTest,
	"Lom.GameMode.PlayerReadinessFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomGameModePlayerFailureTest::RunTest(const FString& Parameters)
{
	using namespace LomGameModeTests;
	TestFalse(TEXT("Missing local controller"), UAsyncAction_IsGameModeReady::IsLocalPlayerReady(nullptr, 2));
	TestFalse(TEXT("Listen host must be locally ready"), IsWorldReady(NM_ListenServer, true, 2, 2, 0));
	TestFalse(TEXT("Client missing second player"), IsWorldReady(NM_Client, true, 1, 1, 1));
	TestFalse(TEXT("Client missing possession"), IsWorldReady(NM_Client, true, 2, 0, 1));
	TestTrue(TEXT("Deadline ends waiting"), EvaluateCheck(false, false, 15, 15) == ECheckResult::Fail);
	TestTrue(TEXT("Late readiness cannot trigger travel after timeout"), EvaluateCheck(false, true, 16, 15) == ECheckResult::Fail);
	TestTrue(TEXT("Terminal failure never waits"), EvaluateCheck(true, false, 1, 15) == ECheckResult::Fail);
	TestTrue(TEXT("Invalid topology vetoes readiness"), EvaluateCheck(true, true, 1, 15) == ECheckResult::Fail);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
