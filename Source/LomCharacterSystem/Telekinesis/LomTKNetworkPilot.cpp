#include "Telekinesis/LomTKNetworkPilot.h"

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST && (WITH_DEV_AUTOMATION_TESTS || UE_BUILD_DEVELOPMENT)

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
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
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Telekinesis/LomJellyTKPilot.h"
#include "Telekinesis/LomTKPickupAdapter.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "Telekinesis/LomGameplayAbility_Telekinesis.h"
#include "TimerManager.h"
#include "UObject/Package.h"

#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Inventory/LomInventoryItemDefinition.h"
#include "HAL/PlatformApplicationMisc.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "UObject/UnrealType.h"
#endif

namespace LomTKNetworkPilot
{
	namespace Manual
	{
		FSession Session;

		bool IsLobby(UWorld* World)
		{
			return ULomJellyTKPilot::IsPilotAllowed(World)
				&& World->GetPackage()->GetName() == FString(TEXT("/Game/AllienTookMyStaff/Maps/"))
					+ World->StreamingLevelsPrefix + TEXT("ExampleSceneUFO");
		}

		static bool IsReadyPawn(APawn* Pawn)
		{
			if (!IsValid(Pawn) || !Pawn->HasActorBegunPlay() || !Pawn->IsPlayerControlled()) return false;
			const UAbilitySystemComponent* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Pawn, true);
			if (!IsValid(ASC) || ASC->GetAvatarActor() != Pawn) return false;
			for (UClass* Class = Pawn->GetClass(); Class; Class = Class->GetSuperClass())
			{
				if (Class->GetPathName() == TEXT("/Game/Jelly/Character/CH_Allien.CH_Allien_C")) return true;
			}
			return false;
		}

