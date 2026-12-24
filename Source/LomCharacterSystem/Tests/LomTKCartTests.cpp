#include "Telekinesis/LomTKCart.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Telekinesis/LomTelekinesisBody.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCartLimits, "Lom.Telekinesis.Cart.LoadAndExit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCartLimits::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Resting cube"), ALomTKCart::InTray(FVector(0, 0, 25)));
	TestFalse(TEXT("Past end rail"), ALomTKCart::InTray(FVector(-83, 0, 25)));
	TestFalse(TEXT("Past side rail"), ALomTKCart::InTray(FVector(0, 63, 25)));
	TestFalse(TEXT("Lifted clear"), ALomTKCart::InTray(FVector(0, 0, 51)));
	TestFalse(TEXT("Below deck"), ALomTKCart::InTray(FVector(0, 0, -1)));
	TestEqual(TEXT("Empty"), ALomTKCart::SpeedLimit(0), 200.f);
	TestEqual(TEXT("One TK01 cube"), ALomTKCart::SpeedLimit(15), 100.f);
	TestTrue(TEXT("Heavier load slows drive"), ALomTKCart::SpeedLimit(80) < ALomTKCart::SpeedLimit(15));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCartGrips, "Lom.Telekinesis.Cart.GrippedLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCartGrips::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Cart = World->SpawnActor<ALomTKCart>();
	if (!TestNotNull(TEXT("Cart"), Cart)) return false;
	Cart->Brake();
	auto AddLoad = [World](double X)
	{
		const FTransform Spawn(FVector(X, 0, 25));
		auto* Body = World->SpawnActorDeferred<ALomTelekinesisBody>(ALomTelekinesisBody::StaticClass(),
			Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Body)
		{
			Body->ConfigureTrial(false, false);
			Body->FinishSpawning(Spawn);
			if (!Body->IsActorInitialized()) Body->PostInitializeComponents();
		}
		return Body;
	};
	auto* Heavy = AddLoad(-35.);
	auto* Light = AddLoad(35.);
	if (!TestNotNull(TEXT("Heavy cargo"), Heavy) || !TestNotNull(TEXT("Light cargo"), Light)) return false;
	Heavy->GetMesh()->SetMassOverrideInKg(NAME_None, 80.f);
	Heavy->RefreshCarryRequirements();
	auto CheckLoad = [&](const TCHAR* Context, float Expected)
	{
		Cart->Tick(1.f / 60.f);
		TestTrue(Context, FMath::IsNearlyEqual(Cart->GetLoadKg(), Expected, .1f));
	};
	CheckLoad(TEXT("Both loads counted"), 95.f);
	for (int32 I = 0; I < 2; ++I)
	{
		auto* Pawn = World->SpawnActor<APawn>();
		auto* PC = World->SpawnActor<APlayerController>();
		if (!Pawn || !PC) { AddError(TEXT("Could not spawn participant")); return false; }
		PC->Possess(Pawn);
		const FVector Anchor = Heavy->GetActorLocation();
		if (!TestTrue(TEXT("Grip accepted"), Heavy->TryGrip(Pawn, 1, Anchor, Anchor))) return false;
		CheckLoad(I ? TEXT("Full quorum still in tray") : TEXT("One grip cannot lighten load"), 95.f);
	}
	Heavy->SetActorLocation(FVector(-35, 0, 120), false, nullptr, ETeleportType::TeleportPhysics);
	CheckLoad(TEXT("Lifted load no longer counted"), 15.f);
	return true;
}
#endif

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "TimerManager.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace LomTKTests
{
	bool TryClaimArena(const TSharedRef<FString>& Command);
}
#endif

namespace LomTKCartTests
{
	enum class EStage : uint8 { Load, Carry, Exit, Return };

	// Inspect only in-process PIE replicas. A packaged server cannot inspect a remote process.
	struct FClient
	{
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<ALomTKCart> Platform;
		TWeakObjectPtr<ALomTelekinesisBody> Cube;
		bool bSawTransit = false;

