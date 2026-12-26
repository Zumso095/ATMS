#include "Telekinesis/LomTelekinesisBody.h"
#include "Telekinesis/LomTelekinesisComponent.h"
#include "Telekinesis/LomTKBeamComponent.h"
#include "Telekinesis/LomTKCarryRules.h"
#include "Telekinesis/LomTKCollision.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogLomTKBody, Log, All);

namespace LomTKBody
{
	constexpr float VisualTauMs = 25.f;
	constexpr double PickupVisualTauMs = 45.;
	constexpr float VisualVelocityWeight = 1.f;
#if WITH_DEV_AUTOMATION_TESTS
	static TAutoConsoleVariable<float> TrialTau(TEXT("Lom.TK01.VisualMs"), VisualTauMs,
		TEXT("Time constant for client-side correction smoothing in milliseconds (1..100)."));
	static TAutoConsoleVariable<float> TrialWeight(TEXT("Lom.TK01.VelocityWeight"), VisualVelocityWeight,
		TEXT("Fraction of one frame of simulated motion applied before smoothing (0..1)."));

	// Apply only to the freshly spawned trial beam. Never change the class default or the cube.
	bool SetTrialRate(ALomTelekinesisBody& Beam, int32 Hz)
	{
		if (!Beam.HasAuthority() || Beam.IsPredictive() || Beam.GetMinGrabbers() != 2
			|| (Hz != 30 && Hz != 60)) return false;
		Beam.SetNetUpdateFrequency(static_cast<float>(Hz));
		return Beam.GetNetUpdateFrequency() == Hz;
	}
#endif

	constexpr double GripTimeout = 0.35;
	constexpr double MaxReachCm = 700.0;
	constexpr double MaxVisualOffsetCm = 11.;
	constexpr double VisualResetCm = 50.;
	// Lead over the delayed replica at which the pull back becomes noticeable.
	constexpr double VisualLeadCm = 10.;
	constexpr float ReleaseBlendSeconds = 0.25f;
	static TAutoConsoleVariable<int32> SoftSpring(TEXT("Lom.TK.SoftSpring"), 0,
		TEXT("1: soft carrying spring that keeps the item's orientation. Read by the server when an item is first grabbed."));
	static TAutoConsoleVariable<float> WeightFeel(TEXT("Lom.TK.WeightFeel"), 1.f,
		TEXT("0..1: how much slower a heavy item follows. Above 0 the strength of the holders adds up and any item can be lifted alone. ")
		TEXT("0: old response, one player per 40 kg. Carts are not affected. Read by the server when an item is first grabbed."));

	static TAutoConsoleVariable<int32> PointPull(TEXT("Lom.TK.PointPull"), 1,
		TEXT("1: items hang and swing from the point where they are held. Takes priority over the centred hold of Lom.TK.SoftSpring. 0: they float as a whole. ")
		TEXT("Read by the server for all players, change it with the tkpoint cheat."));

	// Chaos integrates the torque and handles contacts. Limit the target speed
	// and acceleration separately, including when a packet covers several frames.
	FVector TurnAcceleration(const FVector& ErrorRadians, const FVector& Spin, float Scale, float Step)
	{
		if (Step <= 0.f || Scale <= 0.f) return FVector::ZeroVector;
		const FVector Rate = (ErrorRadians * FMath::Min(12. * Scale, .65 / Step))
			.GetClampedToMaxSize(FMath::DegreesToRadians(240.) * Scale);
		return ((Rate - Spin) * FMath::Min(36., 1. / Step))
			.GetClampedToMaxSize(FMath::DegreesToRadians(7200.) * Scale);
	}

	bool CanReach(const APawn* Pawn, const FVector& Anchor)
	{
		return IsValid(Pawn) && IsValid(Pawn->GetController())
			&& FVector::DistSquared(Pawn->GetPawnViewLocation(), Anchor) <= FMath::Square(MaxReachCm);
	}
}

ALomTelekinesisBody::ALomTelekinesisBody()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	bReplicates = true;
	SetReplicateMovement(true);
	SetNetUpdateFrequency(30.f);

	Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	SetRootComponent(Mesh);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Paint(
		TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	Mesh->SetStaticMesh(Cube.Object);
	Mesh->SetMaterial(0, Paint.Object);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetCollisionProfileName(TEXT("PhysicsActor"));
	Mesh->SetUseCCD(true);
	Mesh->SetSimulatePhysics(true);
}

void ALomTelekinesisBody::DisableTrialRoot()
{
	auto* Root = CastChecked<UStaticMeshComponent>(GetRootComponent());
	Root->SetSimulatePhysics(false);
	Root->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Root->SetVisibility(false);
}

bool ALomTelekinesisBody::UsesTK10() const
{
#if UE_BUILD_DEVELOPMENT
	static const bool bTK09Baseline = FParse::Param(FCommandLine::Get(), TEXT("JellyTK09Baseline"));
	if (bTK09Baseline) return false;
#endif
	return Trial.bExternalPickup;
}

bool ALomTelekinesisBody::UsesTK11() const
{
#if UE_BUILD_DEVELOPMENT
	static const bool bBaseline = FParse::Param(FCommandLine::Get(), TEXT("JellyTK10Baseline"));
	if (bBaseline) return false;
#endif
	return UsesTK10();
}

bool FLomTKPhysicsProfile::IsValid() const
{
	return FMath::IsFinite(MassKg) && MassKg > 0.f
		&& FMath::IsFinite(LinearDamping) && LinearDamping >= 0.f
		&& FMath::IsFinite(AngularDamping) && AngularDamping >= 0.f;
}

UStaticMeshComponent* ALomTelekinesisBody::PrepareExternalMesh(AActor* Actor)
{
	auto* Root = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
	return Actor->HasActorBegunPlay() && Actor->GetIsReplicated() && Actor->IsReplicatingMovement()
		&& IsValid(Root) && Root->IsRegistered() && Root->GetStaticMesh() && Root->IsSimulatingPhysics()
		? Root : nullptr;
}

bool ALomTelekinesisBody::BindExternalPickup(AActor* Pickup, const FLomTKPhysicsProfile& Rest,
	const FLomTKPhysicsProfile& Held, bool bWorldPickup)
{
	if (!HasAuthority() || IsActorInitialized() || !IsValid(Pickup) || Pickup->GetWorld() != GetWorld()
		|| Pickup == this || Trial.bExternalPickup || !Rest.IsValid() || !Held.IsValid()) return false;

	Trial.bExternalPickup = true;
	Trial.bWorldPickup = bWorldPickup;
	Trial.Rest = Rest;
	Trial.Held = Held;
	SetReplicateMovement(false);
	if (!bWorldPickup)
	{
		bAlwaysRelevant = true;
		Pickup->bAlwaysRelevant = true;
	}
	DisableTrialRoot();
	ExternalPickup = Pickup;
	Pickup->OnEndPlay.AddDynamic(this, &ThisClass::OnPickupEndPlay);
	return true;
}

bool ALomTelekinesisBody::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
	// The invisible root stays at the spawn point even when the actual pickup travels.
	return Trial.bWorldPickup && IsValid(ExternalPickup)
		? ExternalPickup->IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation)
		: Super::IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation);
}

void ALomTelekinesisBody::OnPickupEndPlay(AActor* Actor, EEndPlayReason::Type Reason)
{
	if (IsActorBeingDestroyed() || !GetWorld() || GetWorld()->bIsTearingDown) return;
	if (HasAuthority())
	{
		if (ExternalPickup == Actor) Destroy();
	}
	else if (Trial.bWorldPickup && (ExternalPickup == Actor || (IsValid(Mesh) && Mesh->GetOwner() == Actor)))
	{
		// The pickup channel can close first. Its NetGUID can resolve to a new actor
		// while this body is still relevant. Keep the replicated pointer owned by UE.
		ResetClientPickup();
	}
}

void ALomTelekinesisBody::ResetClientPickup()
{
	// The same grip may outlive the pickup channel. Keep the confirmed identity
	// on this body, but never reuse the old mesh's motion on a new replica.
	StopLocalPrediction();
	LocalResponse.QuietSeconds = 0.f;
	Smoother.Reset();
	SyncClientSupport(false);
	SetHeldPhysics(false);
	if (IsValid(Mesh) && Mesh != GetRootComponent() && IsValid(Mesh->GetOwner()))
		Mesh->GetOwner()->OnEndPlay.RemoveDynamic(this, &ThisClass::OnPickupEndPlay);
	HideVisualMesh();
	ReleaseExternalMesh();
	Mesh = CastChecked<UStaticMeshComponent>(GetRootComponent());
	bHeldPhysics = false;
	BindDeadline = 0.;
	SetActorTickEnabled(false);
}

void ALomTelekinesisBody::EndPlay(const EEndPlayReason::Type Reason)
{
	LocalResponse = {};
	ConfirmedRevision = 0;
	SyncClientSupport(false);
	SetHeldPhysics(false);
	HideVisualMesh();
	if (Trial.bWorldPickup) ReleaseExternalMesh();
	if (IsValid(ExternalPickup))
	{
		ExternalPickup->OnEndPlay.RemoveDynamic(this, &ThisClass::OnPickupEndPlay);
		if (HasAuthority() && !Trial.bWorldPickup && Reason == EEndPlayReason::Destroyed && !ExternalPickup->IsActorBeingDestroyed())
			ExternalPickup->Destroy();
	}
	Super::EndPlay(Reason);
}

ALomTelekinesisBody* ALomTelekinesisBody::ResolveHit(const FHitResult& Hit)
{
	AActor* Actor = Hit.GetActor();
	if (!IsValid(Actor)) return nullptr;
	if (auto* Body = Cast<ALomTelekinesisBody>(Actor))
		return !Body->IsExternalPickup() && Hit.GetComponent() == Body->Mesh ? Body : nullptr;
	if (!Actor->GetIsReplicated() || !Hit.GetComponent()) return nullptr;
	// Do not trust the client or a Blueprint tag to nominate a different physics body.
	for (TActorIterator<ALomTelekinesisBody> It(Actor->GetWorld()); It; ++It)
	{
		if (It->MatchesHit(Hit)) return *It;
	}
	return nullptr;
}

