#include "Telekinesis/LomTKCollision.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Telekinesis/LomTK01Character.h"
#include "Telekinesis/LomTK01GameMode.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "TimerManager.h"

namespace LomTKTests
{
	bool TryClaimArena(const TSharedRef<FString>& Command);
}

namespace LomTKDoorTests
{
	// Isolate server contact response from aim, transport and presentation.
	// The two runs differ only in initial orientation. No pose writes during travel.
	struct FDoorRun : TSharedFromThis<FDoorRun>
	{
		TSharedRef<FString> Command = MakeShared<FString>(TEXT("Lom.TK01.Door"));
		TWeakObjectPtr<ALomTK01GameMode> Mode;
		TWeakObjectPtr<ALomTK01Character> Players[2];
		FVector Original[2];
		TWeakObjectPtr<ALomTelekinesisBody> Beam;
		FVector Goals[2];
		bool bAlong = false;
		double StartTime = 0.;
		double PeakAcrossX = 0.;
		double RearX = 0.;
		double ContactSince = -1.;

		void Finish(const TCHAR* Failure)
		{
			if (Failure)
			{
				UE_LOG(LogTemp, Warning, TEXT("TK01 door FAIL along=%d acrossPeakX=%.1f rearX=%.1f reason=%s"),
					bAlong, PeakAcrossX, RearX, Failure);
			}
			else
			{
				UE_LOG(LogTemp, Display, TEXT("TK01 door PASS acrossPeakX=%.1f rearX=%.1f"), PeakAcrossX, RearX);
			}
			Mode->ResetTrial(false);
			for (int32 I = 0; I < 2; ++I)
			{
				if (Players[I].IsValid())
				{
					Players[I]->GetCharacterMovement()->StopMovementImmediately();
					Players[I]->SetActorLocation(Original[I], false, nullptr, ETeleportType::TeleportPhysics);
				}
			}
		}

		void Schedule()
		{
			Mode->GetWorld()->GetTimerManager().SetTimerForNextTick(
				FTimerDelegate::CreateWeakLambda(Mode.Get(), [Self = AsShared()] { Self->Step(); }));
		}