		// PIE verifies both owning worlds. A packaged host can inspect only its own controllers.
		UWorld* ReadyServer(TArray<APawn*>& Pawns)
		{
			if (!GEngine) return nullptr;
			UWorld* Server = nullptr;
			int32 Clients = 0;
			TSet<int32> ServerIds;
			TSet<int32> LocalIds;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* World = Context.World();
				if (!IsLobby(World)) continue;
				if (World->bIsTearingDown || !World->HasBegunPlay() || World->IsInSeamlessTravel()
					|| !World->NextURL.IsEmpty() || !Context.TravelURL.IsEmpty()) return nullptr;
				const ENetMode Mode = World->GetNetMode();
				if (World->WorldType == EWorldType::Game && Mode == NM_Client) return nullptr;
				if (Mode == NM_Client) ++Clients;
				else if (!Server && (Mode == NM_DedicatedServer || Mode == NM_ListenServer)) Server = World;
				else return nullptr;

				AGameStateBase* State = World->GetGameState();
				const auto* Manager = State ? State->FindComponentByClass<ULomGameModeManagerComponent>() : nullptr;
				if (!Manager || Manager->GetLoadState() != ELomGameModeLoadState::Ready
					|| !Manager->IsGameModeDefReady || State->PlayerArray.Num() != 2) return nullptr;

				int32 Count = 0;
				for (auto It = World->GetPlayerControllerIterator(); It; ++It)
				{
					APlayerController* PC = It->Get();
					if (!IsValid(PC) || (Mode == NM_Client && !PC->IsLocalController())) continue;
					APlayerState* PS = PC->GetPlayerState<APlayerState>();
					APawn* Pawn = PC->GetPawn();
					if (!IsValid(PS) || !IsReadyPawn(Pawn) || Pawn->GetController() != PC
						|| Pawn->GetPlayerState() != PS || !State->PlayerArray.Contains(PS)) return nullptr;
					if (Mode != NM_Client)
					{
						if (World->WorldType == EWorldType::Game && !PC->IsLocalController()
							&& !PC->GetNetConnection()) return nullptr;
						Pawns.Add(Pawn);
						ServerIds.Add(PS->GetPlayerId());
					}
					if (PC->IsLocalController())
					{
						if (!UAsyncAction_IsGameModeReady::IsLocalPlayerReady(PC, 2)) return nullptr;
						LocalIds.Add(PS->GetPlayerId());
					}
					++Count;
				}
				if (Count != (Mode == NM_Client ? 1 : 2)) return nullptr;
			}
			if (!Server || ServerIds.Num() != 2 || Pawns.Num() != 2) return nullptr;
			const bool bDedicated = Server->GetNetMode() == NM_DedicatedServer;
			if (Server->WorldType == EWorldType::Game)
			{
				return Clients == 0 && LocalIds.Num() == (bDedicated ? 0 : 1) ? Server : nullptr;
			}
			if (Clients != (bDedicated ? 2 : 1) || LocalIds.Num() != 2) return nullptr;
			for (int32 Id : ServerIds) if (!LocalIds.Contains(Id)) return nullptr;
			return Server;
		}

		static bool Visible(UWorld* World, APawn* Pawn, const FVector& Center)
		{
			const FVector Eye = Pawn->GetPawnViewLocation();
			return FVector::DistSquared(Eye, Center) <= FMath::Square(520.0)
				&& !World->LineTraceTestByChannel(Eye, Center, ECC_Visibility,
					FCollisionQueryParams(SCENE_QUERY_STAT(JellyTKView), false, Pawn));
		}

		static bool FloorAt(UWorld* World, const FVector& Probe, double& Height)
		{
			FHitResult Hit;
			if (!World->LineTraceSingleByChannel(Hit, Probe, Probe - FVector(0, 0, 250), ECC_Visibility)
				|| Hit.bStartPenetrating || Hit.ImpactNormal.Z < 0.98 || !Hit.GetComponent()
				|| Hit.GetComponent()->GetCollisionResponseToChannel(ECC_PhysicsBody) != ECR_Block
				|| Hit.GetComponent()->IsSimulatingPhysics() || Cast<APawn>(Hit.GetActor())) return false;
			Height = Hit.ImpactPoint.Z;
			return true;
		}

		bool FindSpawn(UWorld* World, APawn* A, APawn* B, FTransform& Spawn, const FBox& Bounds)
		{
			FVector Mid = (A->GetActorLocation() + B->GetActorLocation()) * 0.5;
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
			// Reproduce the TK06 sweep from the remote player's spawn, independent of the host's slot.
			if (FParse::Param(FCommandLine::Get(), TEXT("JellyTKMotion")) && World->GetNetMode() == NM_ListenServer
				&& A->IsLocallyControlled() != B->IsLocallyControlled())
			{
				const APawn* Remote = A->IsLocallyControlled() ? B : A;
				Mid = Remote->GetActorLocation() + FVector(0., 45., 0.);
			}
#endif
			const double Facing = A->GetControlRotation().Yaw;
			const FVector Extent = Bounds.GetExtent();
			const FCollisionShape Box = FCollisionShape::MakeBox(Extent + FVector(3., 3., 1.));
			// Prefer a broadside view in front of the first player. Try the midpoint and other headings too.
			for (int32 Radius : {225, 150, 300, 75, 0, 375, 450})
			{
				for (int32 Step = 0; Step < (Radius ? 16 : 1); ++Step)
				{
					const double Yaw = Facing + Step * 22.5;
					const FVector Probe = Mid + FRotator(0, Yaw, 0).Vector() * Radius + FVector(0, 0, 40);
					double FloorZ = 0;
					if (!FloorAt(World, Probe, FloorZ)) continue;
					const FVector Center(Probe.X, Probe.Y, FloorZ + Extent.Z + 5.);
					const FVector Rest(Probe.X, Probe.Y, FloorZ + Extent.Z);
					if (!Visible(World, A, Center) || !Visible(World, B, Center)
						|| !Visible(World, A, Rest) || !Visible(World, B, Rest)) continue;
					for (int32 Angle : {0, 45, 90, 135})
					{
						const FQuat Rotation = FRotator(0, Yaw + Angle, 0).Quaternion();
						if (World->OverlapBlockingTestByProfile(Center, Rotation, TEXT("PhysicsActor"), Box)) continue;
						bool bLevel = true;
						for (int32 X : {-1, 1})
						{
							for (int32 Y : {-1, 1})
							{
								double Height = 0.;
								const FVector Corner = Probe + Rotation.RotateVector(FVector(Extent.X * X, Extent.Y * Y, 0.));
								if (!FloorAt(World, Corner, Height) || FMath::Abs(Height - FloorZ) > 3.) bLevel = false;
							}
						}
						if (!bLevel) continue;
						// Bounds are mesh-local. A pivot on the floor must not move the spawn into the ceiling.
						Spawn = FTransform(Rotation, Center - Rotation.RotateVector(Bounds.GetCenter()));
						return true;
					}
				}
			}
			return false;
		}
	}

	void StopPilot(UWorld* Server)
	{
		if (!IsValid(Server) || Manual::Session.Server.Get() != Server) return;
		const Manual::FSession Previous = Manual::Session;
		Manual::Session = Manual::FSession();
		for (const auto& WeakPilot : Previous.Pilots)
		{
			if (ULomJellyTKPilot* Pilot = WeakPilot.Get())
			{
				if (Pilot->IsWorldInput())
				{
					Pilot->SetTestTarget(nullptr);
					continue;
				}
				Pilot->Uninstall();
				if (IsValid(Pilot)) Pilot->DestroyComponent();
			}
		}
		if (ALomTelekinesisBody* Body = Previous.Beam.Get()) Body->Destroy();
		UE_LOG(LogTemp, Display, TEXT("JellyTK stopped in %s"), *Server->GetMapName());
	}

	static bool ReportReady(ALomTelekinesisBody* Body)
	{
		UStaticMeshComponent* Mesh = Body->GetMesh();
		if (!IsValid(Mesh) || (Body->IsExternalPickup() && Mesh->GetOwner() == Body)) return false;
		UE_LOG(LogTemp, Display, TEXT("JellyTK started %s=%s location=[%s] yaw=%.1f minGrabbers=%d"),
			Body->IsExternalPickup() ? TEXT("pickup") : TEXT("beam"), *Body->GetName(),
			*Mesh->GetComponentLocation().ToString(), Mesh->GetComponentRotation().Yaw, Body->GetMinGrabbers());
		return true;
	}

	ALomTelekinesisBody* StartPilot(UWorld* Server, APawn* First, APawn* Second, FName Item)
	{
		TArray<APawn*> Ready;
		if (!IsValid(Server) || Manual::ReadyServer(Ready) != Server || First == Second
			|| !Ready.Contains(First) || !Ready.Contains(Second))
		{
			UE_LOG(LogTemp, Warning, TEXT("JellyTK requires two ready CH_Allien pawns on the lobby server"));
			return nullptr;
		}
		const auto Busy = [](APawn* Pawn)
		{
			const auto* Input = Pawn->FindComponentByClass<ULomJellyTKPilot>();
			return Input && (!Input->UsesWorldTargets() || Input->IsPilotAbilityActive());
		};
		if (Manual::Session.Server.IsValid() || Busy(First) || Busy(Second))
		{
			UE_LOG(LogTemp, Warning, TEXT("JellyTK pilot already present. Stop the existing session first."));
			return nullptr;
		}

		UE_LOG(LogTemp, Display, TEXT("JellyTK server=%s first=%s [%s] second=%s [%s]"),
			*Server->GetMapName(), *First->GetName(), *First->GetActorLocation().ToString(),
			*Second->GetName(), *Second->GetActorLocation().ToString());
		const bool bPickup = !Item.IsNone();
		FBox Bounds(FVector(-15., -150., -15.), FVector(15., 150., 15.));
		if (bPickup && !LomTKPickupAdapter::GetItemBounds(Item, Bounds)) return nullptr;
		FTransform Spawn;
		if (!Manual::FindSpawn(Server, First, Second, Spawn, Bounds))
		{
			UE_LOG(LogTemp, Warning, TEXT("JellyTK no clear placement visible within 520 cm of both players"));
			return nullptr;
		}
		ALomTelekinesisBody* Body = nullptr;
		if (bPickup)
		{
			Body = LomTKPickupAdapter::SpawnItem(Server, Spawn, Item);
		}
		else
		{
			Body = Server->SpawnActorDeferred<ALomTelekinesisBody>(
				ALomTelekinesisBody::StaticClass(), Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (IsValid(Body))
			{
				Body->ConfigureTrial(true, false);
				Body->FinishSpawning(Spawn);
			}
		}
		if (!IsValid(Body) || Body->IsExternalPickup() != bPickup)
		{
			if (IsValid(Body)) Body->Destroy();
			UE_LOG(LogTemp, Warning, TEXT("JellyTK %s spawn failed"), bPickup ? *Item.ToString() : TEXT("beam"));
			return nullptr;
		}
		Manual::Session = Manual::FSession();
		Manual::Session.Server = Server;
		Manual::Session.Beam = Body;
		APawn* Players[] = { First, Second };
		for (int32 Index = 0; Index < 2; ++Index)
		{
			APawn* Pawn = Players[Index];
			if (auto* Existing = Pawn->FindComponentByClass<ULomJellyTKPilot>())
			{
				if (!Existing->HasPilotAbility() || !Existing->SetTestTarget(Body))
				{
					StopPilot(Server);
					return nullptr;
				}
				Manual::Session.Pilots[Index] = Existing;
				continue;
			}
			auto* Pilot = NewObject<ULomJellyTKPilot>(Pawn, NAME_None, RF_Transient);
			Manual::Session.Pilots[Index] = Pilot;
			Pawn->AddInstanceComponent(Pilot);
			Pilot->RegisterComponent();
			if (!Pilot->IsRegistered() || !Pilot->Install(Body) || !Pilot->HasPilotAbility())
			{
				UE_LOG(LogTemp, Warning, TEXT("JellyTK install failed for %s, rolling back"), *Pawn->GetName());
				StopPilot(Server);
				return nullptr;
			}
		}
		// The external mesh can finish loading after Install. ResolveHit rejects the placeholder.
		const auto Pending = Manual::Session;
		const double Deadline = Server->GetTimeSeconds() + 10.;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Pending, Deadline, bReady = ReportReady(Body)](float) mutable
		{
			UWorld* World = Pending.Server.Get();
			if (!Manual::IsLobby(World) || Manual::Session.Server != Pending.Server
				|| Manual::Session.Beam != Pending.Beam) return false;
			if (Pending.Beam.IsValid() && Pending.Pilots[0].IsValid() && Pending.Pilots[1].IsValid())
			{
				if (!bReady) bReady = ReportReady(Pending.Beam.Get());
				if (bReady || World->GetTimeSeconds() < Deadline) return true;
			}
			UE_LOG(LogTemp, Display, TEXT("JellyTK pilot lost a player or target, cleaning up"));
			StopPilot(World);
			return false;
		}), 0.25f);
		return Body;
	}

	namespace Manual
	{
		static bool bAutoStartPending = false;

		static void Start(const TArray<FString>& Args)
		{
			const FName Item = Args.IsEmpty() ? NAME_None : FName(*Args[0]);
			if (Args.Num() > 1 || (!Args.IsEmpty() && Item.IsNone()))
			{
				UE_LOG(LogTemp, Warning, TEXT("Usage: Lom.JellyTK.Start [lock|gold|box|desk|chest|barrel|microwave|hammer]"));
				return;
			}
			TArray<APawn*> Pawns;
			if (UWorld* Server = ReadyServer(Pawns))
			{
				bAutoStartPending = false;
				StartPilot(Server, Pawns[0], Pawns[1], Item);
				return;
			}
			UE_LOG(LogTemp, Warning, TEXT("JellyTK.Start needs the ExampleSceneUFO host with two ready CH_Allien players. Use in-process PIE or Development with -JellyTKPilot on both processes."));
		}

		static void Stop()
		{
			bAutoStartPending = false;
			if (UWorld* Server = Session.Server.Get()) StopPilot(Server);
			else UE_LOG(LogTemp, Display, TEXT("JellyTK no active pilot"));
		}

		static FAutoConsoleCommand StartCommand(TEXT("Lom.JellyTK.Start"),
			TEXT("On the Jelly lobby server, install one beam or specify lock, gold, box, desk, chest, barrel, microwave or hammer."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&Start));
		static FAutoConsoleCommand StopCommand(TEXT("Lom.JellyTK.Stop"),
			TEXT("Cancel auto-start and remove only the installed Jelly pilot and its item."), FConsoleCommandDelegate::CreateStatic(&Stop));

#if UE_BUILD_DEVELOPMENT
		static FName RequestedItem()
		{
			FString Item;
			if (FParse::Value(FCommandLine::Get(), TEXT("JellyTKItem="), Item))
				return FName(*Item);
			return FParse::Param(FCommandLine::Get(), TEXT("JellyTKLock")) ? FName(TEXT("lock")) : NAME_None;
		}

		static FDelayedAutoRegisterHelper AutoStart(EDelayedRegisterRunPhase::EndOfEngineInit, []()
		{
			if (GIsEditor || !FParse::Param(FCommandLine::Get(), TEXT("JellyTKPilot"))
				|| !FParse::Param(FCommandLine::Get(), TEXT("JellyTKAutoStart"))) return;

			UE_LOG(LogTemp, Display, TEXT("JellyTK auto-start waiting for two ready players"));
			bAutoStartPending = true;
			const double Deadline = FPlatformTime::Seconds() + 180.;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Deadline](float)
			{
				if (!bAutoStartPending || Session.Server.IsValid()) return false;
				if (FPlatformTime::Seconds() >= Deadline)
				{
					bAutoStartPending = false;
					UE_LOG(LogTemp, Warning, TEXT("JellyTK auto-start timed out. Use Lom.JellyTK.Start when both players are ready."));
					return false;
				}
				TArray<APawn*> Pawns;
				UWorld* Server = ReadyServer(Pawns);
				if (!Server || Server->WorldType != EWorldType::Game) return true;
				bAutoStartPending = false;
				StartPilot(Server, Pawns[0], Pawns[1], RequestedItem());
				return false;
			}), 0.5f);
		});