bool ALomTelekinesisBody::MatchesHit(const FHitResult& Hit) const
{
	return ExternalPickup == Hit.GetActor() && Mesh == Hit.GetComponent();
}

const AActor* ALomTelekinesisBody::GetHeldActor() const
{
	return IsExternalPickup() && IsValid(Mesh) ? Mesh->GetOwner() : nullptr;
}

const UPrimitiveComponent* ALomTelekinesisBody::GetTargetComponent() const
{
	return Mesh;
}

FVector ALomTelekinesisBody::ToGripSpace(const FVector& World) const
{
	return Mesh->GetComponentTransform().InverseTransformPosition(World);
}

void ALomTelekinesisBody::ConfigureTrial(bool bHeavy, bool bPredictive)
{
	check(HasAuthority() && !IsActorInitialized());
	Trial.DimensionsCm = bHeavy ? FVector(30, 300, 30) : FVector(50);
	Trial.MassKg = bHeavy ? 80.f : 15.f;
	MinGrabbers = LomTKCarryRules::RequiredGrabbers(Trial.MassKg);
	Trial.bPredictive = bPredictive;
}

void ALomTelekinesisBody::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	// Initial replicated roles may not be available yet. Server forces stay in PrePhysics.
	if (GetNetMode() == NM_Client)
	{
		PrimaryActorTick.TickGroup = TG_PostPhysics;
	}
	ApplyTrial();
}

void ALomTelekinesisBody::BeginPlay()
{
	Super::BeginPlay();
	if (Trial.bExternalPickup) ApplyTrial();
	// Initial anchor replication can precede BeginPlay for a late joiner.
	RefreshVisualMesh();
}

void ALomTelekinesisBody::ApplyTrial()
{
	if (Trial.bExternalPickup)
	{
		DisableTrialRoot();
		if (Trial.bWorldPickup && !HasAuthority() && Mesh != GetRootComponent()
			&& (!IsValid(Mesh) || !IsValid(ExternalPickup) || Mesh->GetOwner() != ExternalPickup))
			ResetClientPickup();
		if (Mesh != GetRootComponent() || !HasActorBegunPlay()) return;
		// OnRep will restart binding once the world actor reference resolves.
		if (Trial.bWorldPickup && !HasAuthority() && !IsValid(ExternalPickup)) return;
		// Item mesh streaming and actor references may complete in either order.
		if (auto* Physical = IsValid(ExternalPickup) ? PrepareExternalMesh(ExternalPickup) : nullptr)
		{
			Mesh = Physical;
			if (Trial.bWorldPickup && !HasAuthority())
				ExternalPickup->OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnPickupEndPlay);
			// A level item may already have a local mass modifier (for example inside a cart).
			SetHeldPhysics(PresentationCount() >= MinGrabbers, !Trial.bWorldPickup);
			SyncClientSupport(bHeldPhysics);
			BindDeadline = 0.;
			SetActorTickEnabled(false);
			RefreshCarryRequirements();
			// A late joiner can already have the grip list before the pickup finishes streaming.
			RefreshVisualMesh();
			RefreshGripEffects();
			UE_LOG(LogLomTKBody, Log, TEXT("TK07 pickup bound %s mesh=%s mass=%.2f min=%d net=%d"),
				*GetNameSafe(ExternalPickup), *GetNameSafe(Mesh->GetStaticMesh()), Mesh->GetMass(), MinGrabbers, int32(GetNetMode()));
			return;
		}
		if (!BindDeadline) BindDeadline = GetWorld()->GetTimeSeconds() + 8.;
		SetActorTickEnabled(true);
		return;
	}
	// The engine cube has 100 cm sides. FinishSpawning supplies a unit-scale transform.
	Mesh->SetWorldScale3D(Trial.DimensionsCm / 100.0);
	Mesh->SetMassOverrideInKg(NAME_None, Trial.MassKg);
	RefreshCarryRequirements();
	if (GetNetMode() != NM_DedicatedServer)
	{
		Mesh->SetVectorParameterValueOnMaterials(TEXT("Color"), MinGrabbers > 1
			? FVector(0.93, 0.28, 0.045) : FVector(0.045, 0.42, 0.87));
	}
	SetPhysicsReplicationMode(Trial.bPredictive
		? EPhysicsReplicationMode::PredictiveInterpolation : EPhysicsReplicationMode::Default);
	if (HasActorBegunPlay()) RefreshVisualMesh();
}

void ALomTelekinesisBody::SetVisualSmoothingEnabled(bool bEnabled)
{
	if (GetNetMode() != NM_Client || bVisualSmoothingEnabled == bEnabled) return;
	bVisualSmoothingEnabled = bEnabled;
	RefreshVisualMesh();
}

bool ALomTelekinesisBody::IsVisualSmoothingEnabled() const
{
	return GetNetMode() == NM_Client && bVisualSmoothingEnabled;
}

bool ALomTelekinesisBody::IsShowingVisualMesh() const
{
	return bShowingVisualMesh && IsValid(VisualMesh) && VisualMesh->IsRegistered() && VisualMesh->IsVisible()
		&& !IsHidden() && IsValid(Mesh) && Mesh->IsRegistered() && !Mesh->IsVisible()
		&& (!Trial.bExternalPickup || (IsValid(ExternalPickup) && !ExternalPickup->IsHidden()));
}

FTransform ALomTelekinesisBody::GetVisualTransform() const
{
	if (!IsValid(Mesh)) return GetActorTransform();
	return (IsShowingVisualMesh() ? VisualMesh : Mesh)->GetComponentTransform();
}

FVector ALomTelekinesisBody::GetVisualGripLocation(int32 Index) const
{
	const FTransform Display = GetVisualTransform();
	return LocalAnchors.IsValidIndex(Index)
		? Display.TransformPosition(LocalAnchors[Index]) : Display.GetLocation();
}

void ALomTelekinesisBody::HideVisualMesh()
{
	if (!bShowingVisualMesh) return;
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
	if (bCompareMotion)
	{
		UE_LOG(LogLomTKBody, Display, TEXT("TK08 limits display=%d reference=%d obstructed=%d"),
			LimitedFrames, ReferenceLimitedFrames, ObstructedFrames);
		bCompareMotion = false;
	}
#endif
	if (IsValid(VisualMesh)) VisualMesh->SetVisibility(false, false);
	if (IsValid(Mesh)) Mesh->SetVisibility(bWasMeshVisible, false);
	bShowingVisualMesh = false;
	DisplayOffset = FVector::ZeroVector;
	DisplayTurn = FQuat::Identity;
	ReleaseSeconds = 0.f;
}

void ALomTelekinesisBody::SyncPickupAppearance()
{
	// The Blueprint still owns material changes and outline state while its physical mesh is hidden.
	for (int32 Index = 0; Index < Mesh->GetNumMaterials(); ++Index)
	{
		UMaterialInterface* Material = Mesh->GetMaterial(Index);
		if (VisualMesh->GetMaterial(Index) != Material) VisualMesh->SetMaterial(Index, Material);
	}
	if (VisualMesh->CustomDepthStencilValue != Mesh->CustomDepthStencilValue)
		VisualMesh->SetCustomDepthStencilValue(Mesh->CustomDepthStencilValue);
	if (VisualMesh->bRenderCustomDepth != Mesh->bRenderCustomDepth)
		VisualMesh->SetRenderCustomDepth(Mesh->bRenderCustomDepth);
}

void ALomTelekinesisBody::SetHeldPhysics(bool bHeld, bool bForce)
{
	if (!Trial.bExternalPickup || (!bForce && bHeldPhysics == bHeld)
		|| !IsValid(Mesh) || Mesh == GetRootComponent() || !Mesh->IsRegistered()) return;

	const FLomTKPhysicsProfile& Profile = bHeld ? Trial.Held : Trial.Rest;
	Mesh->SetMassOverrideInKg(NAME_None, Profile.MassKg);
	Mesh->SetLinearDamping(Profile.LinearDamping);
	Mesh->SetAngularDamping(bHeld ? HeldAngularDamping() : Profile.AngularDamping);
	bHeldPhysics = bHeld;
	OnHeldPhysicsChanged(bHeld);
	UE_LOG(LogLomTKBody, Display, TEXT("TK07 physics net=%d mesh=%s held=%d kg=%.2f linear=%.2f angular=%.2f grips=%d min=%d"),
		int32(GetNetMode()), *GetNameSafe(Mesh->GetStaticMesh()), bHeld, Mesh->GetMass(),
		Mesh->GetLinearDamping(), Mesh->GetAngularDamping(), PresentationCount(), MinGrabbers);
}

void ALomTelekinesisBody::SetPointPull(bool bEnabled)
{
	// Every held body picks this up on its next server tick.
	LomTKBody::PointPull->Set(bEnabled ? 1 : 0, ECVF_SetByConsole);
}

void ALomTelekinesisBody::RefreshPointPull()
{
	const bool bEnabled = UsesTK10() && !bCanRoll && LomTKBody::PointPull.GetValueOnGameThread() != 0;
	if (!HasAuthority() || bEnabled == bPointPull) return;
	FlushNetDormancy();
	bPointPull = bEnabled;
	OnRep_PointPull();
	ForceNetUpdate();
}

void ALomTelekinesisBody::OnRep_PointPull()
{
	if (bHeldPhysics && IsValid(Mesh) && Mesh != GetRootComponent() && Mesh->IsRegistered())
		Mesh->SetAngularDamping(HeldAngularDamping());
}

float ALomTelekinesisBody::HeldAngularDamping() const
{
	return HangsFromGrips() ? FMath::Min(Trial.Held.AngularDamping, LomTKCarryRules::HangingAngularDamping) : Trial.Held.AngularDamping;
}

LomTKCarryRules::FHangingGrip ALomTelekinesisBody::HangAt(const FVector& Anchor, float DeltaSeconds) const
{
	const FBodyInstance* Body = Mesh->GetBodyInstance();
	if (!Body || !Body->IsValidBodyInstance()) return {};
	const FTransform Principal = Body->GetMassSpaceToWorldSpace();
	return LomTKCarryRules::MakeHangingGrip(Principal.InverseTransformVectorNoScale(Anchor - Principal.GetLocation()),
		Body->GetBodyInertiaTensor(), Mesh->GetMass(), GetWorld()->GetGravityZ(), DeltaSeconds);
}