		void BeginPass()
		{
			Mode->ResetTrial(false);
			UWorld* World = Mode->GetWorld();
			Beam.Reset();
			for (TActorIterator<ALomTelekinesisBody> It(World); It; ++It)
			{
				if (IsValid(*It) && It->GetMinGrabbers() == 2)
				{
					Beam = *It;
					break;
				}
			}
			if (!Beam.IsValid() || !Beam->GetMesh()->IsSimulatingPhysics()) return Finish(TEXT("no physical beam"));

			const FVector FloorStart = Beam->GetActorLocation();
			const FVector Lift = FloorStart + FVector(0, 0, 100);
			if (!LomTKCollision::LimitTarget(Beam->GetMesh(), FloorStart, Lift).Equals(Lift, 0.1))
				return Finish(TEXT("lift blocked at spawn"));

			if (!bAlong)
			{
				const FVector OnFloor(300, 0, 15);
				Beam->SetActorLocationAndRotation(OnFloor, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
				const FVector Downward = OnFloor + FVector(400, 5, -80);
				const FVector Slide = LomTKCollision::LimitTarget(Beam->GetMesh(), OnFloor, Downward);
				if (FMath::Abs(Slide.X - 485.) > 3. || FMath::Abs(Slide.Y - 5.) > 0.1 || FMath::Abs(Slide.Z - 5.) > 1.)
				{
					UE_LOG(LogTemp, Warning, TEXT("TK01 door floor slide=%s"), *Slide.ToString());
					return Finish(TEXT("floor masked jamb or blocked slide"));
				}
			}

			const FVector Start(300, 0, 110);
			const FVector Travel(400, 0, 0);
			const FRotator Rotation(0, bAlong ? 90. : 0., 0);
			Beam->SetActorLocationAndRotation(Start, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
			// A transverse beam stops at centre X=475 (jamb face X=490, half width 15).
			// A lengthwise beam has 55 cm clearance on either side.
			const FVector Requested = Start + Travel + FVector(0, 5, 0);
			const FVector Limited = LomTKCollision::LimitTarget(Beam->GetMesh(), Start, Requested);
			if (bAlong ? !Limited.Equals(Requested, 0.1) :
				(FMath::Abs(Limited.X - 485.) > 3. || FMath::Abs(Limited.Y - 5.) > 0.1))
			{
				return Finish(TEXT("unexpected clearance or slide"));
			}
			for (int32 I = 0; I < 2; ++I)
			{
				const FVector Anchor = Start + Beam->GetActorRightVector() * (I ? 100. : -100.);
				Goals[I] = Anchor + Travel;
				if (!Beam->TryGrip(Players[I].Get(), I + 1, Anchor, Goals[I])) return Finish(TEXT("grip rejected"));
			}
			StartTime = World->GetTimeSeconds();
			Schedule();
		}

		void Step()
		{
			if (!Beam.IsValid() || Beam->GetGripCount() != 2) return Finish(TEXT("lost beam or quorum"));
			for (int32 I = 0; I < 2; ++I)
			{
				if (!Players[I].IsValid() || !Beam->UpdateGrip(Players[I].Get(), I + 1, Goals[I]))
					return Finish(TEXT("grip update rejected"));
			}
			const double Now = Mode->GetWorld()->GetTimeSeconds();
			const double X = Beam->GetActorLocation().X;
			if (!bAlong)
			{
				PeakAcrossX = FMath::Max(PeakAcrossX, X);
				if (X > 480.) return Finish(TEXT("transverse penetration"));
				if (X < 471.) ContactSince = -1.;
				else if (ContactSince < 0.) ContactSince = Now;
				else if (Now - ContactSince >= 0.5)
				{
					const FVector Anchor = Beam->GetGripLocation(0);
					const FVector Limited = LomTKCollision::LimitTarget(Beam->GetMesh(), Anchor, Anchor + FVector(100, 0, 0));
					if (Limited.X - Anchor.X > 15. || Limited.X - Anchor.X < 9.)
						return Finish(TEXT("unexpected spring travel at contact"));
					const FVector Retreat = Anchor - FVector(100, 0, 0);
					if (!LomTKCollision::LimitTarget(Beam->GetMesh(), Anchor, Retreat).Equals(Retreat, 0.1))
						return Finish(TEXT("retreat blocked"));
					bAlong = true;
					return BeginPass();
				}
			}
			else
			{
				// Require the entire physical bounding box beyond the far jamb face.
				FVector Origin, Extent;
				Beam->GetActorBounds(true, Origin, Extent);
				RearX = Origin.X - Extent.X;
				if (RearX > 515. && FMath::Abs(Beam->GetActorRightVector().X) > 0.98) return Finish(nullptr);
			}
			if (Now - StartTime > 4.) return Finish(TEXT("contact or crossing timeout"));
			Schedule();
		}
	};

	static void RunDoor()
	{
		if (!GEngine) return;
		const TSharedRef<FDoorRun> Run = MakeShared<FDoorRun>();
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!IsValid(World) || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_DedicatedServer
				|| UGameplayStatics::GetCurrentLevelName(World, true) != TEXT("L_TK01")) continue;
			Run->Mode = World->GetAuthGameMode<ALomTK01GameMode>();
			break;
		}
		int32 Count = 0;
		if (Run->Mode.IsValid())
		{
			for (auto It = Run->Mode->GetWorld()->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				auto* Player = PC ? Cast<ALomTK01Character>(PC->GetPawn()) : nullptr;
				if (!Player || Count >= 2)
				{
					Count = -1;
					break;
				}
				Run->Players[Count] = Player;
				Run->Original[Count++] = Player->GetActorLocation();
			}
		}
		if (Count != 2)
		{
			UE_LOG(LogTemp, Warning, TEXT("TK01 door FAIL requires dedicated L_TK01 PIE server and two ready players"));
			return;
		}
		if (!LomTKTests::TryClaimArena(Run->Command)) return;
		for (int32 I = 0; I < 2; ++I)
		{
			Run->Players[I]->GetCharacterMovement()->StopMovementImmediately();
			Run->Players[I]->SetActorLocation(FVector(350, I ? 260 : -260, 100), false, nullptr, ETeleportType::TeleportPhysics);
		}
		Run->BeginPass();
	}

	static FAutoConsoleCommand DoorCommand(TEXT("Lom.TK01.Door"),
		TEXT("Reset TK01 and pull the physical beam across and along the doorway."), FConsoleCommandDelegate::CreateStatic(&RunDoor));
}

#endif