#endif
	}
}
#endif

#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
// Each packaged process drives only its own player. Never give this flag to manual launchers.
namespace LomTKNetworkPilot
{
	// Sample physics and both presentations of the same simulation frame. Differences in
	// server tick or input timing between runs cannot improve the filtered score.
	struct FMotion
	{
		template<int32 NumPoints>
		struct TTrack
		{
			FVector Last[NumPoints] = {};
			FVector Velocity[NumPoints] = {};
			TArray<double> Jumps;
			double MaxStep = 0.;

			void Add(const FVector (&Points)[NumPoints], double Dt, int32 Index)
			{
				// Each corner keeps its own velocity. Switching the worst corner must not add a jump.
				double Worst = 0.;
				for (int32 I = 0; I < NumPoints; ++I)
				{
					if (Index > 0)
					{
						const FVector Delta = Points[I] - Last[I];
						const FVector V = Delta / Dt;
						MaxStep = FMath::Max(MaxStep, Delta.Size());
						if (Index > 1) Worst = FMath::Max(Worst, (V - Velocity[I]).Size());
						Velocity[I] = V;
					}
					Last[I] = Points[I];
				}
				if (Index > 1) Jumps.Add(Worst);
			}

			double Percentile(double Fraction)
			{
				if (Jumps.IsEmpty()) return 0.;
				Jumps.Sort();
				return Jumps[FMath::CeilToInt(Fraction * Jumps.Num()) - 1];
			}
		};