void ALomTelekinesisBody::SwingReplica(float DeltaSeconds)
{
	// The supported replica has no gravity. The server's support acts at the grips, so what
	// remains of the two is a pure torque that swings the centre of mass below them.
	const int32 Count = LocalAnchors.Num();
	if (!HangsFromGrips() || bTurning || !Count || Count != PresentationCount() || !IsValid(Mesh)
		|| SupportedReplica.Get() != Mesh || !Mesh->IsSimulatingPhysics()
		|| DeltaSeconds <= 0.f || DeltaSeconds >= 0.1f) return;
	const FVector Center = Mesh->GetCenterOfMass();
	const FVector Support(0., 0., Mesh->GetMass() * FMath::Abs(GetWorld()->GetGravityZ()) / Count);
	FVector Torque = FVector::ZeroVector;
	for (const FVector& Local : LocalAnchors)
	{
		const FVector Anchor = Mesh->GetComponentTransform().TransformPosition(Local);
		Torque += FVector::CrossProduct(Anchor - Center, Support * HangAt(Anchor, DeltaSeconds).Share);
	}
	// Let an item that already hangs still go to sleep.
	if (Torque.Size() > 0.5 * Mesh->GetInertiaTensor(NAME_None).GetMin()) Mesh->AddTorqueInRadians(Torque);
}

int32 ALomTelekinesisBody::LiftRequirement() const
{
	// The replicated held profile comes directly from TKMass. Do not use the
	// current Chaos mass, which may still be the resting or a contained mass.
	if (!bCanRoll) return MinGrabbers;
	return Trial.Held.MassKg <= LomTKCarryRules::CapacityKgPerPlayer ? 1 : 2;
}

float ALomTelekinesisBody::GripForceLimit(float MassKg, int32 Count) const
{
	if (Count <= 0) return MaxForcePerGrip;
	// The strength of a player is limited in MakePullResponse. This budget must only leave room for
	// gravity, that pull and the compensated mesh drag of an item far above the old capacity.
	if (WeightFeel > 0.f) return FMath::Max(MaxForcePerGrip, 9000.f * MassKg / Count);
	if (!bCanRoll) return MaxForcePerGrip;
	// Keep the standard budget for lighter bodies. A heavier pair needs room
	// for the spring after supporting gravity. Solo drag must stay below lift.
	const float WeightShare = MassKg * FMath::Abs(GetWorld()->GetGravityZ()) / Count;
	return FMath::Max(MaxForcePerGrip, WeightShare * (Count < LiftRequirement() ? 0.8f : 1.4f));
}

void ALomTelekinesisBody::SyncClientSupport(bool bHeld)
{
	// Predictive interpolation simulates gravity between snapshots but never receives
	// the server's support force. Only mirror its net effect when it cancels gravity in full.
	const int32 Count = PresentationCount();
	bool bSupported = bHeld && GetNetMode() == NM_Client && UsesTK10()
		&& IsValid(Mesh) && Mesh != GetRootComponent() && Mesh->IsRegistered() && Count >= LiftRequirement();
	if (bSupported)
	{
		const float Mass = Mesh->GetMass();
		bSupported = Mass * FMath::Abs(GetWorld()->GetGravityZ()) <= GripForceLimit(Mass, Count) * Count;
	}
	if (auto* Previous = SupportedReplica.Get(); Previous && (!bSupported || Previous != Mesh))
	{
		Previous->SetEnableGravity(true);
		SupportedReplica.Reset();
	}
	if (bSupported && Mesh->IsGravityEnabled())
	{
		SupportedReplica = Mesh;
		Mesh->SetEnableGravity(false);
	}
}

int32 ALomTelekinesisBody::PresentationCount() const
{
	return LomTKInput::IsNewerRevision(ConfirmedRevision, GripRevision) ? ConfirmedCount : LocalAnchors.Num();
}

void ALomTelekinesisBody::ReceiveGripCount(uint32 Revision, int32 Count)
{
	if (GetNetMode() != NM_Client || !UsesTK11() || !LomTKInput::IsNewerRevision(Revision, GripRevision)
		|| !LomTKInput::IsNewerRevision(Revision, ConfirmedRevision)) return;
	ConfirmedRevision = Revision;
	ConfirmedCount = Count;
	RefreshGripPresentation();
}

void ALomTelekinesisBody::ConfirmLocalGrip(APawn* Pawn, uint32 Id, uint32 Revision, int32 Count, const FVector& LocalAnchor)
{
	if (GetNetMode() != NM_Client || !IsValid(Pawn) || !Pawn->IsLocallyControlled()) return;
	LocalResponse = {};
	LocalResponse.Pawn = Pawn;
	LocalResponse.Id = Id;
	LocalResponse.Anchor = LocalAnchor;
	if (!UsesTK11()) return;
	Smoother.Reset();
	ReceiveGripCount(Revision, Count);
#if UE_BUILD_DEVELOPMENT
	UE_LOG(LogLomTKBody, Display, TEXT("TK11 ack body=%s id=%u rev=%u replicated=%u count=%d held=%d visual=%d"),
		*GetName(), Id, Revision, GripRevision, Count, bHeldPhysics, IsShowingVisualMesh());
#endif
}

void ALomTelekinesisBody::ClearLocalResponse(const APawn* Pawn, uint32 Id)
{
	if (LocalResponse.Pawn.Get() == Pawn && LocalResponse.Id == Id)
	{
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
		if (ManualProbe) ManualProbe->ReportManual(Id);
		ManualProbe.Reset();
		LastNetChange = 0.;
#endif
		LocalResponse = {};
		if (UsesTK11()) Smoother.Reset();
	}
}

void ALomTelekinesisBody::StopLocalPrediction()
{
	if (!LocalResponse.bActive) return;
	LocalResponse.bActive = false;
	LocalResponse.Weight = 0.f;
	LocalResponse.DisplayVelocity = FVector::ZeroVector;
	Smoother.Reset();
}

void ALomTelekinesisBody::UpdateLocalResponse(const APawn* Pawn, uint32 Id, const FVector& RawAim, float DeltaSeconds)
{
	auto& Response = LocalResponse;
	if (Response.Pawn.Get() != Pawn || Response.Id != Id || GetNetMode() != NM_Client) return;
	const FVector Aim = RawAim + SoloTargetOffset;
	if (Aim.ContainsNaN() || !IsValid(Mesh) || !Mesh->IsRegistered() || Mesh == GetRootComponent()) return;
	const FVector Anchor = Mesh->GetComponentTransform().TransformPosition(Response.Anchor);
	// Once the player stops, let the replica settle against the server. A spring
	// left pushing into the floor can keep waking a stationary body indefinitely.
	const bool bStill = Aim.Equals(Response.Aim, 0.01);
	Response.Aim = Aim;
	if (bHeldPhysics && bVisualSmoothingEnabled && !bShowingVisualMesh && IsValid(ExternalPickup) && !ExternalPickup->IsHidden())
		RefreshVisualMesh();
	// Never apply an individual player's intent to a shared or under-supported replica.
	if (!UsesTK11() || bTurning || !bHeldPhysics || LiftRequirement() != 1 || PresentationCount() != 1
		|| !IsPredictive() || !IsAvailableForGrip() || Mesh->IsGravityEnabled()
		|| DeltaSeconds <= 0.f || DeltaSeconds >= 0.1f
		|| (!ConfirmedRevision && !LocalAnchors.IsEmpty() && !LocalAnchors[0].Equals(Response.Anchor, 0.1)))
	{
		StopLocalPrediction();
		Response.Goal = Anchor;
		Response.QuietSeconds = 0.f;
		return;
	}
	constexpr float FadeSeconds = 0.2f;
	const auto Pull = LomTKCarryRules::MakePullResponse(Trial.Held.MassKg, 1, Mesh->GetLinearDamping(),
		DeltaSeconds, StiffnessPerKg, DampingPerKg,
		bSoftSpring ? LomTKCarryRules::EPullModel::Soft : LomTKCarryRules::EPullModel::TK10, WeightFeel);
	const float SettleSeconds = Pull.SettleSeconds;
	if (bStill && Response.QuietSeconds >= SettleSeconds) return;
	if (!Response.bActive)
	{
		Response.Goal = Anchor;
		Response.DisplayVelocity = Mesh->GetPhysicsLinearVelocityAtPoint(Anchor);
		Response.bActive = true;
	}
	// Predict only the supported spring. UE still reconciles the simulated proxy to
	// replicated movement. No client transform, velocity or throw is sent upstream.
	const FVector Goal = FMath::VInterpConstantTo(Response.Goal, Aim, DeltaSeconds, Pull.TargetSpeed(TargetSpeedCmPerSec));
	// A long pull needs time to reach the crosshair. Estimate that time from the
	// last input, never from a contact point changing under network correction.
	if (!bStill)
		Response.QuietSeconds = -FMath::Min(1.5f, float(FVector::Dist(Aim, Response.Goal)) /
			FMath::Max(1.f, Pull.TargetSpeed(TargetSpeedCmPerSec)));
	else Response.QuietSeconds += DeltaSeconds;
	Response.Goal = LomTKCollision::LimitTarget(Mesh, Anchor, Goal);
	Response.Weight = FMath::Clamp((SettleSeconds - Response.QuietSeconds) / FadeSeconds, 0.f, 1.f);
	if (Response.Weight <= 0.f)
	{
		StopLocalPrediction();
		return;
	}
	const double Inertia = Mesh->GetInertiaTensor(NAME_None).GetMin();
	const float Mass = Mesh->GetMass();
	const double Leverage = HangsFromGrips() ? HangAt(Anchor, DeltaSeconds).Leverage
		: Inertia > UE_SMALL_NUMBER && !PullsThroughCenter(LocalAnchors.Num())
		? FVector::DistSquared(Anchor, Mesh->GetCenterOfMass()) * Mass / Inertia : -1.;
	const auto Forces = Pull.ResolveForces(Response.Goal - Anchor, Mesh->GetPhysicsLinearVelocityAtPoint(Anchor),
		Mesh->GetPhysicsLinearVelocity(), FVector::ZeroVector, Mass, Leverage,
		FMath::Max(0.f, GripForceLimit(Mass, 1) - Mass * FMath::Abs(GetWorld()->GetGravityZ())));
	Mesh->AddForceAtLocation(Forces.AtAnchor * Response.Weight, Anchor);
	Mesh->AddForce(Forces.AtCenter * Response.Weight);
}

