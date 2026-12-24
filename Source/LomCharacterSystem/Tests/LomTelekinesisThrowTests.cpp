#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Telekinesis/LomTK01Character.h"
#include "Telekinesis/LomTK01GameMode.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "Telekinesis/LomTelekinesisComponent.h"
#include "TimerManager.h"
#include "UObject/Package.h"

namespace LomTKThrowTests
{
	struct FSetup
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		ALomTelekinesisBody* Body = nullptr;
		APawn* Players[2] = {};

		~FSetup() { if (World) World->DestroyWorld(false); }

		bool Start(bool bHeavy)
		{
			if (!World) return false;
			const FTransform Spawn(FVector(300, 0, 100));
			Body = World->SpawnActorDeferred<ALomTelekinesisBody>(ALomTelekinesisBody::StaticClass(),
				Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!Body) return false;
			Body->ConfigureTrial(bHeavy, false);
			Body->FinishSpawning(Spawn);
			if (!Body->IsActorInitialized()) Body->PostInitializeComponents();
			for (int32 I = 0; I < (bHeavy ? 2 : 1); ++I)
			{
				Players[I] = World->SpawnActor<APawn>();
				auto* PC = World->SpawnActor<APlayerController>();
				if (!PC || !Players[I]) return false;
				PC->Possess(Players[I]);
				const FVector Point = Body->GetActorLocation() + FVector(0, bHeavy ? (I ? 95 : -95) : 0, 0);
				if (!Body->TryGrip(Players[I], 2, Point, Point)) return false;
			}
			return true;
		}

		void Vote(int32 I, FVector Direction = FVector::ForwardVector)
		{
			Body->RequestThrow(Players[I], 2, Direction);
		}