		using FTrack = TTrack<1>;
		FTrack Physics, Reference, Display, WorldPhysics, WorldDisplay;
		TTrack<8> RawCorners, ReferenceCorners, DisplayCorners;
		double MaxReferenceGap = 0., MaxReferenceCornerGap = 0., MaxDisplayCornerGap = 0.;
		float OwnerNetHz = 0.f;
		double PreviousWorldTime = 0., MaxClockDeltaMs = 0.;
		int32 WorldFrames = 0;
		double Start = 0., Previous = 0., MaxGap = 0.;
		double PeakSpeed = 0., PeakSpin = 0.;
		int32 Frames = 0, Filtered = 0, Foreground = 0;
		FBox Travel = FBox(ForceInit);

		void SampleCorners(const UStaticMeshComponent& Mesh, const FTransform& TK06, const FTransform& Current, double Dt)
		{
			FVector Min, Max;
			Mesh.GetLocalBounds(Min, Max);
			FVector Raw[8], Baseline[8], Visible[8];
			for (int32 I = 0; I < 8; ++I)
			{
				const FVector Local((I & 1) ? Max.X : Min.X, (I & 2) ? Max.Y : Min.Y, (I & 4) ? Max.Z : Min.Z);
				Raw[I] = Mesh.GetComponentTransform().TransformPosition(Local);
				Baseline[I] = TK06.TransformPosition(Local);
				Visible[I] = Current.TransformPosition(Local);
				MaxReferenceCornerGap = FMath::Max(MaxReferenceCornerGap, FVector::Dist(Raw[I], Baseline[I]));
				MaxDisplayCornerGap = FMath::Max(MaxDisplayCornerGap, FVector::Dist(Raw[I], Visible[I]));
			}
			RawCorners.Add(Raw, Dt, Frames);
			ReferenceCorners.Add(Baseline, Dt, Frames);
			DisplayCorners.Add(Visible, Dt, Frames);
		}

		void Sample(double Now, const ALomTelekinesisBody& Body)
		{
			if (!Frames) Start = Now;
			const double Dt = Now - Previous;
			if (Dt <= 0.) return;
			const auto* Mesh = Body.GetMesh();
			const FVector Raw = Mesh->Bounds.Origin;
			const FVector Center = Mesh->GetComponentTransform().InverseTransformPosition(Raw);
			const FTransform Current = Body.GetVisualTransform();
			const FVector Visible = Current.TransformPosition(Center);
			Physics.Add({Raw}, Dt, Frames);
			Display.Add({Visible}, Dt, Frames);
			if (const AActor* Owner = Mesh->GetOwner()) OwnerNetHz = Owner->GetNetUpdateFrequency();
			if (Body.GetNetMode() == NM_Client)
			{
				const FTransform TK06 = Body.GetTK06ReferenceTransform();
				const FVector Baseline = TK06.TransformPosition(Center);
				Reference.Add({Baseline}, Dt, Frames);
				MaxReferenceGap = FMath::Max(MaxReferenceGap, FVector::Dist(Raw, Baseline));
				SampleCorners(*Mesh, TK06, Current, Dt);
			}
			// The core ticker can be sampled at a different offset inside successive frames.
			// Compare the same poses on the world's clock without changing the real-time test.
			const double WorldTime = Body.GetWorld()->GetTimeSeconds();
			const double WorldDt = WorldTime - PreviousWorldTime;
			if (!WorldFrames || WorldDt > 0.)
			{
				if (WorldFrames) MaxClockDeltaMs = FMath::Max(MaxClockDeltaMs, 1000. * FMath::Abs(Dt - WorldDt));
				WorldPhysics.Add({Raw}, WorldDt, WorldFrames);
				WorldDisplay.Add({Visible}, WorldDt, WorldFrames);
				PreviousWorldTime = WorldTime;
				++WorldFrames;
			}
			Travel += Raw;
			PeakSpeed = FMath::Max(PeakSpeed, Mesh->GetPhysicsLinearVelocity().Size());
			PeakSpin = FMath::Max(PeakSpin, Mesh->GetPhysicsAngularVelocityInRadians().Size());
			MaxGap = FMath::Max(MaxGap, FVector::Dist(Raw, Visible));
			if (Body.IsShowingVisualMesh()) ++Filtered;
			if (FPlatformApplicationMisc::IsThisApplicationForeground()) ++Foreground;
			Previous = Now;
			++Frames;
		}

		static void WarnRegression(const TCHAR* Baseline, double Step, double P95, double BaselineStep, double BaselineP95)
		{
			if (Step > BaselineStep || P95 > BaselineP95)
			{
				UE_LOG(LogTemp, Warning, TEXT("TK08 regression baseline=%s stepWorse=%d p95Worse=%d ")
					TEXT("maxStepDisplayCm=%.3f maxStepBaselineCm=%.3f p95Display=%.3f p95Baseline=%.3f"),
					Baseline, Step > BaselineStep, P95 > BaselineP95, Step, BaselineStep, P95, BaselineP95);
			}
		}

