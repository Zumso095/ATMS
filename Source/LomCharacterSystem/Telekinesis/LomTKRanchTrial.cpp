#include "CoreMinimal.h"

#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/ActorChannel.h"
#include "Engine/Engine.h"
#include "Engine/NetConnection.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/AsyncAction_IsGameModeReady.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Telekinesis/LomGameplayAbility_Telekinesis.h"
#include "Telekinesis/LomJellyTKPilot.h"
#include "Telekinesis/LomTKMotionProbe.h"
#include "Telekinesis/LomTKPickupAdapter.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "Widgets/SWindow.h"

// Opt-in two-process test only. No extra RPCs, test grants or map assets. A fresh world pickup
// and its instigator identify the next driver. Only that driver's local clock is sampled.
namespace LomTKRanchTrial
{
	using LomTKMotion::EPhase;
	static constexpr TCHAR Ranch[] = TEXT("/Game/AllienTookMyStaff/content_1/levels/rancho_level/main/rancho_with_props_final");

	struct FItem
	{
		const TCHAR* Label;
		const TCHAR* Mesh;
		float Kg;
	};
	static constexpr FItem Items[] = {
		{TEXT("cardboard"), TEXT("SM_cardboard_box_01"), 5.f},
		{TEXT("wooden"), TEXT("SM_wooden_box_01"), 20.f}
	};