void ALomTelekinesisBody::OnRep_Grips()
{
	if (!LomTKInput::IsNewerRevision(ConfirmedRevision, GripRevision)) ConfirmedRevision = 0;
	if (Trial.bWorldPickup && Mesh == GetRootComponent() && IsValid(ExternalPickup))
	{
		BindDeadline = 0.;
		ApplyTrial();
	}
	RefreshGripPresentation();
#if UE_BUILD_DEVELOPMENT
	if (Trial.bExternalPickup && GripRevision)
		UE_LOG(LogLomTKBody, Log, TEXT("TK11 replicated body=%s rev=%u anchors=%d held=%d visual=%d"),
			*GetName(), GripRevision, LocalAnchors.Num(), bHeldPhysics, IsShowingVisualMesh());
#endif
}

void ALomTelekinesisBody::RefreshGripPresentation()
{
	if (PresentationCount() != 1 || LiftRequirement() != 1) StopLocalPrediction();
	SetHeldPhysics(PresentationCount() >= MinGrabbers);
	SyncClientSupport(bHeldPhysics);
	RefreshVisualMesh();
	RefreshGripEffects();
}

void ALomTelekinesisBody::RefreshGripEffects()
{
	if (GetNetMode() == NM_DedicatedServer || !HasActorBegunPlay()) return;
	SetGripGlow(PresentationCount() > 0);
	if (Holders.IsEmpty() && !Beams) return;
	if (!Beams)
	{
		Beams = NewObject<ULomTKBeamComponent>(this, NAME_None, RF_Transient);
		Beams->RegisterComponent();
	}
	// The component stops itself once the last beam is gone.
	Beams->SetComponentTickEnabled(true);
}

void ALomTelekinesisBody::RefreshVisualMesh()
{
	if (GetNetMode() != NM_Client || !HasActorBegunPlay()) return;
	// Leave the bind retry tick running until ApplyTrial has installed the real physical mesh.
	if (Trial.bExternalPickup && Mesh == GetRootComponent()) return;

	// The existing anchor list also signals release, throw and loss of a partner.
	// Free flight and unheld targets use the real mesh, with no trailing offset or idle tick.
	if (!bVisualSmoothingEnabled || PresentationCount() < MinGrabbers || !IsValid(Mesh)
		|| !Mesh->IsRegistered() || !Mesh->GetStaticMesh()
		|| (Trial.bExternalPickup && (!IsValid(ExternalPickup) || ExternalPickup->IsHidden())))
	{
		if (CanBlendRelease()) return;
		HideVisualMesh();
		SetActorTickEnabled(false);
		return;
	}
	if (!IsValid(VisualMesh))
	{
		VisualMesh = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
		VisualMesh->SetMobility(EComponentMobility::Movable);
		VisualMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		VisualMesh->SetGenerateOverlapEvents(false);
		VisualMesh->SetCanEverAffectNavigation(false);
		VisualMesh->SetStaticMesh(Mesh->GetStaticMesh());
		VisualMesh->SetVisibility(false);
		// Keep the proxy on this actor even when the physical mesh belongs to another actor.
		VisualMesh->SetupAttachment(GetRootComponent());
		VisualMesh->SetAbsolute(true, true, true);
		VisualMesh->RegisterComponent();
	}
	if (!VisualMesh->IsRegistered())
	{
		HideVisualMesh();
		SetActorTickEnabled(false);
		return;
	}
	if (Trial.bExternalPickup) SyncPickupAppearance();
	else VisualMesh->SetMaterial(0, Mesh->GetMaterial(0));
	if (!bShowingVisualMesh || !Trial.bExternalPickup)
		VisualMesh->SetWorldTransform(Mesh->GetComponentTransform());
	if (!bShowingVisualMesh)
	{
		Smoother.Reset();
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
		bCompareMotion = Trial.bExternalPickup && FParse::Param(FCommandLine::Get(), TEXT("JellyTKMotion"));
		if (bCompareMotion)
		{
			ReferenceSmoother.Reset();
			ReferencePose = Mesh->GetComponentTransform();
			LimitedFrames = ReferenceLimitedFrames = ObstructedFrames = 0;
		}
#endif
		bWasMeshVisible = Mesh->IsVisible();
		Mesh->SetVisibility(false, false);
		VisualMesh->SetVisibility(bWasMeshVisible, false);
		bShowingVisualMesh = true;
	}
	SetActorTickEnabled(true);
}

bool ALomTelekinesisBody::CanBlendRelease() const
{
	return bVisualSmoothingEnabled && bShowingVisualMesh && Trial.bExternalPickup && IsActorTickEnabled()
		&& ReleaseSeconds < LomTKBody::ReleaseBlendSeconds && DisplayOffset.SizeSquared() > 0.25
		&& IsValid(Mesh) && Mesh->IsRegistered() && Mesh->GetStaticMesh()
		&& IsValid(VisualMesh) && VisualMesh->IsRegistered()
		&& IsValid(ExternalPickup) && !ExternalPickup->IsHidden();
}

void FLomMotionSmoother::Reset()
{
	bLimited = false;
	VisualVelocity = FVector::ZeroVector;
	VisualAngularVelocity = FVector::ZeroVector;
}

FTransform FLomMotionSmoother::Step(const FTransform& Previous, const FTransform& Target,
	const FVector& LinearVelocity, const FVector& AngularVelocity, double RadiusCm, double MaxOffsetCm,
	double TauMs, double Weight, float DeltaSeconds, bool bFilterVelocity, bool bTK06Reference)
{
	const double Angle = Target.GetRotation().AngularDistance(Previous.GetRotation());
	const double Bound = FVector::Dist(Target.GetLocation(), Previous.GetLocation()) + RadiusCm * Angle;
	if (DeltaSeconds <= 0.f || TauMs <= 0. || MaxOffsetCm <= 0.
		|| Bound >= LomTKBody::VisualResetCm || Bound < 0.01 || DeltaSeconds >= 0.1f)
	{
		Reset();
		return Target;
	}
	FVector Velocity = LinearVelocity;
	FVector Omega = AngularVelocity;
	double Correction = 1. - FMath::Exp(-1000. * DeltaSeconds / TauMs);
	if (bFilterVelocity && bTK06Reference)
	{
		const double Blend = 1. - FMath::Exp(-DeltaSeconds / 0.045);
		VisualVelocity = FMath::Lerp(VisualVelocity, LinearVelocity, Blend);
		VisualAngularVelocity = FMath::Lerp(VisualAngularVelocity, AngularVelocity, Blend);
		Velocity = VisualVelocity;
		Omega = VisualAngularVelocity;
	}
	else if (bFilterVelocity)
	{
		// The interpolated pose can move faster than the damped local physics velocity.
		// Give the measured pose most of the correction and use velocity as a slow hint.
		const double Retain = FMath::Exp(-250. * DeltaSeconds / TauMs);
		Velocity = FMath::Lerp(LinearVelocity, VisualVelocity, Retain);
		Omega = FMath::Lerp(AngularVelocity, VisualAngularVelocity, Retain);
		Correction = 1. - Retain * Retain * Retain;
	}
	const double Dt = DeltaSeconds * FMath::Clamp(Weight, 0., 1.);
	const FVector FollowLocation = Previous.GetLocation() + Velocity * Dt;
	const FQuat Turn = FQuat::MakeFromRotationVector(Omega * Dt);
	const FQuat FollowRotation = (Turn * Previous.GetRotation()).GetNormalized();
	// Translation plus the largest rotation arc also bounds the error at either end.
	const double Error = FVector::Dist(Target.GetLocation(), FollowLocation) +
		RadiusCm * Target.GetRotation().AngularDistance(FollowRotation);
	if (bFilterVelocity && !bTK06Reference)
	{
		// Feed back only the smooth part. A forced step to stay inside the visual
		// tolerance must never turn into an extra velocity on the following frame.
		const double Rate = FMath::Square(Correction) / DeltaSeconds;
		VisualVelocity = Velocity + (Target.GetLocation() - FollowLocation) * Rate;
		FQuat ErrorRotation = Target.GetRotation() * FollowRotation.Inverse();
		if (ErrorRotation.W < 0.) ErrorRotation = ErrorRotation * -1.;
		VisualAngularVelocity = Omega + ErrorRotation.ToRotationVector() * Rate;
	}
	bLimited = (1. - Correction) * Error > MaxOffsetCm;
	const double Residual = FMath::Min(1. - Correction,
		MaxOffsetCm / FMath::Max(Error, 0.01));
	const FVector Location = FMath::Lerp(Target.GetLocation(), FollowLocation, Residual);
	const FQuat Rotation = FQuat::Slerp(Target.GetRotation(), FollowRotation, Residual);
	return FTransform(Rotation, Location, Target.GetScale3D());
}

FVector FLomMotionSmoother::LeadGripOffset(const FVector& FixedOffset, const FVector& Error, double LeadCm,
	double DeltaSeconds, bool bSettling, FVector& InOutVelocity)
{
	if (DeltaSeconds <= 0. || LeadCm <= 0.)
	{
		InOutVelocity = FVector::ZeroVector;
		return FVector::ZeroVector;
	}
	if (bSettling)
	{
		// A correction can carry the grip past the stopped aim while the visual spring
		// still has forward momentum. Stop at the closest point along this step.
		const double Remaining = FVector::DotProduct(Error, InOutVelocity.GetSafeNormal());
		InOutVelocity = InOutVelocity.GetClampedToMaxSize(FMath::Max(0., Remaining) / DeltaSeconds);
	}
	const FVector Step = (InOutVelocity * DeltaSeconds).GetClampedToMaxSize(Error.Size());
	const FVector Offset = FixedOffset + Step;
	// A hard limit makes the display copy every network correction once it is reached.
	// A gradual pull passes on the replica's path but only a fraction of its jitter.
	const double Rate = 2. + 3. * Offset.SizeSquared() / FMath::Square(LeadCm);
	return (Offset * FMath::Exp(-Rate * DeltaSeconds)).GetClampedToMaxSize(2.5 * LeadCm);
}