		void Compare(FName Item, double AimAmplitudeCm, double RawJump, double VisibleJump)
		{
			const bool bSlowPair = FParse::Param(FCommandLine::Get(), TEXT("JellyTKSlowPair"));
			const double ReferenceJump = Reference.Percentile(0.95);
			const double ReferenceCornerJump = ReferenceCorners.Percentile(0.95);
			const double VisibleCornerJump = DisplayCorners.Percentile(0.95);
			UE_LOG(LogTemp, Display, TEXT("TK08 compare item=%s aimCm=%.0f slowPair=%d frames=%d ownerNetHz=%.2f ")
				TEXT("p95Raw=%.2f p95TK06=%.2f p95Display=%.2f p99Raw=%.2f p99TK06=%.2f p99Display=%.2f ")
				TEXT("maxStepRawCm=%.2f maxStepTK06Cm=%.2f maxStepDisplayCm=%.2f maxGapTK06Cm=%.2f maxGapDisplayCm=%.2f"),
				*Item.ToString(), AimAmplitudeCm, bSlowPair, Frames, OwnerNetHz,
				RawJump, ReferenceJump, VisibleJump, Physics.Percentile(0.99), Reference.Percentile(0.99), Display.Percentile(0.99),
				Physics.MaxStep, Reference.MaxStep, Display.MaxStep, MaxReferenceGap, MaxGap);
			UE_LOG(LogTemp, Display, TEXT("TK08 corners item=%s points=8 p95Raw=%.2f p95TK06=%.2f p95Display=%.2f ")
				TEXT("maxStepRawCm=%.2f maxStepTK06Cm=%.2f maxStepDisplayCm=%.2f maxGapTK06Cm=%.2f maxGapDisplayCm=%.2f"),
				*Item.ToString(), RawCorners.Percentile(0.95), ReferenceCornerJump, VisibleCornerJump,
				RawCorners.MaxStep, ReferenceCorners.MaxStep, DisplayCorners.MaxStep, MaxReferenceCornerGap, MaxDisplayCornerGap);
			WarnRegression(TEXT("TK06-same-frames"), Display.MaxStep, VisibleJump, Reference.MaxStep, ReferenceJump);
			WarnRegression(TEXT("TK06-same-frames-corners"), DisplayCorners.MaxStep, VisibleCornerJump,
				ReferenceCorners.MaxStep, ReferenceCornerJump);
			// Historical offscreen TK06 runs used the original 75 cm lock sweep. Only the
			// host receives JellyTKLowFPS, so both processes get a separate pair marker.
			if (Item == TEXT("lock") && AimAmplitudeCm == 75.)
			{
				WarnRegression(bSlowPair ? TEXT("TK06-history-12fps") : TEXT("TK06-history-60fps"),
					Display.MaxStep, VisibleJump, bSlowPair ? 9.40 : 3.93, bSlowPair ? 50.69 : 21.39);
			}
		}

		bool Report(ENetMode Mode, FName Item, double AimAmplitudeCm)
		{
			const double Span = Previous - Start;
			const double Rate = Span > 0. ? (Frames - 1) / Span : 0.;
			const double Width = Frames ? Travel.GetSize().Y : 0.;
			const double RawJump = Physics.Percentile(0.95);
			const double VisibleJump = Display.Percentile(0.95);
			UE_LOG(LogTemp, Display, TEXT("TK06 motion net=%d seconds=%.2f frames=%d fps=%.1f foreground=%d visualFrames=%d ")
				TEXT("spanYcm=%.1f p95Raw=%.2f p95Display=%.2f maxStepRawCm=%.2f maxStepDisplayCm=%.2f maxGapCm=%.2f peakCmPerSec=%.2f peakRadPerSec=%.2f"),
				int32(Mode), Span, Frames, Rate, Foreground, Filtered, Width, RawJump, VisibleJump,
				Physics.MaxStep, Display.MaxStep, MaxGap, PeakSpeed, PeakSpin);
			UE_LOG(LogTemp, Display, TEXT("TK07 timing net=%d worldFrames=%d p95WorldRaw=%.2f p95WorldDisplay=%.2f maxClockDeltaMs=%.2f ownerNetHz=%.2f"),
				int32(Mode), WorldFrames, WorldPhysics.Percentile(0.95), WorldDisplay.Percentile(0.95), MaxClockDeltaMs, OwnerNetHz);
			if (Mode == NM_Client) Compare(Item, AimAmplitudeCm, RawJump, VisibleJump);
			if (Span < 4. || Frames < 35 || Width < 40.) return false;
			// A stalled client or an isolated larger jump must not pass on P95 alone.
			const bool bNormalRate = Rate >= 40. && Rate <= 65.;
			if (Mode == NM_Client)
			{
				return bNormalRate && Filtered == Frames && MaxGap <= 7.1 && MaxDisplayCornerGap <= 7.1
					&& RawJump > 0. && VisibleJump <= RawJump * 0.85 && Display.MaxStep <= Physics.MaxStep + 0.5;
			}
			return Filtered == 0 && (FParse::Param(FCommandLine::Get(), TEXT("JellyTKLowFPS"))
				? Rate >= 10. && Rate <= 14. : bNormalRate);
		}
	};

	struct FSmoke
	{
		struct FActivations
		{
			int32 Pilot = 0;
			int32 Legacy = 0;
		};

		double Deadline = FPlatformTime::Seconds() + 90.;
		double AimSince = 0.;
		double LiftAt = 0.;
		double GripAt = 0.;
		double ReleasedAt = 0.;
		double PassedAt = 0.;
		double LiftCm = 0.;
		FVector Rest = FVector::ZeroVector;
		bool bDown = false;
		bool bConfirmed = false;
		bool bWorldSmoke = FParse::Param(FCommandLine::Get(), TEXT("JellyTKWorldSmoke"))
			&& !FParse::Param(FCommandLine::Get(), TEXT("JellyTKPilot"));
		FName Item = bWorldSmoke ? FName(TEXT("box")) : Manual::RequestedItem();
		bool bPickup = !Item.IsNone();
		bool bMotion = !bWorldSmoke && bPickup && FParse::Param(FCommandLine::Get(), TEXT("JellyTKMotion"));
		// Preserve the original lock regression. A wider identical aim sweep for all
		// items allows measuring a lagging heavy body over the same 40 cm minimum.
		double AimAmplitudeCm = FParse::Param(FCommandLine::Get(), TEXT("JellyTKWide")) ? 120. : 75.;
		FMotion Motion;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<UAbilitySystemComponent> ObservedASC;
		FDelegateHandle ActivationHandle;
		TSharedRef<FActivations> Activations = MakeShared<FActivations>();
		TWeakObjectPtr<AActor> WorldFixture;
		TWeakObjectPtr<ALomTKJellyPickupBody> WorldBinding;
		FGameplayAbilitySpecHandle OriginalGrant;
		bool bSpawned = false;