		void Step() { Body->Tick(1.f / 60.f); }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKThrowCube, "Lom.Telekinesis.Throw.Cube",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKThrowCube::RunTest(const FString& Parameters)
{
	LomTKThrowTests::FSetup S;
	if (!TestTrue(TEXT("Cube held"), S.Start(false))) return false;
	S.Body->RequestThrow(S.Players[0], 1, FVector::ForwardVector);
	S.Step();
	TestEqual(TEXT("Stale ID cannot throw"), S.Body->GetThrowCount(), 0);
	TestTrue(TEXT("Current grip survives"), S.Body->HasGrip(S.Players[0], 2));
	S.Vote(0);
	S.Vote(0);
	TestEqual(TEXT("One pending vote"), S.Body->GetPendingThrowCount(), 1);
	S.Step();
	S.Vote(0);
	S.Step();
	TestEqual(TEXT("No replay after release"), S.Body->GetThrowCount(), 1);
	TestEqual(TEXT("Cube released"), S.Body->GetGripCount(), 0);
	TestEqual(TEXT("Votes cleared"), S.Body->GetPendingThrowCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKThrowBeam, "Lom.Telekinesis.Throw.Beam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKThrowBeam::RunTest(const FString& Parameters)
{
	LomTKThrowTests::FSetup S;
	if (!TestTrue(TEXT("Beam held"), S.Start(true))) return false;
	S.Vote(0);
	S.Vote(1, -FVector::ForwardVector);
	TestEqual(TEXT("Both directions recorded"), S.Body->GetPendingThrowCount(), 2);
	S.Step();
	TestEqual(TEXT("Opposite directions cancel"), S.Body->GetThrowCount(), 0);
	TestEqual(TEXT("Both still holding"), S.Body->GetGripCount(), 2);
	TestEqual(TEXT("Ready to vote again"), S.Body->GetPendingThrowCount(), 0);
	S.Vote(0);
	S.Vote(0);
	S.Step();
	TestEqual(TEXT("Duplicates cannot meet quorum"), S.Body->GetPendingThrowCount(), 1);
	S.Vote(1);
	S.Vote(1);
	TestEqual(TEXT("Independent votes with equal IDs"), S.Body->GetPendingThrowCount(), 2);
	TestEqual(TEXT("Deferred to physics step"), S.Body->GetThrowCount(), 0);
	S.Step();
	S.Step();
	TestEqual(TEXT("One impulse"), S.Body->GetThrowCount(), 1);
	TestEqual(TEXT("No remaining grips"), S.Body->GetGripCount(), 0);
	TestEqual(TEXT("No remaining votes"), S.Body->GetPendingThrowCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKThrowCharge, "Lom.Telekinesis.Throw.ChargedVotes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKThrowCharge::RunTest(const FString& Parameters)
{
	LomTKThrowTests::FSetup S;
	if (!TestTrue(TEXT("Beam held"), S.Start(true))) return false;
	int32 Costs = 0;
	auto Vote = [&](int32 I, FVector Direction)
	{
		return S.Body->RequestThrow(S.Players[I], 2, Direction, I ? 5000. : 1000.,
			FSimpleDelegate::CreateLambda([&Costs]() { ++Costs; }));
	};
	TestTrue(TEXT("First ability vote"), Vote(0, FVector::ForwardVector));
	TestFalse(TEXT("Duplicate charge rejected"), Vote(0, FVector::ForwardVector));
	S.Step();
	TestEqual(TEXT("A lone vote is free"), Costs, 0);
	Vote(1, -FVector::ForwardVector);
	S.Step();
	TestEqual(TEXT("Opposite votes are free"), Costs, 0);
	Vote(0, FVector::ForwardVector);
	Vote(1, FVector::ForwardVector);
	S.Step();
	S.Step();
	TestEqual(TEXT("One impulse for the pair"), S.Body->GetThrowCount(), 1);
	TestEqual(TEXT("Only successful votes charged once"), Costs, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKThrowInterrupted, "Lom.Telekinesis.Throw.Interrupted",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKThrowInterrupted::RunTest(const FString& Parameters)
{
	for (bool bDisconnect : {false, true})
	{
		LomTKThrowTests::FSetup S;
		if (!TestTrue(TEXT("Beam held"), S.Start(true))) return false;
		S.Vote(0);
		S.Vote(1);
		TestEqual(TEXT("Quorum before interruption"), S.Body->GetPendingThrowCount(), 2);
		if (bDisconnect) S.Players[1]->GetController()->UnPossess();
		else S.Body->ReleaseGrip(S.Players[1], 2);
		S.Step();
		TestEqual(TEXT("Interrupted before impulse"), S.Body->GetThrowCount(), 0);
		TestEqual(TEXT("Lost quorum clears votes"), S.Body->GetPendingThrowCount(), 0);
		TestEqual(TEXT("One grip left"), S.Body->GetGripCount(), 1);
		TestTrue(TEXT("Partner still holding"), S.Body->HasGrip(S.Players[0], 2));
	}
	return true;
}

namespace LomTKTests
{
	bool CheckClientVisual(const ALomTelekinesisBody& Beam);
	bool TryClaimArena(const TSharedRef<FString>& Command);
}

namespace LomTKThrowTests
{
	static bool IsArena(UWorld* World)
	{
		return IsValid(World) && World->WorldType == EWorldType::PIE
			&& World->GetPackage()->GetName() == FString(TEXT("/Game/Prototypes/TK01/"))
				+ World->StreamingLevelsPrefix + TEXT("L_TK01");
	}

	static ALomTelekinesisBody* Beam(UWorld* World)
	{
		for (TActorIterator<ALomTelekinesisBody> It(World); It; ++It)
		{
			if (It->GetMinGrabbers() == 2) return *It;
		}
		return nullptr;
	}

	struct FThrowRun : TSharedFromThis<FThrowRun>
	{
		TSharedRef<FString> Command = MakeShared<FString>(TEXT("Lom.TK01.Throw"));
		TWeakObjectPtr<ALomTK01GameMode> Mode;
		TWeakObjectPtr<ALomTK01Character> Server[2];
		TArray<TWeakObjectPtr<ULomTelekinesisComponent>> Hands;
		TWeakObjectPtr<ALomTelekinesisBody> Target;
		enum class EStage { Aim, Confirm, Lift, Vote, Expire, Flight };
		EStage Stage = EStage::Aim;
		double Since = 0.;
		double LastNoVoteTime = 0.;
		double LaunchX = 0.;
		double PeakX = 0.;
		double ClientPeakX[2] = {};
		bool bStarted = false;

		static FVector Slot(int32 I) { return FVector(-360, I ? 95 : -95, 100); }

		void Finish(const TCHAR* Reason)
		{
			if (Reason)
			{
				UE_LOG(LogTemp, Warning, TEXT("TK01 throw stage=%d FAIL reason=%s"), int32(Stage), Reason);
				if (bStarted)
				{
					for (auto& Hand : Hands)
					{
						if (Hand.IsValid() && IsArena(Hand->GetWorld())) Hand->EndGrip();
					}
				}
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("TK01 throw confirmed=2 impulses=1 peakX=%.1f grips=0/0/0 PASS"), PeakX);
		}

		void Schedule()
		{
			FTimerHandle Timer;
			Mode->GetWorld()->GetTimerManager().SetTimer(Timer,
				FTimerDelegate::CreateWeakLambda(Mode.Get(), [Self = AsShared()] { Self->Advance(); }), 0.03f, false);
		}

		void Start()
		{
			UWorld* World = Mode->GetWorld();
			// Match owning clients by player ID before changing anything in the arena.
			int32 Count = 0;
			for (auto It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				auto* Player = PC ? Cast<ALomTK01Character>(PC->GetPawn()) : nullptr;
				if (!Player || !Player->GetPlayerState()) return Finish(TEXT("server pawn not ready"));
				++Count;
				for (int32 I = 0; I < 2; ++I)
				{
					auto* Local = CastChecked<ALomTK01Character>(Hands[I]->GetOwner());
					if (Local->GetPlayerState() && Local->GetPlayerState()->GetPlayerId() == Player->GetPlayerState()->GetPlayerId())
						Server[I] = Player;
				}
			}
			if (Count != 2 || !Server[0].IsValid() || !Server[1].IsValid() || Server[0] == Server[1])
				return Finish(TEXT("two matching server players required"));

			bStarted = true;
			for (int32 I = 0; I < 2; ++I)
			{
				Hands[I]->EndGrip();
				CastChecked<ALomTK01Character>(Hands[I]->GetOwner())->GetCharacterMovement()->StopMovementImmediately();
				Server[I]->GetCharacterMovement()->StopMovementImmediately();
				if (!Server[I]->TeleportTo(Slot(I), FRotator::ZeroRotator, false, true))
					return Finish(TEXT("server teleport failed"));
				Server[I]->ForceNetUpdate();
			}
			Mode->ResetTrial(false);
			Target = Beam(World);
			Since = World->GetTimeSeconds();
			Schedule();
		}

		void Advance()
		{
			UWorld* World = Mode->GetWorld();
			if (!IsArena(World) || !Target.IsValid()) return Finish(TEXT("arena or beam changed"));
			const double Now = World->GetTimeSeconds();
			const double Age = Now - Since;
			const FVector Center = Target->GetActorLocation();
			bool bReady = true;
			bool bConfirmed = Target->GetGripCount() == 2 && Target->GetLastForceCount() == 2;
			bool bLifted = Center.Z > 100.;
			bool bReleased = !Target->GetGripCount() && !Target->GetPendingThrowCount();
			for (int32 I = 0; I < 2; ++I)
			{
				auto* Local = Hands[I].IsValid() ? Cast<ALomTK01Character>(Hands[I]->GetOwner()) : nullptr;
				if (!Local || !IsArena(Local->GetWorld()) || !Local->IsLocallyControlled() || !Local->GetController()
					|| !Server[I].IsValid() || !Server[I]->GetController())
					return Finish(TEXT("lost player or controller"));
				auto* Copy = Beam(Local->GetWorld());
				if (Copy && Stage != EStage::Aim && !LomTKTests::CheckClientVisual(*Copy))
					return Finish(TEXT("client visual mesh or tick did not follow grip or throw"));
				if (Stage == EStage::Aim)
				{
					for (auto* Player : {Local, Server[I].Get()})
					{
						bReady &= FVector::Dist2D(Player->GetActorLocation(), Slot(I)) < 3.
							&& FMath::Abs(Player->GetActorLocation().Z - 100.) < 16. && Player->GetVelocity().Size() < 2.;
					}
				}
				if (Stage != EStage::Flight)
				{
					const bool bLow = Stage == EStage::Aim || Stage == EStage::Confirm;
					const FVector Goal(0, Slot(I).Y, bLow ? 15. : 205.);
					const FRotator Aim = (Goal - Local->GetPawnViewLocation()).Rotation();
					Local->GetController()->SetControlRotation(Aim);
					if (Stage == EStage::Aim)
					{
						FHitResult Hit;
						bReady &= Copy && Hands[I]->TraceBody(Hit) == Copy
							&& FVector::DotProduct(Server[I]->GetControlRotation().Vector(), Aim.Vector()) > 0.999;
					}
				}
				else if (Copy)
				{
					ClientPeakX[I] = FMath::Max(ClientPeakX[I], Copy->GetActorLocation().X);
				}
				bConfirmed &= Copy && Hands[I]->IsGripConfirmed() && Hands[I]->GetLocalBody() == Copy
					&& Copy->GetGripCount() == 2;
				bLifted &= Copy && Copy->GetActorLocation().Z > 100.;
				bReleased &= Copy && !Copy->GetGripCount() && !Copy->GetPendingThrowCount()
					&& !Hands[I]->IsGripConfirmed() && !Hands[I]->GetLocalBody() && !Hands[I]->IsComponentTickEnabled();
			}

			const auto Next = [this, Now](EStage NewStage) { Stage = NewStage; Since = Now; };
			if (Stage != EStage::Flight && Target->GetThrowCount()) return Finish(TEXT("premature impulse"));
			switch (Stage)
			{
			case EStage::Aim:
				if (Age > 6.) return Finish(TEXT("positions, aim or client traces did not settle"));
				if (!bReady || Age < 1.) break;
				for (auto& Hand : Hands)
					if (!Hand->BeginGrip()) return Finish(TEXT("client BeginGrip failed"));
				Next(EStage::Confirm);
				break;
			case EStage::Confirm:
				if (Age > 4.) return Finish(TEXT("missing confirmation or replicated grip"));
				if (bConfirmed) Next(EStage::Lift);
				break;
			case EStage::Lift:
				if (Age > 4.) return Finish(TEXT("beam did not lift in all worlds"));
				if (!bConfirmed || !bLifted || Age < 1.) break;
				LastNoVoteTime = Now;
				Hands[0]->RequestThrow();
				Next(EStage::Vote);
				break;
			case EStage::Vote:
				if (Age > 2.) return Finish(TEXT("first vote never observed"));
				if (!Target->GetPendingThrowCount()) LastNoVoteTime = Now;
				if (Target->GetPendingThrowCount() == 1) Next(EStage::Expire);
				break;
			case EStage::Expire:
				// The server accepted the vote between the last empty sample and the first positive one.
				if (!Target->GetPendingThrowCount() && Now - LastNoVoteTime < 0.2)
					return Finish(TEXT("single vote expired before the 200 ms window"));
				// Allow for timer sampling and the ordering of the server physics step.
				if (Age > 0.2 + 0.1 + World->GetDeltaSeconds() && Target->GetPendingThrowCount())
					return Finish(TEXT("single vote exceeded the 200 ms window"));
				if (Age > 2.) return Finish(TEXT("lost lift or grip after vote"));
				if (Target->GetPendingThrowCount() || !bConfirmed || !bLifted) break;
				LaunchX = PeakX = Center.X;
				for (auto& Hand : Hands) Hand->RequestThrow();
				Next(EStage::Flight);
				break;
			case EStage::Flight:
				PeakX = FMath::Max(PeakX, Center.X);
				if (Target->GetThrowCount() > 1) return Finish(TEXT("duplicate impulse"));
				// Jamb front is X=490. Allow the beam half-depth and a frame of rebound.
				if (PeakX > 510.) return Finish(TEXT("beam passed through obstacle"));
				if (Age < 1.5) break;
				if (Target->GetThrowCount() != 1) return Finish(TEXT("no server impulse"));
				if (PeakX < 420. || PeakX - LaunchX < 300.) return Finish(TEXT("insufficient forward travel"));
				if (ClientPeakX[0] < LaunchX + 150. || ClientPeakX[1] < LaunchX + 150.)
				{
					if (Age > 4.) return Finish(TEXT("forward motion missing on client"));
					break;
				}
				if (bReleased) return Finish(nullptr);
				if (Age > 4.) return Finish(TEXT("grip, vote or client hold remained"));
				break;
			}
			Schedule();
		}
	};

	static void RunThrow()
	{
		auto Run = MakeShared<FThrowRun>();
		if (!GEngine) return Run->Finish(TEXT("engine unavailable"));
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!IsArena(World)) continue;
			if (World->GetNetMode() == NM_DedicatedServer)
			{
				if (Run->Mode.IsValid()) return Run->Finish(TEXT("multiple dedicated servers"));
				Run->Mode = World->GetAuthGameMode<ALomTK01GameMode>();
			}
			else if (World->GetNetMode() == NM_Client)
			{
				auto* PC = World->GetFirstPlayerController();
				auto* Player = PC && PC->IsLocalController() ? Cast<ALomTK01Character>(PC->GetPawn()) : nullptr;
				auto* Hand = Player ? Player->FindComponentByClass<ULomTelekinesisComponent>() : nullptr;
				if (!Hand) return Run->Finish(TEXT("client pawn not ready"));
				Run->Hands.Add(Hand);
			}
		}
		if (!Run->Mode.IsValid() || Run->Hands.Num() != 2)
			return Run->Finish(TEXT("requires L_TK01 dedicated PIE server and two clients in one process"));
		if (!LomTKTests::TryClaimArena(Run->Command)) return;
		Run->Start();
	}

	static FAutoConsoleCommand ThrowCommand(TEXT("Lom.TK01.Throw"),
		TEXT("Reset L_TK01 and test a cooperative beam throw from two in-process PIE clients."),
		FConsoleCommandDelegate::CreateStatic(&RunThrow));
}

#endif