void ALomTelekinesisBody::UpdateVisualTransform(float DeltaSeconds)
{
	if (!bShowingVisualMesh) return;
	if (!IsValid(Mesh) || !Mesh->IsRegistered() || !IsValid(VisualMesh) || !VisualMesh->IsRegistered()
		|| (Trial.bExternalPickup && (!IsValid(ExternalPickup) || ExternalPickup->IsHidden()
			|| Mesh != ExternalPickup->GetRootComponent() || Mesh->GetStaticMesh() != VisualMesh->GetStaticMesh())))
	{
		HideVisualMesh();
		SetActorTickEnabled(false);
		return;
	}
	if (Trial.bExternalPickup)
	{
		if (Mesh->IsVisible()) Mesh->SetVisibility(false, false);
		SyncPickupAppearance();
	}
	const FTransform& Target = Mesh->GetComponentTransform();
	const FTransform& Previous = VisualMesh->GetComponentTransform();
	// Follow ordinary rigid motion without filtering it a second time. Only smooth the
	// residual between one frame of this motion and the corrected physics pose.
	double TauMs = LomTKBody::VisualTauMs;
	double Weight = LomTKBody::VisualVelocityWeight;
#if WITH_DEV_AUTOMATION_TESTS
	TauMs = FMath::Clamp(LomTKBody::TrialTau.GetValueOnGameThread(), 1.f, 100.f);
	Weight = FMath::Clamp(LomTKBody::TrialWeight.GetValueOnGameThread(), 0.f, 1.f);
#endif
	FVector Extent = Trial.DimensionsCm * 0.5;
	FVector CenterOffset = FVector::ZeroVector;
	double MaxOffset = LomTKBody::MaxVisualOffsetCm;
	if (Trial.bExternalPickup)
	{
		FVector Min, Max;
		Mesh->GetLocalBounds(Min, Max);
		Extent = (Max - Min) * 0.5 * Target.GetScale3D().GetAbs();
		CenterOffset = (Min + Max) * 0.5 * Target.GetScale3D();
		// Soften sparse corrections without letting a small item drift a full beam tolerance.
		TauMs = LomTKBody::PickupVisualTauMs;
		MaxOffset = FMath::Clamp(Extent.Size() * 0.5, 3., 7.);
	}
	const double Radius = (CenterOffset.GetAbs() + Extent).Size();
	const FVector Velocity = Trial.bExternalPickup ? Mesh->GetPhysicsLinearVelocityAtPoint(Target.GetLocation())
		: Mesh->GetPhysicsLinearVelocity();
	const FVector Omega = Mesh->GetPhysicsAngularVelocityInRadians();
	if (PresentationCount() < MinGrabbers)
	{
		// The holder's copy can be ahead of the replica. Close the gap in flight, relative to the moving mesh.
		ReleaseSeconds += DeltaSeconds;
		const double Keep = FMath::Exp(-DeltaSeconds / 0.05);
		DisplayOffset *= Keep;
		DisplayTurn = FQuat::Slerp(FQuat::Identity, DisplayTurn, Keep);
		if (!CanBlendRelease())
		{
			HideVisualMesh();
			SetActorTickEnabled(false);
			return;
		}
		bool bObstructed = false;
		VisualMesh->SetWorldTransform(ClearDisplay(Target, FTransform((DisplayTurn * Target.GetRotation()).GetNormalized(),
			Target.GetLocation() + DisplayOffset, Target.GetScale3D()), Extent, CenterOffset, nullptr, bObstructed));
		return;
	}
	ReleaseSeconds = 0.f;
	const auto Advance = [&](FLomMotionSmoother& Filter, const FTransform& From, bool bReference) -> FTransform
	{
		auto& Response = LocalResponse;
		const bool bPredict = !bReference && Response.bActive;
		if (bPredict && (DeltaSeconds <= 0.f || DeltaSeconds >= 0.1f
			|| FVector::Dist(From.GetLocation(), Target.GetLocation()) +
				Radius * From.GetRotation().AngularDistance(Target.GetRotation()) >= LomTKBody::VisualResetCm))
		{
			StopLocalPrediction();
			return Target;
		}
		if (!bPredict && From.Equals(Target, 1.e-6))
		{
			Filter.Reset();
			return Target;
		}
		// While predicting, the filter only smooths rotation: the lead must not use up its tolerance.
		// Afterwards let a remaining lead shrink instead of cutting it to the ordinary tolerance.
		const FTransform Start = bPredict ? FTransform(From.GetRotation(), Target.GetLocation(), From.GetScale3D()) : From;
		const double Tolerance = bPredict || bReference ? MaxOffset
			: FMath::Max(MaxOffset, DisplayOffset.Size() * FMath::Exp(-DeltaSeconds / 0.08));
		FTransform Display = Filter.Step(Start, Target, Velocity, Omega, Radius, Tolerance,
			bReference ? 45. : TauMs, bReference ? 1. : Weight, DeltaSeconds, Trial.bExternalPickup, bReference);
		if (bPredict)
		{
			// Predict the selected point, not the pivot. The same clearance test follows.
			const auto Pull = LomTKCarryRules::MakePullResponse(Trial.Held.MassKg, 1, Mesh->GetLinearDamping(),
				DeltaSeconds, StiffnessPerKg, DampingPerKg,
				bSoftSpring ? LomTKCarryRules::EPullModel::Soft : LomTKCarryRules::EPullModel::TK10, WeightFeel);
			const FVector Prev = From.TransformPosition(Response.Anchor);
			const FVector Error = Response.Goal - Prev;
			Response.DisplayVelocity += Pull.Acceleration(Error, Response.DisplayVelocity) * DeltaSeconds;
			const FVector FixedOffset = Display.GetLocation() - Target.GetLocation()
				+ (Prev - Display.TransformPosition(Response.Anchor));
			const FVector Offset = FLomMotionSmoother::LeadGripOffset(FixedOffset, Error,
				LomTKBody::VisualLeadCm, DeltaSeconds, Response.QuietSeconds > 0.f, Response.DisplayVelocity);
			Display.SetLocation(Target.GetLocation() + Response.Weight * Offset);
		}
		if (Display.Equals(Target, 1.e-6)) return Target;

		bool bObstructed = false;
		Display = ClearDisplay(Target, Display, Extent, CenterOffset,
			bPredict ? &Response.DisplayVelocity : nullptr, bObstructed);
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
		if (bObstructed && bCompareMotion && !bReference) ++ObstructedFrames;
#endif
		if (bObstructed && !bPredict) Filter.Reset();
		return Display;
	};
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
	// Same physics samples and clearance query, no second mesh or network stream.
	if (bCompareMotion)
	{
		ReferencePose = Advance(ReferenceSmoother, ReferencePose, true);
		ReferenceLimitedFrames += ReferenceSmoother.WasLimited();
	}
#endif
	const FTransform Shown = Advance(Smoother, Previous, false);
	DisplayOffset = Shown.GetLocation() - Target.GetLocation();
	DisplayTurn = Shown.GetRotation() * Target.GetRotation().Inverse();
	VisualMesh->SetWorldTransform(Shown);
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
	if (bCompareMotion) LimitedFrames += Smoother.WasLimited();
#endif
}

FTransform ALomTelekinesisBody::ClearDisplay(const FTransform& Target, const FTransform& Display, const FVector& Extent,
	const FVector& CenterOffset, FVector* InOutVelocity, bool& bOutObstructed) const
{
	// A rotating box can cut through a jamb even if its centre stays clear.
	const FQuat Rotation = Display.GetRotation();
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(TK01VisualClearance), false, Mesh->GetOwner());
	const FCollisionShape Box = FCollisionShape::MakeBox((Extent - FVector(0.5)).ComponentMax(FVector(0.1)));
	const FCollisionResponseParams Responses(Mesh->GetCollisionResponseToChannels());
	const ECollisionChannel Channel = Mesh->GetCollisionObjectType();
	const FVector Arm = Rotation.RotateVector(CenterOffset);
	bOutObstructed = GetWorld()->OverlapBlockingTestByChannel(Display.GetLocation() + Arm, Rotation, Channel, Box, Query, Responses);
	if (!bOutObstructed) return Display;

	// Stop at the surface instead of jumping back to the replica, then follow the surface.
	FVector From = Target.GetLocation() + Arm;
	FVector Rest = Display.GetLocation() - Target.GetLocation();
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		FHitResult Hit;
		if (!GetWorld()->SweepSingleByChannel(Hit, From, From + Rest, Rotation, Channel, Box, Query, Responses))
		{
			From += Rest;
			break;
		}
		if (Hit.bStartPenetrating)
		{
			if (InOutVelocity) *InOutVelocity = FVector::ZeroVector;
			return Target;
		}
		From = Hit.Location + Hit.Normal * 0.05;
		Rest = FVector::VectorPlaneProject(Rest * (1.f - Hit.Time), Hit.Normal);
		if (InOutVelocity && FVector::DotProduct(*InOutVelocity, Hit.Normal) < 0.)
			*InOutVelocity = FVector::VectorPlaneProject(*InOutVelocity, Hit.Normal);
	}
	return FTransform(Rotation, From - Arm, Display.GetScale3D());
}

void ALomTelekinesisBody::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(ALomTelekinesisBody, Trial, COND_InitialOnly);
	DOREPLIFETIME(ALomTelekinesisBody, ExternalPickup);
	DOREPLIFETIME(ALomTelekinesisBody, MinGrabbers);
	DOREPLIFETIME(ALomTelekinesisBody, LocalAnchors);
	DOREPLIFETIME(ALomTelekinesisBody, Holders);
	DOREPLIFETIME(ALomTelekinesisBody, GripRevision);
	DOREPLIFETIME(ALomTelekinesisBody, PendingThrowCount);
	DOREPLIFETIME(ALomTelekinesisBody, bTurning);
	DOREPLIFETIME(ALomTelekinesisBody, bSoftSpring);
	DOREPLIFETIME(ALomTelekinesisBody, WeightFeel);
	DOREPLIFETIME(ALomTelekinesisBody, bPointPull);
	DOREPLIFETIME(ALomTelekinesisBody, bKeepsTurn);
	DOREPLIFETIME(ALomTelekinesisBody, SoloTargetOffset);
}