		bool PrepareWorldFixture(UWorld* World, APlayerController* PC)
		{
			if (bSpawned) return WorldFixture.IsValid() || Fail(TEXT("TK09 world fixture was removed"));
			if (!UAsyncAction_IsGameModeReady::IsLocalPlayerReady(PC, 2)) return true;
			TArray<APawn*> Players;
			for (auto It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* Player = It->Get();
				APawn* Pawn = IsValid(Player) ? Player->GetPawn() : nullptr;
				if (!Manual::IsReadyPawn(Pawn) || (!Player->IsLocalController() && !Player->GetNetConnection())) return true;
				const auto* Input = Pawn->FindComponentByClass<ULomJellyTKPilot>();
				if (!Input || !Input->UsesWorldTargets() || !Input->HasPilotAbility()) return true;
				Players.Add(Pawn);
			}
			if (Players.Num() != 2) return true;

			// No TK command, grant, owner or manual binding. The host pawn as instigator
			// distinguishes this fixture from pre-existing boxes on the other process.
			auto* PickupClass = LoadClass<AActor>(nullptr, TEXT("/Game/Jelly/Items/Base/B_Pickupable.B_Pickupable_C"));
			auto* Definition = LoadClass<ULomInventoryItemDefinition>(nullptr,
				TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_MetalBox.ID_A_MetalBox_C"));
			const auto* Field = PickupClass ? FindFProperty<FClassProperty>(PickupClass, TEXT("InventoryItemDef")) : nullptr;
			FBox Bounds(ForceInit);
			FTransform Spawn;
			if (!Field || !Definition || !LomTKPickupAdapter::GetItemBounds(Item, Bounds)
				|| !Manual::FindSpawn(World, Players[0], Players[1], Spawn, Bounds))
				return Fail(TEXT("TK09 fixture class, definition or placement unavailable"));
			AActor* Actor = World->SpawnActorDeferred<AActor>(PickupClass, Spawn, nullptr, PC->GetPawn(),
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!IsValid(Actor)) return Fail(TEXT("TK09 fixture spawn failed"));
			WorldFixture = Actor;
			bSpawned = true;
			Field->SetObjectPropertyValue_InContainer(Actor, Definition);
			Actor->FinishSpawning(Spawn);
			if (!WorldFixture.IsValid() || Actor->GetOwner() || Actor->GetInstigator() != PC->GetPawn())
				return Fail(TEXT("TK09 fixture initialization changed ownership or instigator"));
			UE_LOG(LogTemp, Display, TEXT("TK09 WorldSmoke spawned %s location=%s"), *Actor->GetName(), *Spawn.GetLocation().ToString());
			return true;
		}

		bool FindWorldBinding(UWorld* World, APlayerController* PC)
		{
			if (World->GetNetMode() == NM_ListenServer && !PrepareWorldFixture(World, PC)) return false;
			if (!WorldBinding.IsValid())
			{
				if (AimSince) return Fail(TEXT("TK09 lost world binding"));
				for (TActorIterator<ALomTKJellyPickupBody> It(World); It; ++It)
				{
					AActor* Actor = It->GetExternalPickup();
					if (!It->IsWorldPickup() || !It->IsAvailableForGrip() || !IsValid(Actor)) continue;
					if (It->HasAuthority() ? Actor != WorldFixture.Get()
						: !IsValid(Actor->GetInstigator()) || Actor->GetInstigator()->IsLocallyControlled()) continue;
					if (WorldBinding.IsValid()) return Fail(TEXT("TK09 ambiguous fixture binding"));
					WorldBinding = *It;
					WorldFixture = Actor;
				}
			}
			if (WorldBinding.IsValid() && (!WorldFixture.IsValid() || WorldFixture->GetOwner()
				|| WorldBinding->GetExternalPickup() != WorldFixture.Get()
				|| WorldBinding->GetMesh() != WorldFixture->GetRootComponent()))
				return Fail(TEXT("TK09 pickup lost, replaced or owned"));
			return true;
		}

		void SendMouse(bool bPress)
		{
			APlayerController* PC = Controller.Get();
			UGameViewportClient* Viewport = PC && PC->GetWorld() ? PC->GetWorld()->GetGameViewport() : nullptr;
			if (!Viewport || !Viewport->Viewport) return;
			const FInputKeyEventArgs Args(Viewport->Viewport, IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(),
				EKeys::LeftMouseButton, bPress ? IE_Pressed : IE_Released, bPress ? 1.f : 0.f, false, FPlatformTime::Cycles64());
			const bool bHandled = PC->InputKey(Args);
			bDown = bPress;
			// The key is processed by Enhanced Input on its next input pass. A handled key is not proof of a grip.
			UE_LOG(LogTemp, Display, TEXT("TK05 packaged net=%d LMB=%s handled=%d"),
				int32(PC->GetNetMode()), bPress ? TEXT("pressed") : TEXT("released"), bHandled);
		}

		void StopObserving()
		{
			if (bDown) SendMouse(false);
			if (ObservedASC.IsValid()) ObservedASC->AbilityActivatedCallbacks.Remove(ActivationHandle);
			ActivationHandle.Reset();
		}

		bool Fail(const TCHAR* Reason)
		{
			UE_LOG(LogTemp, Error, TEXT("JellyTK packaged FAIL TK05 %s down=%d confirmed=%d lift=%.1f pilotGA=%d legacyGA=%d"),
				Reason, bDown, bConfirmed, LiftCm, Activations->Pilot, Activations->Legacy);
			StopObserving();
			FPlatformMisc::RequestExit(false);
			return false;
		}

		// The motion trial reproduces a single remote player carrying one pickup.
		// The listen host only measures the authoritative body and waits for release.
		bool ObserveHost(double Now, APlayerController* PC, ALomTelekinesisBody& Body)
		{
			const FVector Pos = Body.GetMesh()->Bounds.Origin;
			if (!Controller.IsValid())
			{
				Controller = PC;
				Rest = Pos;
			}
			if (Body.GetGripCount() > 1) return Fail(TEXT("expected a single remote grip"));
			if (Body.GetGripCount() == 1)
			{
				if (!bConfirmed)
				{
					Deadline = Now + 15.;
					GripAt = Now;
					Rest = Pos;
				}
				bConfirmed = true;
				LiftCm = FMath::Max(LiftCm, Pos.Z - Rest.Z);
				if (LiftCm > 50. && Body.GetLastForceCount() == 1)
				{
					if (!LiftAt)
					{
						LiftAt = Now;
						UE_LOG(LogTemp, Display, TEXT("TK07 rise item=%s secondsTo50=%.3f kg=%.2f linear=%.2f angular=%.2f"),
							*Item.ToString(), LiftAt - GripAt, Body.GetMesh()->GetMass(),
							Body.GetMesh()->GetLinearDamping(), Body.GetMesh()->GetAngularDamping());
					}
					Motion.Sample(Now, Body);
				}
			}
			else if (bConfirmed && !Body.GetLastForceCount())
			{
				if (!Motion.Report(PC->GetNetMode(), Item, AimAmplitudeCm)) return Fail(TEXT("host motion or frame rate outside test range"));
				UE_LOG(LogTemp, Display, TEXT("JellyTK packaged PASS net=%d grips=1 lift=%.1f item=%s TK07 remoteOnly=1 finalGrips=0"),
					int32(PC->GetNetMode()), LiftCm, *Item.ToString());
				PassedAt = Now;
			}
			return true;
		}

		bool Tick(float)
		{
			const double Now = FPlatformTime::Seconds();
			if (PassedAt > 0.)
			{
				// Let the client close first. Simultaneous exits can report a lost host after both passed.
				const double ExitDelay = Controller.IsValid() && Controller->HasAuthority() ? 4. : 2.;
				if (Now < PassedAt + ExitDelay) return true;
				FPlatformMisc::RequestExit(false);
				return false;
			}
			if (Now >= Deadline) return Fail(ReleasedAt ? TEXT("release timeout") : bDown ? TEXT("grip/lift timeout") : TEXT("setup timeout"));
			if (Activations->Legacy || Activations->Pilot > 1) return Fail(TEXT("unexpected ability activation"));
			if (!GEngine) return true;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* World = Context.World();
				if (bWorldSmoke)
				{
					if (!ULomJellyTKPilot::IsWorldEnabled(World) || !World->HasBegunPlay()
						|| (World->GetNetMode() != NM_ListenServer && World->GetNetMode() != NM_Client)
						|| World->GetPackage()->GetName() != TEXT("/Game/AllienTookMyStaff/Maps/ExampleSceneUFO")) continue;
				}
				else if (!ULomJellyTKPilot::IsPilotAllowed(World) || !World->HasBegunPlay()) continue;
				APlayerController* PC = World->GetFirstPlayerController();
				APawn* Pawn = PC && PC->IsLocalController() ? PC->GetPawn() : nullptr;
				auto* Pilot = Pawn ? Pawn->FindComponentByClass<ULomJellyTKPilot>() : nullptr;
				if (!Pilot || !Pilot->HasPilotAbility()) continue;
				if (bWorldSmoke)
				{
					if (!Pilot->UsesWorldTargets()) return Fail(TEXT("TK09 fixture entered pilot mode"));
					if (!FindWorldBinding(World, PC)) return false;
				}
				auto* Body = bWorldSmoke ? WorldBinding.Get() : Pilot->GetPilotBody();
				if (!Body || Body->IsExternalPickup() != bPickup
					|| Body->GetMinGrabbers() != (bPickup ? 1 : 2) || !IsValid(Body->GetMesh())) continue;
				if (bPickup && Body->GetMesh()->GetOwner() == Body) continue;
				if (bMotion && World->GetNetMode() == NM_ListenServer) return ObserveHost(Now, PC, *Body);
				const int32 Needed = bMotion ? 1 : 2;
				if (ActivationHandle.IsValid() && (Controller.Get() != PC || !ObservedASC.IsValid()))
					return Fail(TEXT("controller or ASC changed"));
				if (ReleasedAt > 0.)
				{
					// Wait for both release RPCs and their replicated result, including the other process.
					if (Now - ReleasedAt < 0.2 || bDown || PC->IsInputKeyDown(EKeys::LeftMouseButton)
						|| Pilot->IsGripConfirmed() || Pilot->GetLocalBody() || Pilot->IsPilotAbilityActive()
						|| Body->GetGripCount() || (Body->HasAuthority() && Body->GetLastForceCount())) return true;
					if (Body->IsShowingVisualMesh() || !Body->GetMesh()->IsVisible())
						return Fail(TEXT("visual state did not reset after release"));
					if (Activations->Pilot != 1) return Fail(TEXT("expected exactly one pilot activation"));
					if (bWorldSmoke)
					{
						const auto* Grant = ObservedASC->FindAbilitySpecFromHandle(OriginalGrant);
						if (!Grant || !Pilot->OwnsGrant(OriginalGrant) || Grant->IsActive() || Grant->InputPressed
							|| Body->IsActorTickEnabled() || !WorldFixture.IsValid() || WorldFixture->GetOwner())
							return Fail(TEXT("TK09 fixture, idle state or GMD grant changed after release"));
						UE_LOG(LogTemp, Display, TEXT("TK09 WorldSmoke PASS net=%d ownerUnchanged=1 gmdPreserved=1 pickupSurvived=1 idleTick=0"),
							int32(World->GetNetMode()));
					}
					StopObserving();
					UE_LOG(LogTemp, Display, TEXT("JellyTK packaged PASS net=%d grips=%d lift=%.1f item=%s TK07 LMB released=1 finalGrips=0 active=0 pilotGA=1 legacyGA=0"),
						int32(World->GetNetMode()), Needed, LiftCm, bPickup ? *Item.ToString() : TEXT("beam"));
					PassedAt = Now;
					return true;
				}
				FVector Eye;
				FRotator View;
				PC->GetPlayerViewPoint(Eye, View);
				const FVector Axis = Body->GetActorRightVector();
				const FVector Pos = Body->GetMesh()->Bounds.Origin;
				const bool bHasGrip = Pilot->IsGripConfirmed() && Pilot->GetLocalBody() == Body && Pilot->IsPilotAbilityActive();
				const bool bReady = bHasGrip && Body->GetGripCount() == Needed;
				// Once the first player has the light item, do not chase its own motion while waiting for player two.
				const double Side = bMotion && LiftAt ? AimAmplitudeCm * FMath::Sin((Now - LiftAt) * PI) : 0.;
				const FVector Center = bReady ? Rest + FVector(0., Side, 130.) : bHasGrip ? Rest : Pos;
				const double Offset = bPickup ? 0. : FMath::Clamp(FVector::DotProduct(Eye - Center, Axis), -64., 64.);
				const FRotator Error = ((Center + Axis * Offset - Eye).Rotation() - View).GetNormalized();
				const FRotator Control = PC->GetControlRotation();
				PC->SetControlRotation(FRotator(Control.Pitch + Error.Pitch, Control.Yaw + Error.Yaw, Control.Roll).GetNormalized());
				if (!bDown)
				{
					auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Pawn, true);
					if (!IsValid(ASC) || !World->GetGameViewport() || !World->GetGameViewport()->Viewport) continue;
					if (AimSince == 0.) AimSince = Now;
					if (Now - AimSince < 1.) continue;
					if (Pilot->IsPilotAbilityActive() || PC->IsInputKeyDown(EKeys::LeftMouseButton))
						return Fail(TEXT("input or ability already active"));
					if (bWorldSmoke)
					{
						FHitResult Hit;
						if (Pilot->TraceBody(Hit) != Body) continue;
						const auto* Grant = ULomGameplayAbility_Telekinesis::FindUniqueGrant(ASC);
						if (!Grant || !Pilot->OwnsGrant(Grant->Handle) || Grant->InputPressed)
							return Fail(TEXT("TK09 missing original lobby TK grant"));
						OriginalGrant = Grant->Handle;
					}
					Controller = PC;
					ObservedASC = ASC;
					ActivationHandle = ASC->AbilityActivatedCallbacks.AddLambda([Counts = Activations](UGameplayAbility* Ability)
					{
						if (!Ability) return;
						if (Ability->IsA<ULomGameplayAbility_Telekinesis>()) ++Counts->Pilot;
						if (Ability->GetClass()->GetFName() == TEXT("GA_J_Telekinetic_C")) ++Counts->Legacy;
					});
					Rest = Pos;
					Deadline = Now + 12.;
					UE_LOG(LogTemp, Display, TEXT("TK05 packaged net=%d camera=%s target=%s aimError=%s"),
						int32(World->GetNetMode()), *Eye.ToString(), *Pos.ToString(), *Error.ToString());
					SendMouse(true);
					if (!bDown) return Fail(TEXT("input viewport missing"));
					return true;
				}
				if (!bConfirmed && bHasGrip)
				{
					bConfirmed = true;
					UE_LOG(LogTemp, Display, TEXT("TK05 packaged net=%d GAS active=1 confirmed=1 grips=%d"),
						int32(World->GetNetMode()), Body->GetGripCount());
				}
				if (bConfirmed && !bHasGrip) return Fail(TEXT("grip ended before release"));
				if (!LiftAt && bReady && Pos.Z - Rest.Z > 50. && (!Body->HasAuthority() || Body->GetLastForceCount() == 2))
				{
					LiftAt = Now;
					LiftCm = Pos.Z - Rest.Z;
					UE_LOG(LogTemp, Display, TEXT("TK06 packaged net=%d grips=%d lift=%.1f"), int32(World->GetNetMode()), Needed, LiftCm);
				}
				// Skip initial lift transients. Sweep through three full cycles before key-up.
				if (bMotion && LiftAt && Now - LiftAt >= 0.5)
				{
					if (!bReady) return Fail(TEXT("single grip lost during sweep"));
					Motion.Sample(Now, *Body);
				}
				if (LiftAt && Now - LiftAt >= (bMotion ? 6. : 1.))
				{
					if (bMotion && !Motion.Report(World->GetNetMode(), Item, AimAmplitudeCm)) return Fail(TEXT("client visual motion check"));
					SendMouse(false);
					if (bDown) return Fail(TEXT("release viewport missing"));
					ReleasedAt = Now;
					Deadline = Now + 5.;
				}
				return true;
			}
			return true;
		}
	};

	static FDelayedAutoRegisterHelper Register(EDelayedRegisterRunPhase::EndOfEngineInit, []()
	{
		// TK09 can use the local frame cap without installing or driving the TK08 pilot.
		const bool bPilot = FParse::Param(FCommandLine::Get(), TEXT("JellyTKPilot"));
		const bool bSmoke = bPilot ? FParse::Param(FCommandLine::Get(), TEXT("JellyTKSmoke"))
			: FParse::Param(FCommandLine::Get(), TEXT("JellyTKWorldSmoke"))
				&& !FParse::Param(FCommandLine::Get(), TEXT("JellyTKLegacy"));
		const bool bLowHost = bSmoke && FParse::Param(FCommandLine::Get(), TEXT("JellyTKAutoStart"))
			&& FParse::Param(FCommandLine::Get(), TEXT("JellyTKLowFPS"));
		// Local two-window tests share a GPU. Scope both overrides to this Development
		// process. Keep real wall-clock steps even when deliberately starving the host.
		if (bSmoke || FParse::Param(FCommandLine::Get(), TEXT("JellyTKLocal")))
		{
			auto* Idle = IConsoleManager::Get().FindConsoleVariable(TEXT("t.IdleWhenNotForeground"));
			auto* Limit = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));
			if (Idle) Idle->Set(0, ECVF_SetByConsole);
			int32 Cap = 60;
			if (FParse::Value(FCommandLine::Get(), TEXT("JellyTKHostFPS="), Cap)
				&& Cap != 30 && Cap != 40 && Cap != 60) Cap = 60;
			if (Limit) Limit->Set(bLowHost ? 12.f : float(Cap), ECVF_SetByConsole);
			UE_LOG(LogTemp, Display, TEXT("TK06 local idle=%d cap=%.0f smoke=%d"),
				Idle ? Idle->GetInt() : -1, Limit ? Limit->GetFloat() : -1.f, bSmoke);
		}
		if (!bSmoke) return;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Run = FSmoke()](float Delta) mutable { return Run.Tick(Delta); }), 0.f);
	});
}
#endif