	static bool Floor(UWorld* World, const FVector& Start, double& Z, AActor* Ignore)
	{
		FHitResult Hit;
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(TK10Ground), false, Ignore);
		if (!World->LineTraceSingleByChannel(Hit, Start, Start - FVector(0., 0., 4000.), ECC_PhysicsBody, Query)
			|| Hit.bStartPenetrating || Hit.ImpactNormal.Z < 0.99 || !Hit.GetComponent()
			|| Hit.GetComponent()->IsSimulatingPhysics() || Cast<APawn>(Hit.GetActor())) return false;
		Z = Hit.ImpactPoint.Z;
		return true;
	}

	static bool FindPlacement(APawn* Pawn, const FBox& Box, FTransform& Spawn)
	{
		const FVector Start = Pawn->GetActorLocation();
		const FVector Size = Box.GetExtent();
		UWorld* World = Pawn->GetWorld();
		FCollisionQueryParams Query(SCENE_QUERY_STAT(TK10Clearance), false, Pawn);
		// A spawn point can be inside the ship. Look for level ground in the loaded ranch.
		// Move only the test player before the grip. The held body always follows real input.
		for (int32 Radius : {0, 800, 1600, 3000, 5000, 7500})
		for (int32 Turn = 0; Turn < 24; ++Turn)
		{
			const FQuat Rotation = FRotator(0, Turn * 15., 0).Quaternion();
			const FVector Forward = Rotation.GetForwardVector();
			FVector Stand = Start + Forward * Radius + FVector(0, 0, Radius ? 240. : 0.);
			if (!Floor(World, Stand, Stand.Z, Pawn)) continue;
			Stand.Z += Pawn->GetSimpleCollisionHalfHeight() + 3.;
			if (World->OverlapBlockingTestByProfile(Stand, FQuat::Identity, TEXT("Pawn"),
				FCollisionShape::MakeCapsule(Pawn->GetSimpleCollisionRadius(), Pawn->GetSimpleCollisionHalfHeight()), Query)) continue;
			const FVector Eye = Stand + Pawn->GetPawnViewLocation() - Start;
			FVector Base = Eye + Forward * 245.;
			if (!Floor(World, Base, Base.Z, Pawn) || FMath::Abs(Eye.Z - Base.Z) > 215.) continue;
			const FVector Center = Base + FVector(0, 0, Size.Z + 4.);
			if (World->LineTraceTestByChannel(Eye, Center, ECC_Visibility, Query)) continue;
			const FVector Room(Size.X + 45., Size.Y + 80., FMath::Max(105., (Eye.Z - Base.Z + Size.Z + 65.) * 0.5));
			if (World->OverlapBlockingTestByProfile(Base + FVector(0, 0, Room.Z + 5.), Rotation,
				TEXT("PhysicsActor"), FCollisionShape::MakeBox(Room), Query)) continue;
			bool bFlat = true;
			for (int32 X : {-1, 1})
			for (int32 Y : {-1, 1})
			{
				double Height = 0.;
				const FVector Sample = Base + Rotation.RotateVector(FVector(X * Size.X, Y * Size.Y, 65.));
				if (!Floor(World, Sample, Height, Pawn) || FMath::Abs(Height - Base.Z) > 2.) bFlat = false;
			}
			if (!bFlat || (Radius && !Pawn->TeleportTo(Stand, Pawn->GetActorRotation()))) continue;
			Spawn = FTransform(Rotation, Center - Rotation.RotateVector(Box.GetCenter()));
			return true;
		}
		UE_LOG(LogTemp, Warning, TEXT("TK10 Ranch no placement from=%s extent=%s"), *Start.ToString(), *Size.ToString());
		return false;
	}

	enum class EStage : uint8 { Waiting, Aiming, Pressed, Lift, Step, Rest, Sweep, Lower, Contact, Releasing };

	struct FRun
	{
		double Started = FPlatformTime::Seconds();
		double StageStart = Started;
		double ReadySince = 0.;
		double FirstGrip = 0.;
		double Passed = 0.;
		int32 Completed = 0;
		int32 ForegroundFrames = 0;
		int32 RemoteFrames = 0;
		bool bDown = false;
		bool bRemoteHeld = false;
		bool bRegrip = false;
		bool bInitialGravity = false;
		bool bServer = false;
		EStage Stage = EStage::Waiting;
		TWeakObjectPtr<APlayerController> LocalPC;
		TWeakObjectPtr<AActor> Fixture;
		TWeakObjectPtr<ALomTKJellyPickupBody> Binding;
		FGameplayAbilitySpecHandle Grant;
		FVector LocalPoint = FVector::ZeroVector;
		FVector Axis = FVector::RightVector;
		FVector GroundAim = FVector::ZeroVector;
		double Yaw = 0.;
		double InitialDistance = 0.;
		double InitialHeight = 0.;
		LomTKMotion::FProbe Probe;

		const TCHAR* Variant() const
		{
			if (FParse::Param(FCommandLine::Get(), TEXT("JellyTK09Baseline"))) return TEXT("TK09");
			return FParse::Param(FCommandLine::Get(), TEXT("JellyTK10Baseline")) ? TEXT("TK10") : TEXT("TK11");
		}
		const TCHAR* Role() const { return bServer ? TEXT("host") : TEXT("client"); }
		const FItem& Item() const { return Items[Completed % UE_ARRAY_COUNT(Items)]; }
		void Next(EStage Value, double Now) { Stage = Value; StageStart = Now; }

		bool Mouse(bool bPress)
		{
			auto* PC = LocalPC.Get();
			auto* Viewport = PC ? PC->GetWorld()->GetGameViewport() : nullptr;
			if (!Viewport || !Viewport->Viewport) return false;
			FInputKeyEventArgs Event(Viewport->Viewport, IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(),
				EKeys::LeftMouseButton, bPress ? IE_Pressed : IE_Released, bPress ? 1.f : 0.f, false, FPlatformTime::Cycles64());
			PC->InputKey(Event);
			bDown = bPress;
			return true;
		}

		bool Fail(const TCHAR* Reason)
		{
			UE_LOG(LogTemp, Error, TEXT("TK10 Ranch FAIL variant=%s role=%s index=%d stage=%d reason=%s"),
				Variant(), Role(), Completed, int32(Stage), Reason);
			if (bDown) Mouse(false);
			FPlatformMisc::RequestExit(false);
			return false;
		}

		bool Spawn(UWorld* World, APawn* Pawn)
		{
			// Select the definition from an actual bound ranch item. This also verifies it is eligible.
			for (TActorIterator<ALomTKJellyPickupBody> It(World); It; ++It)
			{
				AActor* Original = It->GetExternalPickup();
				auto* Mesh = It->GetMesh();
				if (!It->IsWorldPickup() || !It->IsAvailableForGrip() || !IsValid(Original) || !IsValid(Mesh)
					|| !Mesh->GetStaticMesh() || Mesh->GetStaticMesh()->GetFName() != FName(Item().Mesh)
					|| !FMath::IsNearlyEqual(Mesh->GetMass(), Item().Kg, 0.05f)) continue;
				const auto* Field = FindFProperty<FClassProperty>(Original->GetClass(), TEXT("InventoryItemDef"));
				UObject* Definition = Field ? Field->GetObjectPropertyValue_InContainer(Original) : nullptr;
				if (!IsValid(Definition)) continue;
				FTransform Pose;
				if (!FindPlacement(Pawn, Mesh->GetStaticMesh()->GetBoundingBox(), Pose))
					return Fail(TEXT("no clear test area near player"));
				AActor* Actor = World->SpawnActorDeferred<AActor>(Original->GetClass(), Pose, nullptr, Pawn,
					ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
				if (!IsValid(Actor)) return Fail(TEXT("fixture spawn"));
				Field->SetObjectPropertyValue_InContainer(Actor, Definition);
				Actor->FinishSpawning(Pose);
				if (!IsValid(Actor) || Actor->GetOwner() || Actor->GetInstigator() != Pawn) return Fail(TEXT("fixture ownership"));
				Fixture = Actor;
				UE_LOG(LogTemp, Display, TEXT("TK10 Ranch spawn index=%d id=%s pawn=%s location=%s"), Completed,
					*Definition->GetName(), *Pawn->GetName(), *Pose.GetLocation().ToString());
				return true;
			}
			return Fail(TEXT("missing eligible item on ranch"));
		}

		bool FinishItem(double Now)
		{
			if (bServer && Fixture.IsValid()) Fixture->Destroy();
			Fixture.Reset();
			Binding.Reset();
			bRemoteHeld = false;
			bRegrip = false;
			FirstGrip = 0.;
			++Completed;
			Next(EStage::Waiting, Now);
			if (Completed == (bServer ? 4 : 2))
			{
				UE_LOG(LogTemp, Display, TEXT("TK10 Ranch PASS variant=%s role=%s localItems=2"), Variant(), Role());
				Passed = Now;
			}
			return true;
		}

		bool Drive(APlayerController* PC, ULomJellyTKPilot* Pilot, double Now)
		{
			auto* Body = Binding.Get();
			auto* Mesh = Body ? Body->GetMesh() : nullptr;
			if (!Body || !IsValid(Mesh) || !Fixture.IsValid() || Fixture->GetOwner() ||
				Body->GetExternalPickup() != Fixture.Get() || !Pilot->UsesWorldTargets()) return Fail(TEXT("binding lost"));
			const double Age = Now - StageStart;
			FVector Eye;
			FRotator View;
			PC->GetPlayerViewPoint(Eye, View);
			const FVector Aim = Eye + View.Vector() * Pilot->GetHoldDistance();
			const FVector Center = Mesh->Bounds.Origin;
			auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(PC->GetPawn(), true);
			if (!ASC) return Fail(TEXT("no ability component"));
			const bool bHolding = Pilot->IsGripConfirmed() && Pilot->GetLocalBody() == Body
				&& Pilot->IsPilotAbilityActive() && Body->GetGripCount() == 1;

			if (Stage == EStage::Aiming)
			{
				// Hit off-centre on the near face, not the mesh pivot. Control rotation
				// alone drives input, never the held transform or server target.
				const FVector Right = FVector::CrossProduct(FVector::UpVector, Center - Eye).GetSafeNormal();
				GroundAim = Center + Right * FMath::Min(10., Mesh->Bounds.BoxExtent.GetMin() * 0.35);
				PC->SetControlRotation((GroundAim - Eye).Rotation());
				if (Age < (bRegrip ? 2. : 1.)) return true;
				FHitResult Hit;
				if (Pilot->TraceBody(Hit) != Body)
					return Age < 6. || Fail(TEXT("camera trace missed fixture"));
				auto* Spec = ULomGameplayAbility_Telekinesis::FindUniqueGrant(ASC);
				if (!Spec || !Pilot->OwnsGrant(Spec->Handle) || Spec->IsActive() || Spec->InputPressed)
					return Fail(TEXT("unexpected TK ability grant"));
				if (bRegrip && (Spec->Handle != Grant || Body->GetGripCount() || Body->IsShowingVisualMesh()
					|| Mesh->IsGravityEnabled() != bInitialGravity))
					return Fail(TEXT("stale state before regrip"));
				Grant = Spec->Handle;
				InitialHeight = Center.Z;
				bInitialGravity = Mesh->IsGravityEnabled();
				InitialDistance = Hit.Distance;
				GroundAim = Hit.ImpactPoint;
				Yaw = (GroundAim - Eye).Rotation().Yaw;
				Axis = FRotator(0, Yaw, 0).Quaternion().GetRightVector();
				if (!Mouse(true)) return Fail(TEXT("press failed"));
				Next(EStage::Pressed, Now);
				return true;
			}
			if (Stage == EStage::Pressed)
			{
				if (!bHolding) return Age < 3. || Fail(TEXT("LMB failed to establish grip"));
				LocalPoint = Mesh->GetComponentTransform().InverseTransformPosition(Body->GetGripLocation(0));
				UE_LOG(LogTemp, Display, TEXT("TK10 Ranch %s variant=%s role=%s item=%s kg=%.2f distance=%.1f local=%s ")
					TEXT("readyMs=%.1f foreground=%d offscreen=%d"),
					bRegrip ? TEXT("regrip") : TEXT("grip"), Variant(), Role(), Item().Label, Mesh->GetMass(),
					InitialDistance, *LocalPoint.ToString(), Age * 1000., FPlatformApplicationMisc::IsThisApplicationForeground(),
					FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")));
				Pilot->AdjustDistance(245.f - Pilot->GetHoldDistance());
				PC->SetControlRotation(FRotator(10., Yaw - 10., 0.));
				Next(EStage::Lift, Now);
				return true;
			}
			if (Stage == EStage::Releasing)
			{
				const auto* Spec = ASC->FindAbilitySpecFromHandle(Grant);
				if (Pilot->IsGripConfirmed() || Pilot->IsPilotAbilityActive() || Pilot->GetLocalBody() || Body->GetGripCount()
					|| Body->IsShowingVisualMesh() || !Spec || !Pilot->OwnsGrant(Grant) || Spec->InputPressed || Spec->IsActive())
					return Age < 4. || Fail(TEXT("release did not restore idle state"));
				if (Age < 0.35) return true;
				if (Mesh->IsGravityEnabled() != bInitialGravity) return Fail(TEXT("gravity not restored"));
				if (!bRegrip)
				{
					// Retain this exact actor and binding across the idle period.
					// A fresh spawn can deliver the first anchors much sooner.
					bRegrip = true;
					Next(EStage::Aiming, Now);
					return true;
				}
				return FinishItem(Now);
			}
			if (!bHolding) return Fail(TEXT("grip lost during measurement"));
			const double LiftSeconds = bRegrip ? 1.25 : 2.;
			if ((Stage != EStage::Lift || Age >= LiftSeconds) && Body->IsShowingVisualMesh() == bServer)
				return Fail(TEXT("unexpected visual mesh state"));
			auto Sample = [&]()
			{
				if (FPlatformApplicationMisc::IsThisApplicationForeground()) ++ForegroundFrames;
				Probe.Sample(Now, Mesh->GetComponentTransform(), Body->GetVisualTransform(), Aim);
			};
			auto Start = [&](EStage Value, EPhase Phase)
			{
				Next(Value, Now);
				ForegroundFrames = 0;
				Probe.Begin(Phase, Now, LocalPoint, Axis);
				Sample();
			};
			const FName Label(Item().Label);
			switch (Stage)
			{
			case EStage::Lift:
				if (Age < LiftSeconds) break;
				if (Center.Z - InitialHeight < 35.) return Fail(TEXT("insufficient lift"));
				if (Mesh->IsGravityEnabled() != (bInitialGravity && (bServer || !Body->UsesTK10())))
					return Fail(TEXT("incorrect gravity during lift"));
				if (bRegrip)
				{
					if (!Mouse(false)) return Fail(TEXT("second release failed"));
					Next(EStage::Releasing, Now);
					break;
				}
				Start(EStage::Step, EPhase::Step);
				PC->SetControlRotation(FRotator(10., Yaw + 10., 0.));
				break;
			case EStage::Step:
				Sample();
				if (Age < 1.75) break;
				if (!Probe.Report(Variant(), Role(), Label, ForegroundFrames)) return Fail(TEXT("invalid step"));
				Start(EStage::Rest, EPhase::Rest);
				break;
			case EStage::Rest:
				Sample();
				if (Age < 2.) break;
				if (!Probe.Report(Variant(), Role(), Label, ForegroundFrames)) return Fail(TEXT("invalid rest"));
				Start(EStage::Sweep, EPhase::Sweep);
				break;
			case EStage::Sweep:
				Sample();
				PC->SetControlRotation(FRotator(10., Yaw + 10. * FMath::Cos(Age * PI), 0.));
				if (Age < 4.) break;
				if (!Probe.Report(Variant(), Role(), Label, ForegroundFrames)) return Fail(TEXT("invalid sweep"));
				Pilot->AdjustDistance(static_cast<float>((GroundAim - FVector(0., 0., 6.) - Eye).Size()) - Pilot->GetHoldDistance());
				PC->SetControlRotation((GroundAim - FVector(0., 0., 6.) - Eye).Rotation());
				Next(EStage::Lower, Now);
				break;
			case EStage::Lower:
				if (Age >= 1.8)
				{
					double FloorZ = 0.;
					if (!Floor(PC->GetWorld(), Center, FloorZ, Fixture.Get())) return Fail(TEXT("no ground below lowered item"));
					UE_LOG(LogTemp, Display, TEXT("TK10 Ranch lowered item=%s centerDeltaZ=%.2f boundsGapCm=%.2f"),
						Item().Label, Center.Z - InitialHeight, Center.Z - Mesh->Bounds.BoxExtent.Z - FloorZ);
					Start(EStage::Contact, EPhase::Rest);
				}
				break;
			case EStage::Contact:
				Sample();
				if (Age < 2.) break;
				if (!Probe.Report(Variant(), Role(), FName(*FString::Printf(TEXT("%s_floor"), Item().Label)), ForegroundFrames))
					return Fail(TEXT("invalid floor rest"));
				if (!Mouse(false)) return Fail(TEXT("release failed"));
				Next(EStage::Releasing, Now);
				break;
			default: return Fail(TEXT("invalid phase"));
			}
			return true;
		}

		bool Tick(float)
		{
			const double Now = FPlatformTime::Seconds();
			if (Passed)
			{
				if (Now - Passed < (bServer ? 4.0 : 1.)) return true;
				FPlatformMisc::RequestExit(false);
				return false;
			}
			if (Now - Started > 140. || (Stage != EStage::Waiting && Now - StageStart > 24.)) return Fail(TEXT("timeout"));
			if (!GEngine) return true;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* World = Context.World();
				if (!World || World->WorldType != EWorldType::Game || !World->HasBegunPlay()
					|| World->GetPackage()->GetName() != Ranch || World->bIsTearingDown) continue;
				bServer = World->GetNetMode() == NM_ListenServer;
				if (!bServer && World->GetNetMode() != NM_Client) continue;
				auto* PC = World->GetFirstPlayerController();
				if (!UAsyncAction_IsGameModeReady::IsLocalPlayerReady(PC, 2)) continue;
				APawn* Pawn = PC->GetPawn();
				if (!IsValid(Pawn)) continue;
				auto* Pilot = Pawn->FindComponentByClass<ULomJellyTKPilot>();
				if (!Pilot || !Pilot->UsesWorldTargets() || !Pilot->HasPilotAbility()) continue;
				if (!ReadySince)
				{
					ReadySince = Now;
					// Ask once for focus in the opt-in windowed trial. The OS may
					// decline, so every result still records actual foreground frames.
					if (!bServer && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && World->GetGameViewport())
					{
						if (TSharedPtr<SWindow> Window = World->GetGameViewport()->GetWindow()) Window->BringToFront(true);
					}
				}
				if (Now - ReadySince < 6.) return true;
				LocalPC = PC;
				const bool bRemote = bServer && Completed >= 2;
				if (Stage == EStage::Waiting && bServer && !Fixture.IsValid())
				{
					if (Now - StageStart < 0.6) return true;
					APawn* Active = bRemote ? nullptr : Pawn;
					if (bRemote)
					{
						for (auto It = World->GetPlayerControllerIterator(); It; ++It)
						{
							APlayerController* Other = It->Get();
							if (Other && !Other->IsLocalController() && Other->GetNetConnection()) Active = Other->GetPawn();
						}
					}
					if (!IsValid(Active)) return true;
					if (!Spawn(World, Active)) return false;
				}
				if (Stage == EStage::Waiting)
				{
					// Client watches only for its own fixture, not a pre-existing pickup.
					if (!bServer && Now - StageStart < 0.75) return true;
					for (TActorIterator<ALomTKJellyPickupBody> It(World); It; ++It)
					{
						auto* Actor = It->GetExternalPickup();
						if (!IsValid(Actor) || !It->IsWorldPickup() || !It->IsAvailableForGrip()) continue;
						if (bServer ? Actor != Fixture.Get() : Actor->GetInstigator() != Pawn) continue;
						auto* Mesh = It->GetMesh();
						if (!IsValid(Mesh) || !Mesh->GetStaticMesh() || Mesh->GetStaticMesh()->GetFName() != FName(Item().Mesh)) continue;
						Binding = *It;
						Fixture = Actor;
						Next(EStage::Aiming, Now);
						break;
					}
					return true;
				}
				if (!Binding.IsValid() || !Fixture.IsValid()) return Fail(TEXT("lost fixture"));
				if (bRemote)
				{
					if (Binding->GetGripCount() == 1)
					{
						if (Stage == EStage::Releasing) return Fail(TEXT("unexpected third remote grip"));
						if (!bRemoteHeld)
						{
							bRemoteHeld = true;
							FirstGrip = Now;
							RemoteFrames = 0;
							ForegroundFrames = 0;
						}
						++RemoteFrames;
						if (FPlatformApplicationMisc::IsThisApplicationForeground()) ++ForegroundFrames;
					}
					else if (bRemoteHeld)
					{
						if (Now - FirstGrip < (bRegrip ? 0.9 : 12.)) return Fail(TEXT("remote grip ended early"));
						UE_LOG(LogTemp, Display, TEXT("TK11 Ranch remote variant=%s role=host item=%s regrip=%d frames=%d fps=%.1f foregroundFrames=%d"),
							Variant(), Item().Label, bRegrip, RemoteFrames, RemoteFrames / (Now - FirstGrip), ForegroundFrames);
						bRemoteHeld = false;
						Next(bRegrip ? EStage::Releasing : EStage::Aiming, Now);
						bRegrip = true;
					}
					else if (Stage == EStage::Releasing && Now - StageStart > 0.85) return FinishItem(Now);
					return true;
				}
				return Drive(PC, Pilot, Now);
			}
			return !ReadySince || Fail(TEXT("game or peer disconnected"));
		}
	};

	// Development-only replication experiment. Both maps drive the same unowned
	// B_Pickupable through the server spring. No client prediction or input RPCs
	// are needed to measure delivery of the actor's replicated movement.
	struct FNetProbe
	{
		static constexpr TCHAR Arena[] = TEXT("/Game/Prototypes/TK01/L_TK01");
		static constexpr double Period = 6.;
		static constexpr uint32 Grip = 901;
		double Started = FPlatformTime::Seconds();
		double Ready = 0., Begin = 0., Finished = 0.;
		TWeakObjectPtr<AActor> Fixture;
		TWeakObjectPtr<ALomTKJellyPickupBody> Body;
		TWeakObjectPtr<APawn> Driver;
		FVector Origin = FVector::ZeroVector;
		FVector Axis = FVector::RightVector;
		float BasePriority = 0.f, BaseHz = 0.f;
		int32 BaseRate = 0, Phase = -1;
		TArray<TWeakObjectPtr<AActor>> Neighbours;
		struct FNeighbour
		{
			FRepMovement Last;
			double LastChannel = -1.;
			float SavedHz = 0.f;
		};
		TArray<FNeighbour> Background;
		float WorkSeconds = 0.f, FrameSeconds = 0.f, BaseCap = 0.f;
		double LastDispatch = 0.;
		bool bServer = false, bArena = false;

		bool Exit(const TCHAR* Result)
		{
			UE_LOG(LogTemp, Display, TEXT("TKNetProbe %s role=%s map=%s"), Result, bServer ? TEXT("server") : TEXT("client"),
				bArena ? TEXT("arena") : TEXT("ranch"));
			FPlatformMisc::RequestExit(false);
			return false;
		}

		bool Spawn(UWorld* World, APawn* Pawn)
		{
			auto* Type = LoadClass<AActor>(nullptr, TEXT("/Game/Jelly/Items/Base/B_Pickupable.B_Pickupable_C"));
			auto* Def = LoadClass<UObject>(nullptr, TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_KorobkaBig1.ID_A_KorobkaBig1_C"));
			auto* Field = Type ? FindFProperty<FClassProperty>(Type, TEXT("InventoryItemDef")) : nullptr;
			if (!Field || !LomTKPickupAdapter::SupportsWorldItem(Def)) return Exit(TEXT("FAIL definition"));
			FTransform Pose;
			if (!FindPlacement(Pawn, FBox(FVector(-45.), FVector(45.)), Pose)) return Exit(TEXT("FAIL placement"));
			Axis = Pose.GetRotation().GetRightVector();
			Origin = Pose.GetLocation() + FVector(0., 0., 125.);
			Driver = Pawn;
			auto* Actor = World->SpawnActorDeferred<AActor>(Type, Pose, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!IsValid(Actor)) return Exit(TEXT("FAIL spawn"));
			Field->SetObjectPropertyValue_InContainer(Actor, Def);
			Actor->FinishSpawning(Pose);
			if (!IsValid(Actor) || Actor->GetOwner() || Actor->GetInstigator()) return Exit(TEXT("FAIL ownership"));
			Fixture = Actor;
			UE_LOG(LogTemp, Display, TEXT("TKNetProbe spawn actor=%s definition=%s origin=(%s) eye=(%s)"),
				*Actor->GetName(), *Def->GetName(), *Origin.ToString(), *Pawn->GetPawnViewLocation().ToString());
			return true;
		}

		bool Bind(UWorld* World)
		{
			auto* Actor = Fixture.Get();
			if (!Actor || !Driver.IsValid()) return Exit(TEXT("FAIL lost fixture"));
			auto* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
			if (!Mesh || !Mesh->GetStaticMesh() || !Mesh->IsSimulatingPhysics()) return true;
			if (bArena)
			{
				// The empty level has no Jelly GameMode to install a world binding.
				// Use the same world adapter and the two measured ID_A_KorobkaBig1 profiles.
				const FTransform Pose = Actor->GetActorTransform();
				auto* Link = World->SpawnActorDeferred<ALomTKJellyPickupBody>(ALomTKJellyPickupBody::StaticClass(),
					Pose, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
				FLomTKPhysicsProfile Rest, Held;
				Rest.MassKg = Held.MassKg = 5.f;
				Rest.LinearDamping = 2.f;
				Rest.AngularDamping = 5.f;
				Held.LinearDamping = 10.f;
				Held.AngularDamping = 18.f;
				if (!Link || !Link->BindExternalPickup(Actor, Rest, Held, true)) return Exit(TEXT("FAIL arena binding"));
				Link->FinishSpawning(Pose);
				Body = Link;
			}
			else
			{
				for (TActorIterator<ALomTKJellyPickupBody> It(World); It; ++It)
					if (It->GetExternalPickup() == Actor) Body = *It;
				if (!Body.IsValid()) return true;
			}
			if (!Body.IsValid() || !Body->IsAvailableForGrip() || !Body->IsPredictive()
				|| Mesh->GetStaticMesh()->GetFName() != FName(Items[0].Mesh) || !FMath::IsNearlyEqual(Mesh->GetMass(), 5.f, 0.05f)
				|| !Body->TryGrip(Driver.Get(), Grip, Mesh->GetCenterOfMass(), Origin))
				return Exit(TEXT("FAIL grip or mesh"));
			Begin = FPlatformTime::Seconds();
			return true;
		}

		bool Measure(UNetConnection* Connection, double Now)
		{
			auto* Actor = Fixture.Get();
			if (!Actor || !Body.IsValid() || !Driver.IsValid() || Actor->GetOwner()) return Exit(TEXT("FAIL lost held item"));
			const double Elapsed = Now - Begin;
			const int32 Index = int32(Elapsed / Period);
			auto* Priority = FindFProperty<FFloatProperty>(AActor::StaticClass(), TEXT("NetPriority"));
			if (!Priority) return Exit(TEXT("FAIL NetPriority"));
			// Repeat the control between interventions to separate load changes from time since join.
			static constexpr const TCHAR* Labels[] = {
				TEXT("base"), TEXT("priority"), TEXT("base"), TEXT("bandwidth"), TEXT("base"),
				TEXT("frequency"), TEXT("base"), TEXT("quiet"), TEXT("restore"), TEXT("both"), TEXT("base"),
				TEXT("sleepHz"), TEXT("sleepAndFast"), TEXT("restore"), TEXT("cap40"), TEXT("base")
			};
			if (Index >= int32(UE_ARRAY_COUNT(Labels)))
			{
				Body->ReleaseGrip(Driver.Get(), Grip);
				Finished = Now;
				return true;
			}
			if (Index != Phase)
			{
				if (Phase < 0)
				{
					BasePriority = Priority->GetPropertyValue_InContainer(Actor);
					BaseRate = Connection->CurrentNetSpeed;
					BaseHz = Actor->GetNetUpdateFrequency();
					float WorkMs = 0.f;
					FParse::Value(FCommandLine::Get(), TEXT("JellyTKProbeWorkMs="), WorkMs);
					WorkSeconds = FMath::Clamp(WorkMs, 0.f, 35.f) * 0.001f;
					float FrameMs = 0.f;
					FParse::Value(FCommandLine::Get(), TEXT("JellyTKProbeFrameMs="), FrameMs);
					FrameSeconds = FMath::Clamp(FrameMs, 0.f, 35.f) * 0.001f;
					if (auto* Limit = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
						BaseCap = Limit->GetFloat();
					for (TActorIterator<ALomTKJellyPickupBody> It(Actor->GetWorld()); It; ++It)
					{
						auto* Other = It->GetExternalPickup();
						if (It->IsWorldPickup() && IsValid(Other) && Other != Actor && Other->IsReplicatingMovement())
							Neighbours.Add(Other);
					}
					Background.SetNum(Neighbours.Num());
				}
				Phase = Index;
				Priority->SetPropertyValue_InContainer(Actor, Index == 1 || Index == 9 ? 4.f * BasePriority : BasePriority);
				Connection->CurrentNetSpeed = Index == 3 ? 10 * BaseRate : BaseRate;
				if (Index == 5 || Index == 6 || Index == 9 || Index == 10 || Index == 12 || Index == 13)
					Actor->SetNetUpdateFrequency(Index == 5 || Index == 9 || Index == 12 ? 100.f : BaseHz);
				if (Index == 7 || Index == 8)
					for (auto& Other : Neighbours) if (Other.IsValid()) Other->SetReplicateMovement(Index == 8);
				if (Index == 14 || Index == 15)
					if (auto* Limit = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
						Limit->Set(Index == 14 ? 40.f : BaseCap, ECVF_SetByConsole);
				UE_LOG(LogTemp, Display, TEXT("TKNetProbe phase=%d name=%s hz=%.2f priority=%.2f rate=%d neighbours=%d owner=%s instigator=%s"),
					Index, Labels[Index], Actor->GetNetUpdateFrequency(), Priority->GetPropertyValue_InContainer(Actor),
					int32(Connection->CurrentNetSpeed), Neighbours.Num(), *GetNameSafe(Actor->GetOwner()), *GetNameSafe(Actor->GetInstigator()));
			}
			// Three cycles per phase. Discard the first cycle when comparing steady-state intervals.
			if (!Body->UpdateGrip(Driver.Get(), Grip, Origin + Axis * (90. * FMath::Sin(PI * Elapsed)))) return Exit(TEXT("FAIL lost grip"));
			int32 OtherUpdates = 0, Unchanged = 0, Sleeping = 0, Slowed = 0, SamePoseNewFrame = 0;
			for (int32 I = 0; I < Neighbours.Num(); ++I)
			{
				auto* Other = Neighbours[I].Get();
				if (!Other) continue;
				auto& State = Background[I];
				// Test-only policy. Sample the live rigid body on the server even when
				// it is not scheduled to replicate. Do not delay its next wake update.
				if (Index == 11 || Index == 12 || State.SavedHz > 0.f)
				{
					auto* Mesh = Cast<UPrimitiveComponent>(Other->GetRootComponent());
					const bool bThrottle = (Index == 11 || Index == 12) && Mesh && Mesh->IsSimulatingPhysics()
						&& !Mesh->IsAnyRigidBodyAwake() && !Other->GetOwner();
					if (bThrottle && !State.SavedHz)
					{
						State.SavedHz = Other->GetNetUpdateFrequency();
						Other->SetNetUpdateFrequency(1.f);
					}
					else if (!bThrottle && State.SavedHz)
					{
						Other->SetNetUpdateFrequency(State.SavedHz);
						State.SavedHz = 0.f;
						Other->ForceNetUpdate();
					}
					if (bThrottle) ++Slowed;
				}
				const auto* OtherChannel = Connection->FindActorChannelRef(Other);
				if (!OtherChannel || State.LastChannel == OtherChannel->LastUpdateTime) continue;
				++OtherUpdates;
				const auto& Rep = Other->GetReplicatedMovement();
				const auto& Old = State.Last;
				if (Rep.Location.Equals(Old.Location, 0.01) && Rep.Rotation.Equals(Old.Rotation, 0.01)
					&& Rep.LinearVelocity.Equals(Old.LinearVelocity, 0.01) && Rep.AngularVelocity.Equals(Old.AngularVelocity, 0.01))
				{
					++Unchanged;
					if (Old.ServerFrame != Rep.ServerFrame) ++SamePoseNewFrame;
				}
				if (Rep.bSimulatedPhysicSleep) ++Sleeping;
				State.Last = Rep;
				State.LastChannel = OtherChannel->LastUpdateTime;
			}
			const auto* Channel = Connection->FindActorChannelRef(Actor);
			const double Facing = FVector::DotProduct(Driver->GetViewRotation().Vector(),
				(Actor->GetActorLocation() - Driver->GetPawnViewLocation()).GetSafeNormal());
			UE_LOG(LogTemp, Log, TEXT("TKNetProbe tx index=%d t=%.4f sf=%d channel=%.6f bytes=%lld rate=%d queued=%d ready=%d other=%d still=%d asleep=%d slowed=%d sameNew=%d facing=%.3f"),
				Index, Elapsed, Actor->GetReplicatedMovement().ServerFrame, Channel ? double(Channel->LastUpdateTime) : -1.,
				int64(Connection->OutTotalBytes), int32(Connection->CurrentNetSpeed), int32(Connection->QueuedBits),
				int32(Connection->IsNetReady()), OtherUpdates, Unchanged, Sleeping, Slowed, SamePoseNewFrame, Facing);
			// Reproduce a foreground client's loaded host without changing the configured frame limit.
			const double Wait = FrameSeconds > 0.f ? FrameSeconds - (FPlatformTime::Seconds() - LastDispatch) : WorkSeconds;
			if (Wait > 0.) FPlatformProcess::SleepNoStats(float(Wait));
			LastDispatch = FPlatformTime::Seconds();
			return true;
		}

		bool Tick(float)
		{
			const double Now = FPlatformTime::Seconds();
			if (Finished) return Now - Finished < (bServer ? 3. : 0.4) || Exit(TEXT("PASS"));
			if (Now - Started > 135.) return Exit(TEXT("FAIL timeout"));
			if (!GEngine) return true;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* World = Context.World();
				if (!World || World->WorldType != EWorldType::Game || !World->HasBegunPlay() || World->bIsTearingDown) continue;
				bArena = World->GetPackage()->GetName() == Arena;
				if (!bArena && World->GetPackage()->GetName() != Ranch) continue;
				bServer = World->GetNetMode() == NM_ListenServer;
				if (bServer)
				{
					for (auto It = World->GetPlayerControllerIterator(); It; ++It)
					{
						auto* PC = It->Get();
						if (!PC || PC->IsLocalController() || !PC->GetNetConnection() || !PC->GetPawn()) continue;
						if (!Ready) Ready = Now;
						if (Now - Ready < 7.) return true;
						if (!Driver.IsValid()) return Spawn(World, PC->GetPawn());
						if (!Begin) return Bind(World);
						return Measure(PC->GetNetConnection(), Now);
					}
					return !Begin || Exit(TEXT("FAIL disconnected"));
				}
				if (World->GetNetMode() != NM_Client) continue;
				if (!Begin)
				{
					for (TActorIterator<ALomTKJellyPickupBody> It(World); It; ++It)
					{
						if (!It->IsWorldPickup() || It->GetGripCount() != 1 || !IsValid(It->GetExternalPickup())) continue;
						Body = *It;
						Fixture = It->GetExternalPickup();
						Begin = Now;
						break;
					}
					if (!Begin) return true;
				}
				if (!Body.IsValid() || !Fixture.IsValid()) return Exit(TEXT("FAIL replica"));
				if (!Body->GetGripCount())
				{
					if (Now - Begin < 50.) return Exit(TEXT("FAIL early release"));
					Finished = Now;
					return true;
				}
				if (auto* PC = World->GetFirstPlayerController(); PC && PC->GetPawn())
					PC->SetControlRotation((Fixture->GetActorLocation() - PC->GetPawn()->GetPawnViewLocation()).Rotation());
				const auto& Rep = Fixture->GetReplicatedMovement();
				UE_LOG(LogTemp, Log, TEXT("TKNetProbe rx sf=%d rep=(%s) physics=(%s)"),
					Rep.ServerFrame, *Rep.Location.ToString(), *Fixture->GetActorLocation().ToString());
				return true;
			}
			return true;
		}
	};

	static FDelayedAutoRegisterHelper RegisterTrial(EDelayedRegisterRunPhase::EndOfEngineInit, []()
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("JellyTKNetProbe")))
		{
			auto Run = MakeShared<FNetProbe>();
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[Run](float Delta) { return Run->Tick(Delta); }));
			return;
		}
		if (!FParse::Param(FCommandLine::Get(), TEXT("JellyTKRanchTrial"))) return;
		auto Run = MakeShared<FRun>();
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Run](float Delta) { return Run->Tick(Delta); }));
	});
}
#endif