void ALomTelekinesisBody::RefreshCarryRequirements()
{
	if (!HasAuthority() || GetNetMode() == NM_Client) return;

	// A temporary held mass must never allow a second player to drop out of a heavy lift.
	const float PreviousMass = CarryMassKg;
	CarryMassKg = Trial.bExternalPickup ? Trial.Rest.MassKg : Mesh->GetMass();
	if (PendingThrowCount && !FMath::IsNearlyEqual(PreviousMass, CarryMassKg)) ClearThrowVotes();
	// Fixed for a whole hold, so every client predicts the same weight.
	if (Grips.IsEmpty())
	{
		const float Feel = UsesTK10() && !bCanRoll ? FMath::Clamp(LomTKBody::WeightFeel.GetValueOnGameThread(), 0.f, 1.f) : 0.f;
		if (Feel != WeightFeel)
		{
			FlushNetDormancy();
			WeightFeel = Feel;
		}
	}
	int32 Required = bCanRoll ? 1 : LomTKCarryRules::RequiredGrabbers(CarryMassKg);
	// The holders' strength adds up instead of a minimum team. An invalid mass still cannot be lifted.
	if (WeightFeel > 0.f && Required != MAX_int32) Required = 1;
	if (Required == MinGrabbers) return;

	// A lower threshold must not turn an incomplete vote for the previous load into a throw.
	FlushNetDormancy();
	MinGrabbers = Required;
	ResetTurn();
	SetHeldPhysics(Grips.Num() >= MinGrabbers);
	if (PendingThrowCount) ClearThrowVotes();
	LastForceCount = 0;
	for (FGrip& Grip : Grips)
	{
		Grip.SmoothedTarget = Mesh->GetComponentTransform().TransformPosition(Grip.LocalAnchor) - Grip.TargetOffset;
	}
	ForceNetUpdate();
}

int32 ALomTelekinesisBody::FindGrip(const APawn* Pawn, uint32 GripId) const
{
	return Grips.IndexOfByPredicate([Pawn, GripId](const FGrip& Grip)
	{
		return Grip.Pawn.Get() == Pawn && Grip.Id == GripId;
	});
}

bool ALomTelekinesisBody::HasGrip(const APawn* Pawn, uint32 GripId) const
{
	return IsValid(Pawn) && FindGrip(Pawn, GripId) != INDEX_NONE;
}

FVector ALomTelekinesisBody::GetGripLocation(int32 Index) const
{
	return IsValid(Mesh) && LocalAnchors.IsValidIndex(Index)
		? Mesh->GetComponentTransform().TransformPosition(LocalAnchors[Index]) : GetActorLocation();
}

bool ALomTelekinesisBody::IsAvailableForGrip() const
{
	if (!IsValid(Mesh) || !Mesh->IsSimulatingPhysics()) return false;
	return !Trial.bExternalPickup || (IsValid(ExternalPickup) && !ExternalPickup->GetOwner()
		&& !ExternalPickup->IsActorBeingDestroyed() && !ExternalPickup->IsHidden()
		&& Mesh == ExternalPickup->GetRootComponent() && !Mesh->GetAttachParent());
}

bool ALomTelekinesisBody::TryGrip(APawn* Pawn, uint32 GripId, const FVector& WorldAnchor, const FVector& Target)
{
	if (!HasAuthority() || !IsAvailableForGrip()
		|| GripId == 0 || WorldAnchor.ContainsNaN() || Target.ContainsNaN()
		|| !LomTKBody::CanReach(Pawn, WorldAnchor)
		|| Grips.ContainsByPredicate([Pawn](const FGrip& Grip) { return Grip.Pawn.Get() == Pawn; }))
	{
		return false;
	}

	const FVector Local = Mesh->GetComponentTransform().InverseTransformPosition(WorldAnchor);
	FVector Min, Max;
	Mesh->GetLocalBounds(Min, Max);
	constexpr float AnchorToleranceCm = 2.f;
	if (!FBox(Min, Max).ExpandBy(AnchorToleranceCm).IsInsideOrOn(Local))
	{
		// A cart's simple collision can protrude beyond the rendered box. Only
		// accept an outlying server hit if the same mesh confirms physical contact.
		if (!bCanRoll) return false;
		FVector Closest;
		const float Distance = Mesh->GetClosestPointOnCollision(WorldAnchor, Closest);
		UE_LOG(LogLomTKBody, Log, TEXT("TK cart anchor body=%s local=%s min=%s max=%s collisionDistance=%.2f"),
			*GetName(), *Local.ToString(), *Min.ToString(), *Max.ToString(), Distance);
		if (!FMath::IsFinite(Distance) || Distance < 0.f || Distance > AnchorToleranceCm) return false;
	}

	RefreshCarryRequirements();
	if (MinGrabbers == MAX_int32) return false;
	RefreshPointPull();
	if (Grips.IsEmpty())
	{
		bSoftSpring = UsesTK11() && LomTKBody::SoftSpring.GetValueOnGameThread() != 0;
		HoldRotation = Mesh->GetComponentQuat();
	}
	Grips.Add(FGrip{Pawn, GripId, Local, Target, WorldAnchor, GetWorld()->GetTimeSeconds()});
	PublishGrips();
	return true;
}

bool ALomTelekinesisBody::UpdateGrip(APawn* Pawn, uint32 GripId, const FVector& Target, FVector2D RotationDelta)
{
	const int32 Index = FindGrip(Pawn, GripId);
	if (!HasAuthority() || Index == INDEX_NONE || Target.ContainsNaN() || RotationDelta.ContainsNaN())
	{
		return false;
	}

	FGrip& Grip = Grips[Index];
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now - Grip.LastUpdate > LomTKBody::GripTimeout || !LomTKBody::CanReach(Pawn, GetGripLocation(Index)))
	{
		ReleaseGrip(Pawn, GripId);
		return false;
	}
	Grip.Target = Target;
	Grip.LastUpdate = Now;
	if (!RotationDelta.IsNearlyZero() && Grips.Num() >= LiftRequirement())
	{
		Grip.PendingTurn += RotationDelta;
		Grip.LastTurn = Now;
	}
	return true;
}

void ALomTelekinesisBody::ResetTurn()
{
	bTurning = false;
	for (FGrip& Grip : Grips)
	{
		Grip.PendingTurn = FVector2D::ZeroVector;
		Grip.LastTurn = -1.;
		if (Grips.Num() < LiftRequirement()) Grip.TargetOffset = FVector::ZeroVector;
	}
	SoloTargetOffset = Grips.Num() == 1 ? Grips[0].TargetOffset : FVector::ZeroVector;
}

void ALomTelekinesisBody::UpdateTurn(const FTransform& Pose, double Now, float DeltaSeconds, float Scale)
{
	// A host can submit every frame while a client sends at 20 Hz. Average
	// participating hands across packet boundaries, never count an idle partner.
	int32 Participants = 0;
	FVector2D Delta = FVector2D::ZeroVector;
	for (FGrip& Grip : Grips)
	{
		Delta += Grip.PendingTurn;
		Grip.PendingTurn = FVector2D::ZeroVector;
		if (Now - Grip.LastTurn < .1) ++Participants;
	}
	const bool bInput = !Delta.IsNearlyZero();
	if (!bInput && !bTurning) return;
	const FVector Center = Mesh->GetCenterOfMass();
	const FQuat Current = Pose.GetRotation();
	if (!bTurning)
	{
		TurnGoal = Current;
		for (FGrip& Grip : Grips)
			Grip.TurnArm = Pose.TransformPosition(Grip.LocalAnchor) - Center - Grip.TargetOffset;
		bTurning = true;
		bKeepsTurn = true;
		OnRep_PointPull();
		ForceNetUpdate();
	}
	if (bInput)
	{
		Delta /= FMath::Max(1, Participants);
		TurnGoal = (FRotator(Delta.Y, 0., Delta.X).Quaternion() * TurnGoal).GetNormalized();
		LastTurnTime = Now;
	}
	// Keep the real surface contact for reach, effects and subsequent off-centre
	// pulls. Shift its spring rest position by the actual orbit, even if blocked.
	for (FGrip& Grip : Grips)
		Grip.TargetOffset = Pose.TransformPosition(Grip.LocalAnchor) - Center - Grip.TurnArm;

	FQuat Error = TurnGoal * Current.Inverse();
	if (Error.W < 0.) Error = Error * -1.;
	FVector Rotation = Error.ToRotationVector();
	const FVector Spin = Mesh->GetPhysicsAngularVelocityInRadians();
	if (Now - LastTurnTime > .8 || (!bInput && Rotation.Size() < FMath::DegreesToRadians(.25) && Spin.Size() < .04))
	{
		ResetTurn();
		ForceNetUpdate();
		return;
	}
	// Cap stored error against walls so moving clear never releases a backlog of turns.
	constexpr double MaxLead = UE_DOUBLE_PI / 3.;
	if (Rotation.SizeSquared() > MaxLead * MaxLead)
	{
		Rotation = Rotation.GetClampedToMaxSize(MaxLead);
		TurnGoal = FQuat::MakeFromRotationVector(Rotation) * Current;
	}
	Mesh->AddTorqueInRadians(LomTKBody::TurnAcceleration(Rotation, Spin, Scale, DeltaSeconds), NAME_None, true);
}

void ALomTelekinesisBody::KeepOrientation(const FQuat& Current, float DeltaSeconds, float Scale)
{
	// Two players set the orientation with their own grip points, a manual turn with its own
	// goal, and a cart rights itself. Resume from whatever pose they leave.
	if (bTurning || !PullsThroughCenter(Grips.Num()))
	{
		HoldRotation = Current;
		return;
	}
	FQuat Error = HoldRotation * Current.Inverse();
	if (Error.W < 0.) Error = Error * -1.;
	// Forget most of a turn forced by an obstacle, so the item does not whip back when it clears.
	constexpr double MaxLead = UE_DOUBLE_PI / 6.;
	const FVector Rotation = Error.ToRotationVector().GetClampedToMaxSize(MaxLead);
	HoldRotation = (FQuat::MakeFromRotationVector(Rotation) * Current).GetNormalized();
	Mesh->AddTorqueInRadians(LomTKBody::TurnAcceleration(Rotation, Mesh->GetPhysicsAngularVelocityInRadians(),
		0.5f * Scale, DeltaSeconds), NAME_None, true);
}