		bool Matches(const FVector& CartPosition, const FVector& CargoPosition, double Tolerance)
		{
			if (!World.IsValid() || World->bIsTearingDown) return false;
			if (!Platform.IsValid())
			{
				for (TActorIterator<ALomTKCart> It(World.Get()); It; ++It) { Platform = *It; break; }
			}
			if (!Cube.IsValid())
			{
				for (TActorIterator<ALomTelekinesisBody> It(World.Get()); It; ++It)
				{
					if (!It->IsExternalPickup() && It->GetMinGrabbers() == 1
						&& FVector::Dist(It->GetActorLocation(), CargoPosition) <= Tolerance)
					{
						Cube = *It;
						break;
					}
				}
			}
			return Platform.IsValid() && Cube.IsValid() && Platform->IsReplicatingMovement()
				&& Cube->IsReplicatingMovement() && Cube->GetMesh()->IsSimulatingPhysics()
				&& !Cube->GetAttachParentActor() && !Cube->GetOwner()
				&& FVector::Dist(Platform->GetActorLocation(), CartPosition) <= Tolerance
				&& FVector::Dist(Cube->GetActorLocation(), CargoPosition) <= Tolerance;
		}
	};

	struct FTrial : TSharedFromThis<FTrial>
	{
		TSharedRef<FString> Command = MakeShared<FString>(TEXT("Lom.TK01.CartTrial"));
		TWeakObjectPtr<ALomTKCart> Cart;
		TArray<FClient> Clients;
		EStage Stage = EStage::Load;
		double StartTime = 0.;
		double ExitTime = 0.;
		float LoadedPeak = 0.f;
		float EmptyPeak = 0.f;
		FVector Landing = FVector::ZeroVector;

		void Finish(const TCHAR* Failure)
		{
			if (Failure)
			{
				UE_LOG(LogTemp, Warning, TEXT("TK01 CartTrial FAIL stage=%d reason=%s"), int32(Stage), Failure);
			}
			else
			{
				UE_LOG(LogTemp, Display, TEXT("TK01 CartTrial PASS distance=480 loadedPeak=%.1f emptyPeak=%.1f exitY=%.1f clients=%d"),
					LoadedPeak, EmptyPeak, Landing.Y, Clients.Num());
			}
			if (Cart.IsValid()) Cart->Destroy();
		}

