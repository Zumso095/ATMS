#include "Game/LomJellyRunComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "TimerManager.h"
#if WITH_EDITOR
#include "AbilitySystemGlobals.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Game/AsyncAction_IsGameModeReady.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#endif

// Exercise actual timer handles, ASC tag notifications and pawn spawning. Deliver captured
// callbacks explicitly so a stale invocation can be tested without advancing the global frame.
struct FLomJellyRunTestAccess
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ULomJellyRunComponent* Run = nullptr;
	FTimerHandle Leaving;
	const FGameplayTag Death = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Death"));

#if WITH_EDITOR
	static bool Started(const ULomJellyRunComponent* Guard)
	{
		return Guard && Guard->Decision == ULomJellyRunComponent::EDecision::Starting;
	}

	static bool Defeated(const ULomJellyRunComponent* Guard)
	{
		return Guard && Guard->Decision == ULomJellyRunComponent::EDecision::Defeated;
	}

	static FTimerHandle Pending(const ULomJellyRunComponent* Guard)
	{
		return Guard ? Guard->DefeatTimer : FTimerHandle();
	}
#endif

	~FLomJellyRunTestAccess()
	{
		if (World) World->DestroyWorld(false);
	}

	bool Create(FAutomationTestBase& Test)
	{
		if (!Test.TestNotNull(TEXT("Isolated test world"), World)) return false;
		AGameModeBase* Owner = World->SpawnActor<AGameModeBase>();
		if (!Test.TestNotNull(TEXT("Mode fixture"), Owner)) return false;
		Test.TestFalse(TEXT("A mode outside the world's authority slot cannot claim an evacuation"),
			ULomJellyRunLibrary::TryFinishEvacuation(Owner));
		Run = NewObject<ULomJellyRunComponent>(Owner);
		Run->RegisterComponent();
		Leaving = Timer();
		return Test.TestTrue(TEXT("Registered run guard"), Run->IsRegistered());
	}

	FTimerHandle Timer() const
	{
		FTimerHandle Handle;
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([] {}), 1.f, true);
		return Handle;
	}

	UAbilitySystemComponent* SpawnPlayer() const
	{
		APawn* Pawn = World->SpawnActor<APawn>();
		if (!Pawn) return nullptr;
		auto* ASC = NewObject<UAbilitySystemComponent>(Pawn);
		ASC->RegisterComponent();
		ASC->InitAbilityActorInfo(Pawn, Pawn);
		return ASC;
	}

	bool Evacuate()
	{
		return Run->CommitOutcome(ULomJellyRunComponent::EDecision::Evacuated, Leaving);
	}

	void Start(FAutomationTestBase& Test)
	{
		FTimerHandle Check = Timer(), Countdown = Timer();
		const FTimerHandle OldCheck = Check, OldCountdown = Countdown;
		Test.TestFalse(TEXT("Cancellation before expiry preserves the next start"), Run->CommitStart(false, Check, Countdown));
		Test.TestTrue(TEXT("Unready branch keeps the lobby check"), World->GetTimerManager().TimerExists(Check));
		Test.TestTrue(TEXT("Ready countdown commits once"), Run->CommitStart(true, Check, Countdown));
		Test.TestFalse(TEXT("Lobby check stopped"), World->GetTimerManager().TimerExists(OldCheck));
		Test.TestFalse(TEXT("Repeating countdown stopped"), World->GetTimerManager().TimerExists(OldCountdown));
		Test.TestFalse(TEXT("Delayed travel cannot duplicate stats or analytics"), Run->CommitStart(true, Check, Countdown));
		Test.TestFalse(TEXT("Old lobby cannot also commit a result"), Evacuate());
	}

	void Recovery(FAutomationTestBase& Test)
	{
		auto* First = SpawnPlayer();
		auto* Second = SpawnPlayer();
		if (!Test.TestNotNull(TEXT("First ASC"), First) || !Test.TestNotNull(TEXT("Second ASC"), Second)) return;
		First->AddLooseGameplayTag(Death);
		Run->Schedule(APawn::StaticClass());
		Test.TestFalse(TEXT("One living teammate prevents a wipe"), Run->DefeatTimer.IsValid());
		Second->AddLooseGameplayTag(Death);
		Run->Schedule(APawn::StaticClass());
		const uint32 Original = Run->Generation;
		const FTimerHandle OldTimer = Run->DefeatTimer;
		Test.TestTrue(TEXT("Defeat timer armed"), World->GetTimerManager().TimerExists(OldTimer));
		Run->Schedule(APawn::StaticClass());
		Test.TestTrue(TEXT("Duplicate death preserves the original deadline"), OldTimer == Run->DefeatTimer);
		First->RemoveLooseGameplayTag(Death);
		Test.TestFalse(TEXT("Revival cancels the timer immediately"), World->GetTimerManager().TimerExists(OldTimer));
		First->AddLooseGameplayTag(Death);
		Run->Schedule(APawn::StaticClass());
		Test.TestEqual(TEXT("Fresh death receives five seconds"), World->GetTimerManager().GetTimerRate(Run->DefeatTimer), 5.f);
		Test.TestFalse(TEXT("An old callback cannot bypass the fresh delay"), Run->CommitDefeat(Original, Leaving));

		const uint32 BeforeSpawn = Run->Generation;
		auto* Replacement = SpawnPlayer();
		if (!Test.TestNotNull(TEXT("Replacement ASC"), Replacement)) return;
		Test.TestFalse(TEXT("New pawn cancels the wipe without touching the old ASC"), Run->DefeatTimer.IsValid());
		Replacement->AddLooseGameplayTag(Death);
		Run->Schedule(APawn::StaticClass());
		Test.TestFalse(TEXT("Old roster cannot finish the new one"), Run->CommitDefeat(BeforeSpawn, Leaving));
		const uint32 Latest = Run->Generation;
		const FTimerHandle ExitTimer = Leaving;
		Test.TestTrue(TEXT("Uninterrupted wipe commits"), Run->CommitDefeat(Latest, Leaving));
		Test.TestFalse(TEXT("Wipe stops the competing exit"), World->GetTimerManager().TimerExists(ExitTimer));
		Test.TestFalse(TEXT("Reentrant defeat denied"), Run->CommitDefeat(Latest, Leaving));
		Test.TestFalse(TEXT("Reentrant evacuation denied"), Evacuate());
		Test.TestTrue(TEXT("All death observers removed"), Run->DeathListeners.IsEmpty() && !Run->SpawnListener.IsValid());
	}

	void Race(FAutomationTestBase& Test)
	{
		auto* Player = SpawnPlayer();
		if (!Test.TestNotNull(TEXT("Player ASC"), Player)) return;
		Player->AddLooseGameplayTag(Death);
		Run->Schedule(APawn::StaticClass());
		const uint32 Pending = Run->Generation;
		World->GetTimerManager().ClearTimer(Run->DefeatTimer);
		Run->DeferDefeat(Pending);
		const FTimerHandle Deferred = Run->DefeatTimer;
		Test.TestTrue(TEXT("Expiry defers confirmation to the next tick"), Deferred.IsValid());
		Test.TestTrue(TEXT("Evacuation wins the expiry frame"), Evacuate());
		Test.TestFalse(TEXT("Deferred confirmation cleared"), World->GetTimerManager().TimerExists(Deferred));
		Test.TestFalse(TEXT("No second evacuation"), Evacuate());
		Test.TestFalse(TEXT("No payment from the delayed defeat"), Run->CommitDefeat(Pending, Leaving));
		Run->Schedule(APawn::StaticClass());
		Test.TestFalse(TEXT("Damage after evacuation cannot schedule a wipe"), Run->DefeatTimer.IsValid());
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomJellyRunStartTest, "Lom.Jelly.Run.Countdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomJellyRunStartTest::RunTest(const FString& Parameters)
{
	FLomJellyRunTestAccess Fixture;
	if (!Fixture.Create(*this)) return false;
	Fixture.Start(*this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomJellyRunRecoveryTest, "Lom.Jelly.Run.Recovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomJellyRunRecoveryTest::RunTest(const FString& Parameters)
{
	FLomJellyRunTestAccess Fixture;
	if (!Fixture.Create(*this)) return false;
	Fixture.Recovery(*this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomJellyRunRaceTest, "Lom.Jelly.Run.EvacuationRace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomJellyRunRaceTest::RunTest(const FString& Parameters)
{
	FLomJellyRunTestAccess Fixture;
	if (!Fixture.Create(*this)) return false;
	Fixture.Race(*this);
	return true;
}

#if WITH_EDITOR
namespace LomJellyRunPIE
{
	using FAccess = FLomJellyRunTestAccess;

	static FTimerHandle ReadTimer(AGameModeBase* Mode, FName Name)
	{
		const auto* Field = FindFProperty<FStructProperty>(Mode->GetClass(), Name);
		return Field && Field->Struct == FTimerHandle::StaticStruct()
			? *Field->ContainerPtrToValuePtr<FTimerHandle>(Mode) : FTimerHandle();
	}

	static FBoolProperty* ReadyFlag(APlayerState* Player)
	{
		return FindFProperty<FBoolProperty>(Player->GetClass(), TEXT("bIsReadyToStart"));
	}

	struct FTrial
	{
		TWeakObjectPtr<AGameModeBase> Mode;
		TWeakObjectPtr<APlayerState> Players[2];
		TWeakObjectPtr<UAbilitySystemComponent> Abilities[2];
		bool SavedReady[2] = {}, Tagged[2] = {};
		bool bDefeat = false, bModified = false;
		int32 Stage = 0;
		double Since = 0., Deadline = 0.;
		FTimerHandle First, Second, Check;
		const FGameplayTag Death = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Death"));

		void Ready(int32 I, bool bValue)
		{
			APlayerState* PS = Players[I].Get();
			if (!PS || !ReadyFlag(PS)) return;
			ReadyFlag(PS)->SetPropertyValue_InContainer(PS, bValue);
			PS->ForceNetUpdate();
		}

		void Tag(int32 I, bool bValue)
		{
			if (Tagged[I] == bValue || !Abilities[I].IsValid()) return;
			Tagged[I] = bValue;
			if (bValue) Abilities[I]->AddLooseGameplayTag(Death);
			else Abilities[I]->RemoveLooseGameplayTag(Death);
		}

		bool Finish(const TCHAR* Error)
		{
			if (bModified && Mode.IsValid() && Mode->GetWorld() && !Mode->GetWorld()->bIsTearingDown)
			{
				for (int32 I = 0; I < 2; ++I)
				{
					if (bDefeat) Tag(I, false);
					else if (Error && !FAccess::Started(Mode->FindComponentByClass<ULomJellyRunComponent>()))
						Ready(I, SavedReady[I]);
				}
			}
			if (Error)
			{
				UE_LOG(LogTemp, Warning, TEXT("RUN PIE FAIL defeat=%d stage=%d reason=%s"), bDefeat, Stage, Error);
			}
			else
			{
				UE_LOG(LogTemp, Display, TEXT("RUN PIE PASS %s"), bDefeat
					? TEXT("defeat cancelled=1 freshDelay=1 outcome=team_defeat")
					: TEXT("trial cancelled=1 restarted=1 timersStopped=1 travel=1"));
			}
			return false;
		}

		bool Begin()
		{
			if (!GEngine) return false;
			const FString Map = bDefeat ? TEXT("/Game/AllienTookMyStaff/content_1/levels/rancho_level/main/")
				: TEXT("/Game/AllienTookMyStaff/Maps/");
			int32 Clients = 0;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* World = Context.World();
				if (!World || World->WorldType != EWorldType::PIE) continue;
				if (!World->HasBegunPlay() || World->bIsTearingDown || World->IsInSeamlessTravel() || !World->NextURL.IsEmpty()
					|| World->GetPackage()->GetName() != Map + World->StreamingLevelsPrefix
						+ (bDefeat ? TEXT("rancho_with_props_final") : TEXT("ExampleSceneUFO"))) return false;
				if (World->GetNetMode() == NM_Client)
				{
					if (!UAsyncAction_IsGameModeReady::IsLocalPlayerReady(World->GetFirstPlayerController(), 2)) return false;
					++Clients;
				}
				else if (World->GetNetMode() == NM_DedicatedServer && !Mode.IsValid())
				{
					Mode = World->GetAuthGameMode();
					if (!Mode.IsValid() || Mode->GetClass()->GetPathName() != TEXT("/Game/Jelly/Game/B_JellyGameMode.B_JellyGameMode_C"))
						return false;
				}
				else return false;
			}
			if (Clients != 2 || !Mode.IsValid()) return false;
			UWorld* World = Mode->GetWorld();
			auto* State = World->GetGameState();
			if (!State || State->PlayerArray.Num() != 2) return false;
			for (int32 I = 0; I < 2; ++I)
			{
				APlayerState* PS = State->PlayerArray[I];
				if (!IsValid(PS) || !ReadyFlag(PS) || !IsValid(PS->GetPawn())) return false;
				Players[I] = PS;
				SavedReady[I] = ReadyFlag(PS)->GetPropertyValue_InContainer(PS);
				Abilities[I] = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(PS->GetPawn(), true);
				if (!Abilities[I].IsValid() || Abilities[I]->HasMatchingGameplayTag(Death)) return false;
			}
			auto* Guard = Mode->FindComponentByClass<ULomJellyRunComponent>();
			if (FAccess::Started(Guard) || FAccess::Defeated(Guard) || FAccess::Pending(Guard).IsValid()) return false;
			Since = World->GetTimeSeconds();
			Deadline = FPlatformTime::Seconds() + 40.;
			if (bDefeat)
			{
				UFunction* DeathCheck = Mode->FindFunction(TEXT("DeathCheck"));
				if (!DeathCheck || DeathCheck->NumParms || !Mode->FindFunction(TEXT("ConfirmTeamDefeat"))) return false;
				bModified = true;
				Tag(0, true);
				Tag(1, true);
				Mode->ProcessEvent(DeathCheck, nullptr);
			}
			else
			{
				Check = ReadTimer(Mode.Get(), TEXT("CheckTimer"));
				if (!World->GetTimerManager().IsTimerActive(Check) ||
					World->GetTimerManager().IsTimerActive(ReadTimer(Mode.Get(), TEXT("StartMissionTimer")))) return false;
				bModified = true;
				Ready(0, true);
				Ready(1, true);
			}
			UE_LOG(LogTemp, Display, TEXT("RUN PIE started defeat=%d"), bDefeat);
			return true;
		}

		bool Tick()
		{
			if (FPlatformTime::Seconds() > Deadline) return Finish(TEXT("timeout"));
			if (!Mode.IsValid()) return Finish(TEXT("mode lost before travel"));
			UWorld* World = Mode->GetWorld();
			if (!World || World->bIsTearingDown) return Finish(TEXT("unexpected teardown"));
			auto* Guard = Mode->FindComponentByClass<ULomJellyRunComponent>();
			auto& Timers = World->GetTimerManager();
			const double Now = World->GetTimeSeconds();
			if (bDefeat)
			{
				const FTimerHandle Pending = FAccess::Pending(Guard);
				if (Stage == 0)
				{
					if (!Timers.IsTimerActive(Pending)) return Finish(TEXT("DeathCheck did not arm defeat"));
					if (Now - Since < 1.) return true;
					First = Pending;
					Tag(1, false);
					if (Timers.TimerExists(First)) return Finish(TEXT("revival retained timer"));
					Stage = 1;
				}
				else if (Stage == 1)
				{
					if (FAccess::Defeated(Guard) || Pending.IsValid()) return Finish(TEXT("stale defeat"));
					if (Now - Since < 5.5) return true;
					Tag(1, true);
					UFunction* DeathCheck = Mode->FindFunction(TEXT("DeathCheck"));
					if (!DeathCheck || DeathCheck->NumParms) return Finish(TEXT("DeathCheck changed"));
					Mode->ProcessEvent(DeathCheck, nullptr);
					Second = FAccess::Pending(Guard);
					if (First == Second || !Timers.IsTimerActive(Second)) return Finish(TEXT("fresh defeat missing"));
					Since = Now;
					Stage = 2;
					UE_LOG(LogTemp, Display, TEXT("RUN PIE defeat cancellation verified, second wipe armed"));
				}
				else if (FAccess::Defeated(Guard))
				{
					UE_LOG(LogTemp, Display, TEXT("RUN PIE second defeat elapsed=%.3f"), Now - Since);
					return Finish(Now - Since >= 4.99 && !Pending.IsValid() ? nullptr : TEXT("early or pending defeat"));
				}
				return true;
			}

			const FTimerHandle Countdown = ReadTimer(Mode.Get(), TEXT("StartMissionTimer"));
			if (World->IsInSeamlessTravel() || !World->NextURL.IsEmpty())
				return Finish(Stage == 3 ? nullptr : TEXT("unexpected travel"));
			if (Stage < 3 && FAccess::Started(Guard))
			{
				if (Stage != 2 || !Second.IsValid() || Timers.TimerExists(Check) || Timers.TimerExists(First) || Timers.TimerExists(Second)
					|| Timers.TimerExists(Countdown) || Timers.TimerExists(ReadTimer(Mode.Get(), TEXT("CheckTimer"))))
					return Finish(TEXT("premature commit or surviving timer"));
				Stage = 3;
				UE_LOG(LogTemp, Display, TEXT("RUN PIE countdown committed, waiting for ServerTravel"));
			}
			else if (Stage == 0 && Timers.IsTimerActive(Countdown))
			{
				const auto* Count = FindFProperty<FNumericProperty>(Mode->GetClass(), TEXT("TimerCounting"));
				if (!Count || !Count->IsFloatingPoint()) return Finish(TEXT("missing TimerCounting"));
				const double Seconds = Count->GetFloatingPointPropertyValue(Count->ContainerPtrToValuePtr<void>(Mode.Get()));
				UE_LOG(LogTemp, Display, TEXT("RUN PIE countdown=%.2f cancelling readiness"), Seconds);
				Deadline += FMath::Max(0., Seconds);
				First = Countdown;
				Ready(1, false);
				Stage = 1;
			}
			else if (Stage == 1 && !Timers.TimerExists(First) && !Timers.IsTimerActive(Countdown))
			{
				UE_LOG(LogTemp, Display, TEXT("RUN PIE countdown cancellation verified, ready again"));
				Ready(1, true);
				Stage = 2;
			}
			else if (Stage == 2 && Timers.IsTimerActive(Countdown))
			{
				if (First == Countdown) return Finish(TEXT("reused old countdown"));
				Second = Countdown;
			}
			return true;
		}
	};

	static void Begin(bool bDefeat)
	{
		static TWeakPtr<FTrial> Active;
		if (Active.IsValid()) return;
		const auto Trial = MakeShared<FTrial>();
		Trial->bDefeat = bDefeat;
		if (!Trial->Begin())
		{
			Trial->Finish(TEXT("requires idle dedicated two-client PIE on the expected map with both players ready for input"));
			return;
		}
		Active = Trial;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Trial](float) { return Trial->Tick(); }), 0.05f);
	}

	static FAutoConsoleCommand TrialCommand(TEXT("Lom.JellyRun.Trial"),
		TEXT("Two-client dedicated PIE lobby only. Cancel readiness and restart through normal ServerTravel."),
		FConsoleCommandDelegate::CreateLambda([] { Begin(false); }));
	static FAutoConsoleCommand DefeatCommand(TEXT("Lom.JellyRun.Defeat"),
		TEXT("Two-client dedicated PIE ranch only. Cancel a simulated wipe and let the next one finish."),
		FConsoleCommandDelegate::CreateLambda([] { Begin(true); }));

	// Trigger the actual BP departure timer. Leave the timer, damage and results to the game.
	static void Evacuate()
	{
		if (!GEngine) return;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_ListenServer
				|| World->IsInSeamlessTravel() || World->bIsTearingDown || !World->HasBegunPlay()
				|| !World->GetPackage()->GetName().EndsWith(TEXT("_rancho_with_props_final"))) continue;
			auto* Mode = World->GetAuthGameMode();
			if (!IsValid(Mode) || Mode->GetClass()->GetPathName() != TEXT("/Game/Jelly/Game/B_JellyGameMode.B_JellyGameMode_C")
				|| Mode->GetNumPlayers() != 2 || World->GetTimerManager().IsTimerActive(ReadTimer(Mode, TEXT("Leaving")))) continue;
			UFunction* Leave = Mode->FindFunction(TEXT("LeaveGame"));
			auto* Flag = Leave ? FindFProperty<FBoolProperty>(Leave, TEXT("StartStop")) : nullptr;
			if (!Flag || Leave->NumParms != 1) continue;
			FStructOnScope Args(Leave);
			Flag->SetPropertyValue_InContainer(Args.GetStructMemory(), true);
			Mode->ProcessEvent(Leave, Args.GetStructMemory());
			UE_LOG(LogTemp, Display, TEXT("RUN PIE evacuation armed seconds=%.2f"),
				World->GetTimerManager().GetTimerRemaining(ReadTimer(Mode, TEXT("Leaving"))));
			return;
		}
		UE_LOG(LogTemp, Warning, TEXT("RUN PIE evacuation requires an idle two-player listen ranch"));
	}

	static FAutoConsoleCommand EvacuateCommand(TEXT("Lom.JellyRun.Evacuate"),
		TEXT("Two-player listen PIE ranch only. Start the actual LeaveGame countdown."),
		FConsoleCommandDelegate::CreateStatic(&Evacuate));
}
#endif

#endif