void ALomTelekinesisBody::ReleaseGrip(APawn* Pawn, uint32 GripId)
{
	const int32 Index = FindGrip(Pawn, GripId);
	if (HasAuthority() && Index != INDEX_NONE)
	{
		Grips.RemoveAtSwap(Index);
		PublishGrips();
	}
}

bool ALomTelekinesisBody::RequestThrow(APawn* Pawn, uint32 GripId, const FVector& Direction,
	double AbilityImpulse, FSimpleDelegate OnThrown)
{
	if (!HasAuthority() || !IsValid(Pawn) || !GripId || !IsAvailableForGrip()
		|| !FMath::IsFinite(AbilityImpulse) || AbilityImpulse < 0. || (IsWorldPickup() && AbilityImpulse == 0.)
		|| Direction.ContainsNaN() || !Direction.IsNormalized())
	{
		return false;
	}
	const int32 Index = FindGrip(Pawn, GripId);
	const double Now = GetWorld()->GetTimeSeconds();
	if (Index == INDEX_NONE || Now - Grips[Index].LastUpdate > LomTKBody::GripTimeout
		|| !LomTKBody::CanReach(Pawn, GetGripLocation(Index)))
	{
		return false;
	}

	RefreshCarryRequirements();
	if (Grips.Num() < ThrowRequirement()) return false;
	// A single deadline for the whole group. Each grip can vote once per window.
	if (PendingThrowCount && Now >= ThrowDeadline)
	{
		ClearThrowVotes();
	}
	FGrip& Grip = Grips[Index];
	if (!Grip.ThrowDirection.IsZero())
	{
		return false;
	}
	if (!PendingThrowCount)
	{
		ThrowDeadline = Now + ThrowWindowSeconds;
	}
	Grip.ThrowDirection = Direction.GetSafeNormal();
	Grip.AbilityImpulse = AbilityImpulse;
	Grip.OnThrown = MoveTemp(OnThrown);
	++PendingThrowCount;
	// With one eligible holder there are no other votes to collect. Commit before
	// a following release RPC can remove the grip in the same server frame.
	if (IsWorldPickup() && Grips.Num() == 1)
	{
		return ResolveThrow(Now);
	}
	ForceNetUpdate();
	return true;
}

void ALomTelekinesisBody::ClearThrowVotes()
{
	for (FGrip& Grip : Grips)
	{
		Grip.ClearVote();
	}
	PendingThrowCount = 0;
	ThrowDeadline = 0.;
	ForceNetUpdate();
}

float ALomTelekinesisBody::GetResponseScale() const
{
	return LomTKCarryRules::ResponseScale(Trial.bExternalPickup ? Trial.Held.MassKg : CarryMassKg, Grips.Num());
}

bool ALomTelekinesisBody::ResolveThrow(double Now)
{
	if (!PendingThrowCount) return false;
	if (Now >= ThrowDeadline)
	{
		ClearThrowVotes();
		return false;
	}
	if (PendingThrowCount < ThrowRequirement()) return false;

	FVector Sum = FVector::ZeroVector;
	double TotalImpulse = 0.;
	for (const FGrip& Grip : Grips)
	{
		Sum += Grip.ThrowDirection;
		TotalImpulse += Grip.AbilityImpulse;
	}
	// Reject cancelling directions, including small quantization errors, and keep holding.
	if (!Sum.Normalize(0.01) || !Mesh->IsSimulatingPhysics())
	{
		ClearThrowVotes();
		return false;
	}

	// The ability already accounts for item mass and charge. Average votes instead
	// of multiplying the configured impulse by the number of players.
	const double Impulse = TotalImpulse > 0. ? TotalImpulse / PendingThrowCount
		: FMath::Min(CarryMassKg * 1000.f * GetResponseScale(), 80000.f);
	if (!FMath::IsFinite(Impulse) || Impulse <= 0.)
	{
		ClearThrowVotes();
		return false;
	}
	TArray<FSimpleDelegate, TInlineAllocator<2>> Completed;
	for (FGrip& Grip : Grips)
		if (Grip.OnThrown.IsBound()) Completed.Add(MoveTemp(Grip.OnThrown));
	Grips.Reset();
	PublishGrips();
	Mesh->AddImpulse(Sum * Impulse);
	++ThrowCount;
	// Applying a cost can trigger gameplay callbacks. Finish the state transition first.
	for (auto& Callback : Completed) Callback.ExecuteIfBound();
	return true;
}

void ALomTelekinesisBody::PublishGrips()
{
	// Never let a departing player's queued input rotate a replacement grip.
	ResetTurn();
	if (Grips.IsEmpty()) bKeepsTurn = false;
	// A release and re-grip at the same point can coalesce to an identical anchor array.
	if (Trial.bExternalPickup)
	{
		FlushNetDormancy();
		if (++GripRevision == 0) ++GripRevision;
	}
	LocalAnchors.Reset(Grips.Num());
	Holders.Reset(Grips.Num());
	PendingThrowCount = 0;
	for (FGrip& Grip : Grips)
	{
		LocalAnchors.Add(Grip.LocalAnchor);
		Holders.Add(Grip.Pawn.Get());
		if (Grips.Num() < ThrowRequirement()) Grip.ClearVote();
		if (Grips.Num() < LiftRequirement())
		{
			Grip.SmoothedTarget = Mesh->GetComponentTransform().TransformPosition(Grip.LocalAnchor);
		}
		if (!Grip.ThrowDirection.IsZero()) ++PendingThrowCount;
	}
	if (!PendingThrowCount) ThrowDeadline = 0.;
	if (Grips.Num() < MinGrabbers)
	{
		LastForceCount = 0;
	}
	SetHeldPhysics(Grips.Num() >= MinGrabbers);
	SetActorTickEnabled(!Grips.IsEmpty());
	RefreshGripEffects();
	ForceNetUpdate();
	UE_LOG(LogLomTKBody, Log, TEXT("%s %s grips=%d min=%d"), *GetName(),
		IsPredictive() ? TEXT("PredictiveInterpolation") : TEXT("Default"), Grips.Num(), MinGrabbers);
}

#if UE_BUILD_DEVELOPMENT
void ALomTelekinesisBody::TraceMotion(const FVector& Anchor, const FVector& Aim, const FVector& Goal, uint32 Id, float DeltaSeconds)
{
	static const bool bTrace = FParse::Param(FCommandLine::Get(), TEXT("JellyTKTrace"));
	if (!bTrace || !IsValid(ExternalPickup) || !IsValid(Mesh)) return;
	const FRepMovement& Rep = ExternalPickup->GetReplicatedMovement();
	const double Now = FPlatformTime::Seconds();
	const bool bChanged = !LastNetChange || Rep.ServerFrame != LastNetFrame || !LastNetPosition.Equals(Rep.Location)
		|| !LastNetVelocity.Equals(Rep.LinearVelocity);
	if (bChanged) LastNetChange = Now;
	LastNetFrame = Rep.ServerFrame;
	LastNetPosition = Rep.Location;
	LastNetVelocity = Rep.LinearVelocity;
	const FVector Physical = Mesh->GetComponentTransform().TransformPosition(Anchor);
	const FVector Display = GetVisualTransform().TransformPosition(Anchor);
#if !WITH_EDITOR
	static const bool bRanchTrial = FParse::Param(FCommandLine::Get(), TEXT("JellyTKRanchTrial"));
	if (GetNetMode() == NM_Client && !bRanchTrial)
	{
		if (!ManualProbe)
		{
			ManualProbe = MakeUnique<LomTKMotion::FProbe>();
			ManualStart = Now;
			ManualProbe->Begin(LomTKMotion::EPhase::Sweep, Now, Anchor, FVector::ForwardVector);
		}
		ManualProbe->Sample(Now, Mesh->GetComponentTransform(), GetVisualTransform(), Aim);
		if (Now - ManualStart >= 4.)
		{
			ManualProbe->ReportManual(Id);
			ManualProbe.Reset();
		}
	}
#endif
	// Rep.Location is the last received pivot, not the live server position.
	UE_LOG(LogLomTKBody, Log, TEXT("TK11 motion net=%d body=%s id=%u dtMs=%.2f aim=(%s) goal=(%s) physics=(%s) visual=(%s) ")
		TEXT("velocity=(%s) rep=(%s) serverFrame=%d repChanged=%d predicted=%d gapCm=%.3f sinceRepMs=%.1f repGapCm=%.3f"),
		int32(GetNetMode()), *GetName(), Id, DeltaSeconds * 1000., *Aim.ToString(), *Goal.ToString(),
		*Physical.ToString(), *Display.ToString(), *Mesh->GetPhysicsLinearVelocityAtPoint(Physical).ToString(),
		*LastNetPosition.ToString(), LastNetFrame, bChanged, LocalResponse.bActive, FVector::Dist(Physical, Display),
		(Now - LastNetChange) * 1000., FVector::Dist(LastNetPosition, Mesh->GetComponentLocation()));
}
#endif

bool ALomTelekinesisBody::IsStandingOn(const APawn* Pawn, const AActor* Actor)
{
	return IsValid(Actor) && APawn::GetMovementBaseActor(Pawn) == Actor;
}

void ALomTelekinesisBody::ApplyStrain(const FTransform& Pose, float DeltaSeconds)
{
	const double Limit = LomTKCarryRules::StrainForceLimit(GetWorld()->GetGravityZ());
	if (Limit <= 0. || DeltaSeconds <= 0.f) return;
	const double Mass = Mesh->GetMass();
	const double Inertia = Mesh->GetInertiaTensor(NAME_None).GetMin();
	const FVector Center = Mesh->GetCenterOfMass();
	for (const FGrip& Grip : Grips)
	{
		// The whole pull acts at the grip. That lifts an edge, tips the body over and drags it
		// along the floor, while its centre still carries the full weight.
		const FVector Anchor = Pose.TransformPosition(Grip.LocalAnchor);
		const double Leverage = Inertia > UE_SMALL_NUMBER ? FVector::DistSquared(Anchor, Center) * Mass / Inertia : 0.;
		FVector Force = LomTKCarryRules::StrainForce(Grip.Target - Anchor, Mesh->GetPhysicsLinearVelocityAtPoint(Anchor),
			Mass / ((1. + Leverage) * Grips.Num()), DeltaSeconds, Limit);
		if (IsStandingOn(Grip.Pawn.Get(), Mesh->GetOwner())) Force.Z = FMath::Min(Force.Z, 0.);
		Mesh->AddForceAtLocation(Force, Anchor);
		++LastStrainCount;
	}
}