		void Sample()
		{
			ALomTKCart* Platform = Cart.Get();
			auto* Body = Platform ? Platform->GetCargo() : nullptr;
			if (!Body || !Body->GetMesh()->IsSimulatingPhysics() || Body->GetAttachParentActor()
				|| Body->GetOwner() || Body->GetGripCount() || !FMath::IsNearlyEqual(Body->GetMesh()->GetMass(), 15.f, .1f))
			{
				return Finish(TEXT("missing, held, attached or modified cargo"));
			}
			UWorld* World = Platform->GetWorld();
			const double Now = World->GetTimeSeconds();
			if (Now - StartTime > 22.) return Finish(TEXT("server or client convergence timeout"));
			const FVector Position = Body->GetActorLocation();
			const FVector Deck = Platform->GetActorLocation();
			bool bClientsReady = true;
			for (FClient& Client : Clients)
			{
				if (!Client.World.IsValid() || Client.World->bIsTearingDown) return Finish(TEXT("client left arena"));
				const bool bTransit = Stage == EStage::Carry && Deck.X > -160. && Deck.X < 120.;
				const bool bMatch = Client.Matches(Deck, Position, bTransit ? 35. : 20.);
				if (bTransit && bMatch) Client.bSawTransit = true;
				bClientsReady &= bMatch;
			}
			const FVector Local = Platform->GetActorTransform().InverseTransformPosition(Position);
			const float Speed = FMath::Abs(Platform->GetDriveSpeed());
			const bool bLoaded = ALomTKCart::InTray(Local) && FMath::IsNearlyEqual(Platform->GetLoadKg(), 15.f, .1f);
			const bool bResting = Body->GetVelocity().Size() < 8.;
			switch (Stage)
			{
			case EStage::Load:
				if (bLoaded && bResting && bClientsReady && Now - StartTime > .6)
				{
					Stage = EStage::Carry;
					Platform->Drive(true);
				}
				break;
			case EStage::Carry:
				LoadedPeak = FMath::Max(LoadedPeak, Speed);
				if (!bLoaded || Speed > 100.1f) return Finish(TEXT("lost cargo or exceeded loaded limit"));
				if (Deck.X >= ALomTKCart::EndX - .5 && Speed < .1f && bResting && bClientsReady)
				{
					for (const FClient& Client : Clients)
					{
						if (!Client.bSawTransit) return Finish(TEXT("client missed loaded transit"));
					}
					if (LoadedPeak < 90.f || !Platform->Unload()) return Finish(TEXT("unload rejected"));
					ExitTime = Now;
					Stage = EStage::Exit;
				}
				break;
			case EStage::Exit:
				if (Now - ExitTime > 1. && Local.Y > 100. && Position.Z < 45. && Position.Z > 20.
					&& bResting && Platform->GetLoadKg() == 0.f && bClientsReady)
				{
					Landing = Position;
					Platform->Drive(false);
					Stage = EStage::Return;
				}
				break;
			case EStage::Return:
				EmptyPeak = FMath::Max(EmptyPeak, Speed);
				if (Platform->GetLoadKg() != 0.f || FVector::Dist(Landing, Position) > 20.)
				{
					return Finish(TEXT("cargo moved after exiting"));
				}
				if (Deck.X <= ALomTKCart::StartX + .5 && Speed < .1f && bClientsReady)
				{
					return Finish(EmptyPeak > LoadedPeak + 30.f ? nullptr : TEXT("loaded limit persisted"));
				}
				break;
			}
			FTimerHandle Timer;
			World->GetTimerManager().SetTimer(Timer,
				FTimerDelegate::CreateWeakLambda(World, [Self = AsShared()] { Self->Sample(); }), .04f, false);
		}
	};

	static void Run()
	{
		UWorld* World = ALomTKCart::FindArena();
		auto Trial = MakeShared<FTrial>();
#if WITH_DEV_AUTOMATION_TESTS
		if (!LomTKTests::TryClaimArena(Trial->Command)) return;
#endif
		if (World && World->WorldType == EWorldType::PIE && World->GetNetMode() != NM_Standalone)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* Other = Context.World();
				if (!IsValid(Other) || Other->WorldType != EWorldType::PIE || Other->GetNetMode() != NM_Client
					|| Other->GetPackage()->GetName() != FString(TEXT("/Game/Prototypes/TK01/"))
						+ Other->StreamingLevelsPrefix + TEXT("L_TK01")) continue;
				Trial->Clients.AddDefaulted_GetRef().World = Other;
			}
			const int32 Expected = World->GetNumPlayerControllers() - (World->GetNetMode() == NM_ListenServer ? 1 : 0);
			if (Trial->Clients.Num() != Expected || Expected < 1)
				return Trial->Finish(TEXT("requires all PIE players ready in one process"));
		}
		auto* Platform = ALomTKCart::SpawnLoaded(World);
		if (!Platform)
		{
			UE_LOG(LogTemp, Warning, TEXT("TK01 CartTrial FAIL requires one authoritative L_TK01, clear lane and no manual cart"));
			return;
		}
		Trial->Cart = Platform;
		Trial->StartTime = World->GetTimeSeconds();
		Trial->Sample();
	}

	static FAutoConsoleCommand TrialCommand(TEXT("Lom.TK01.CartTrial"),
		TEXT("Run the authoritative TK01 load, carry, unload and empty return trial."),
		FConsoleCommandDelegate::CreateStatic(&Run));
}
#endif