void ALomTelekinesisBody::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Trial.bExternalPickup && Mesh == GetRootComponent())
	{
		if (BindDeadline > 0. && GetWorld()->GetTimeSeconds() >= BindDeadline)
		{
			UE_LOG(LogLomTKBody, Warning, TEXT("TK07 pickup binding timed out net=%d"), int32(GetNetMode()));
			SetActorTickEnabled(false);
			if (HasAuthority()) Destroy();
		}
		else ApplyTrial();
		return;
	}
	if (GetNetMode() == NM_Client)
	{
		SwingReplica(DeltaSeconds);
		UpdateVisualTransform(DeltaSeconds);
#if UE_BUILD_DEVELOPMENT
		if (LocalResponse.Id) TraceMotion(LocalResponse.Anchor, LocalResponse.Aim, LocalResponse.Goal, LocalResponse.Id, DeltaSeconds);
#endif
		return;
	}
	LastForceCount = 0;
	LastStrainCount = 0;
	if (!HasAuthority())
	{
		return;
	}
	if (Trial.bExternalPickup && !IsAvailableForGrip())
	{
		Grips.Reset();
		PublishGrips();
		return;
	}

	const double Now = GetWorld()->GetTimeSeconds();
	const FTransform Transform = Mesh->GetComponentTransform();
	if (Grips.RemoveAllSwap([&](const FGrip& Grip)
	{
		return Now - Grip.LastUpdate > LomTKBody::GripTimeout
			|| !LomTKBody::CanReach(Grip.Pawn.Get(), Transform.TransformPosition(Grip.LocalAnchor));
	}) > 0)
	{
		PublishGrips();
	}

	RefreshCarryRequirements();
	if (!Grips.IsEmpty()) RefreshPointPull();
	const bool bRolling = bCanRoll && Grips.Num() == 1 && LiftRequirement() > 1;
	// After the second grip lets go, let gravity act unassisted until the body
	// reaches a surface. The client also simulates normal gravity in this state.
	bool bSupported = Grips.Num() >= MinGrabbers;
	if (bRolling)
	{
		const FVector Bottom = Mesh->Bounds.Origin - FVector(0., 0., Mesh->Bounds.BoxExtent.Z);
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(TKGroundSupport), false, Mesh->GetOwner());
		FHitResult Floor;
		bSupported = GetWorld()->LineTraceSingleByChannel(Floor, Bottom + FVector(0., 0., 8.),
			Bottom - FVector(0., 0., 8.), ECC_Visibility, Params) && Floor.ImpactNormal.Z > .5;
	}
	if (!bSupported)
	{
		for (FGrip& Grip : Grips)
		{
			Grip.SmoothedTarget = Transform.TransformPosition(Grip.LocalAnchor);
		}
		// Straining turns the body. A later lift must start from this pose.
		HoldRotation = Transform.GetRotation();
		// A cart in the air stays unassisted until its wheels touch the floor.
		if (!bCanRoll) ApplyStrain(Transform, DeltaSeconds);
		return;
	}

	// Resolve only after releases and invalid grips have been removed, before any spring force.
	if (ResolveThrow(Now)) return;

	// Only scale the spring and target speed. Gravity still acts on the full simulated mass.
	const float Scale = GetResponseScale();
	if (!bRolling) UpdateTurn(Transform, Now, DeltaSeconds, Scale);
	KeepOrientation(Transform.GetRotation(), DeltaSeconds, Scale);
	const bool bTK10 = UsesTK10();
	const float Mass = Mesh->GetMass();
	const float MassShare = Mass / Grips.Num();
	const float ForceLimit = GripForceLimit(Mass, Grips.Num());
	const float Stiffness = StiffnessPerKg * FMath::Square(Scale);
	const float Damping = DampingPerKg * Scale;
	const FVector Lift(0, 0, bTK10 && !Mesh->IsGravityEnabled() ? 0.f : -GetWorld()->GetGravityZ());
	// Soften the spring at low frame rates, especially for widely separated anchors.
	const float Gain = 1.f / (1.f + DeltaSeconds * (Damping + Stiffness * DeltaSeconds));
	const auto Pull = Trial.bExternalPickup
		? LomTKCarryRules::MakePullResponse(Trial.Held.MassKg, Grips.Num(), Mesh->GetLinearDamping(),
			DeltaSeconds, StiffnessPerKg, DampingPerKg,
			!bTK10 ? LomTKCarryRules::EPullModel::TK09
				: bSoftSpring ? LomTKCarryRules::EPullModel::Soft : LomTKCarryRules::EPullModel::TK10, WeightFeel)
		: LomTKCarryRules::FPullResponse{};
	const float Speed = Trial.bExternalPickup ? Pull.TargetSpeed(TargetSpeedCmPerSec) : TargetSpeedCmPerSec * Scale;
	// Compensate linear drag at the centre of mass. Applying it at the grip would add torque.
	const FVector CenterVelocity = Trial.bExternalPickup || bTurning ? Mesh->GetPhysicsLinearVelocity() : FVector::ZeroVector;
	const FVector Center = bTK10 || bTurning ? Mesh->GetCenterOfMass() : FVector::ZeroVector;
	// The smallest principal moment is a conservative bound in every world orientation.
	// Use the full mass since multiple nearby grips can apply torque in the same direction.
	const double MinInertia = bTK10 ? Mesh->GetInertiaTensor(NAME_None).GetMin() : 0.;
	const double MassOverInertia = MinInertia > UE_SMALL_NUMBER ? Mass / MinInertia : -1.;
	// One target arrives every 50 ms. Filter small steps without increasing the speed limit.
	const double Blend = bSmoothTrialTargets ? 1.0 - FMath::Exp(-DeltaSeconds / 0.05) : 1.0;
	for (FGrip& Grip : Grips)
	{
		const FVector Anchor = Transform.TransformPosition(Grip.LocalAnchor);
		FVector Goal = bSmoothTrialTargets ? FMath::Lerp(Grip.SmoothedTarget, Grip.Target, Blend) : Grip.Target;
		// Discard vertical intent while rolling. A second grip must start lifting
		// from the current contact, even when the first player aimed at the sky.
		if (bRolling) Goal.Z = Grip.SmoothedTarget.Z = Anchor.Z;
		Grip.SmoothedTarget = FMath::VInterpConstantTo(Grip.SmoothedTarget, Goal, DeltaSeconds, Speed);
		Grip.SmoothedTarget = LomTKCollision::LimitTarget(Mesh, Anchor, Grip.SmoothedTarget + Grip.TargetOffset)
			- Grip.TargetOffset;
#if UE_BUILD_DEVELOPMENT
		TraceMotion(Grip.LocalAnchor, Grip.Target, Grip.SmoothedTarget, Grip.Id, DeltaSeconds);
#endif
		// During a manual turn, linear pull and damping act through the centre.
		// A rotating contact's tangential velocity must not fight the commanded torque.
		const FVector ForcePoint = bTurning ? Center : Anchor;
		const FVector Velocity = bTurning ? CenterVelocity : Mesh->GetPhysicsLinearVelocityAtPoint(Anchor);
		const FVector Error = Grip.SmoothedTarget + Grip.TargetOffset - Anchor;
		if (bRolling)
		{
			// Leave weight on the floor and pull through the centre so aiming above
			// the rim cannot tip or levitate a load. Keep the same total force budget.
			const FVector Support = (Lift * (Mass * 0.55f)).GetClampedToMaxSize(ForceLimit * 0.65f);
			const FVector PlanarVelocity(CenterVelocity.X, CenterVelocity.Y, 0.);
			const FVector PlanarPull = Pull.Acceleration(FVector(Error.X, Error.Y, 0.), PlanarVelocity)
				+ PlanarVelocity * Pull.DampingCompensation;
			const double Available = FMath::Sqrt(FMath::Max(0., FMath::Square(double(ForceLimit)) - Support.SizeSquared()));
			Mesh->AddForce(Support + (PlanarPull * Mass).GetClampedToMaxSize(Available));
		}
		else if (bTK10)
		{
			// Negative leverage applies the whole pull at the centre of mass.
			const auto Hang = HangsFromGrips() ? HangAt(ForcePoint, DeltaSeconds) : LomTKCarryRules::FHangingGrip{};
			const double Leverage = Hang.Share > 0. ? Hang.Leverage : PullsThroughCenter(Grips.Num()) ? -1.
				: FVector::DistSquared(ForcePoint, Center) * MassOverInertia;
			const auto Forces = Pull.ResolveForces(Error, Velocity, CenterVelocity, Lift, MassShare, Leverage, ForceLimit, Hang.Share);
			Mesh->AddForceAtLocation(Forces.AtAnchor, ForcePoint);
			Mesh->AddForce(Forces.AtCenter);
		}
		else if (Trial.bExternalPickup)
		{
			// Development A/B reference. Keep TK09 support at the anchor and its original force budget.
			const FVector CenterForce = CenterVelocity * (Pull.DampingCompensation * MassShare);
			const FVector PointForce = MassShare * (Pull.Acceleration(Error, Velocity) + Lift);
			const double Budget = FMath::Max(1., PointForce.Size() + CenterForce.Size());
			const double Limit = FMath::Min(1., ForceLimit / Budget);
			Mesh->AddForceAtLocation(PointForce * Limit, ForcePoint);
			Mesh->AddForce(CenterForce * Limit);
		}
		else
		{
			const FVector Accel = Gain * (Stiffness * Error - Damping * Velocity);
			Mesh->AddForceAtLocation((MassShare * (Accel + Lift)).GetClampedToMaxSize(ForceLimit), ForcePoint);
		}
		++LastForceCount;
	}
}
