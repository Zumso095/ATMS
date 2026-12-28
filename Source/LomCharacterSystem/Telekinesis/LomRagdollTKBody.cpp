#include "Telekinesis/LomRagdollTKBody.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Telekinesis/LomRagdollSyncComponent.h"
#include "Telekinesis/LomTKBeamComponent.h"
#include "Telekinesis/LomTKCarryRules.h"

namespace
{
	TAutoConsoleVariable<int32> CVarRagdollSolo(TEXT("Lom.Ragdoll.Solo"), 0,
		TEXT("One player can carry any ragdoll. Read by the server, change it with the npcsolo cheat"), ECVF_Cheat);

	// Same limits as the rigid telekinesis body.
	constexpr double RagdollGripTimeout = 0.35;
	constexpr double RagdollReachCm = 700.;
	constexpr double RagdollAnchorToleranceCm = 6.;
	/** Mass that the spring may act on directly at the held bone, in multiples of that bone's body.
	 *  A larger share on a light hand makes the explicit damping step unstable. */
	constexpr double AnchorMassRatio = 3.;
	/** Part of an incomplete team's pull that acts on the held bone itself. The full force on a light
	 *  hand would stretch the joints, while a torso needs most of it to move visibly. */
	double StrainBoneShare(double BoneMassKg)
	{
		return FMath::GetMappedRangeValueClamped(FVector2D(2., 10.), FVector2D(0.5, 0.95), BoneMassKg);
	}

	bool CanReachBone(const APawn* Pawn, const FVector& Anchor)
	{
		return IsValid(Pawn) && IsValid(Pawn->GetController())
			&& FVector::DistSquared(Pawn->GetPawnViewLocation(), Anchor) <= FMath::Square(RagdollReachCm);
	}
}

ALomRagdollTKBody::ALomRagdollTKBody()
{
	SetReplicateMovement(false);
	UStaticMeshComponent* Cube = GetMesh();
	Cube->SetSimulatePhysics(false);
	Cube->SetCollisionProfileName(TEXT("NoCollision"));
	Cube->SetVisibility(false);
}

ALomRagdollTKBody* ALomRagdollTKBody::SpawnFor(AActor* InTarget)
{
	if (!IsValid(InTarget) || !InTarget->HasAuthority()
		|| !InTarget->FindComponentByClass<ULomRagdollSyncComponent>()) return nullptr;
	const FTransform Transform(InTarget->GetActorLocation());
	auto* Body = InTarget->GetWorld()->SpawnActorDeferred<ALomRagdollTKBody>(StaticClass(), Transform,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Body) return nullptr;
	Body->Target = InTarget;
	Body->UpdateQuorum();
	Body->FinishSpawning(Transform);
	return Body;
}

void ALomRagdollTKBody::UpdateQuorum()
{
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	if (!Ragdoll) return;
	MinGrabbers = CVarRagdollSolo.GetValueOnGameThread() ? 1
		: LomTKCarryRules::RequiredGrabbers(Ragdoll->GetCarryMass());
}

void ALomRagdollTKBody::SetSolo(const UWorld* World, bool bSolo)
{
	CVarRagdollSolo->Set(bSolo ? 1 : 0, ECVF_SetByConsole);
	for (TActorIterator<ALomRagdollTKBody> It(World); It; ++It)
	{
		if (!It->HasAuthority()) continue;
		It->UpdateQuorum();
		// A present holder starts or stops lifting at once.
		It->PublishBoneGrips();
	}
}

ULomRagdollSyncComponent* ALomRagdollTKBody::GetRagdoll() const
{
	return IsValid(Target) ? Target->FindComponentByClass<ULomRagdollSyncComponent>() : nullptr;
}

void ALomRagdollTKBody::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ALomRagdollTKBody, Target);
	DOREPLIFETIME(ALomRagdollTKBody, GripBodies);
}

void ALomRagdollTKBody::ApplyTrial()
{
	// The base would configure mass, quorum and colour of a visible test cube.
}

bool ALomRagdollTKBody::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
	return IsValid(Target) && Target->IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation);
}

bool ALomRagdollTKBody::MatchesHit(const FHitResult& Hit) const
{
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	return Ragdoll && Ragdoll->IsRagdoll() && Hit.GetActor() == Target && Hit.GetComponent() == Ragdoll->GetMesh();
}

bool ALomRagdollTKBody::IsAvailableForGrip() const
{
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	return Ragdoll && Ragdoll->IsRagdoll() && !Target->IsActorBeingDestroyed() && !Target->IsHidden();
}

const UPrimitiveComponent* ALomRagdollTKBody::GetTargetComponent() const
{
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	return Ragdoll && Ragdoll->IsRagdoll() ? Ragdoll->GetMesh() : nullptr;
}

FTransform ALomRagdollTKBody::GetVisualTransform() const
{
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	return Ragdoll && Ragdoll->GetBodyCount() ? Ragdoll->GetBodyTransform(0) : GetActorTransform();
}

FVector ALomRagdollTKBody::GetGripLocation(int32 Index) const
{
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	return Ragdoll && LocalAnchors.IsValidIndex(Index) && GripBodies.IsValidIndex(Index)
		? Ragdoll->GetBodyTransform(GripBodies[Index]).TransformPosition(LocalAnchors[Index])
		: GetVisualTransform().GetLocation();
}

int32 ALomRagdollTKBody::FindBoneGrip(const APawn* Pawn, uint32 GripId) const
{
	return BoneGrips.IndexOfByPredicate([Pawn, GripId](const FBoneGrip& Grip)
	{
		return Grip.Pawn.Get() == Pawn && Grip.Id == GripId;
	});
}

bool ALomRagdollTKBody::HasGrip(const APawn* Pawn, uint32 GripId) const
{
	return IsValid(Pawn) && FindBoneGrip(Pawn, GripId) != INDEX_NONE;
}

FVector ALomRagdollTKBody::AnchorLocation(const FBoneGrip& Grip) const
{
	return GetRagdoll()->GetBodyTransform(Grip.Body).TransformPosition(Grip.Anchor);
}

bool ALomRagdollTKBody::TryGrip(APawn* Pawn, uint32 GripId, const FVector& WorldAnchor, const FVector& Goal)
{
	if (!HasAuthority() || !IsAvailableForGrip() || !GripId || WorldAnchor.ContainsNaN() || Goal.ContainsNaN()
		|| !CanReachBone(Pawn, WorldAnchor)
		|| BoneGrips.ContainsByPredicate([Pawn](const FBoneGrip& Grip) { return Grip.Pawn.Get() == Pawn; }))
	{
		return false;
	}
	// The hit's bone name is not part of the shared grip interface. Find the touched body here.
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	int32 Closest = INDEX_NONE;
	float ClosestSq = FMath::Square(RagdollAnchorToleranceCm);
	for (int32 I = 0; I < Ragdoll->GetBodyCount(); ++I)
	{
		const FBodyInstance* Body = Ragdoll->GetSimulatedBody(I);
		float DistanceSq = 0.f;
		FVector Point;
		if (Body && Body->GetSquaredDistanceToBody(WorldAnchor, DistanceSq, Point) && DistanceSq < ClosestSq)
		{
			Closest = I;
			ClosestSq = DistanceSq;
		}
	}
	if (Closest == INDEX_NONE) return false;

	FBoneGrip& Grip = BoneGrips.AddDefaulted_GetRef();
	Grip.Pawn = Pawn;
	Grip.Id = GripId;
	Grip.Body = Closest;
	Grip.Anchor = Ragdoll->GetBodyTransform(Closest).InverseTransformPosition(WorldAnchor);
	Grip.Goal = Goal;
	Grip.LastUpdate = GetWorld()->GetTimeSeconds();
	PublishBoneGrips();
	return true;
}

bool ALomRagdollTKBody::UpdateGrip(APawn* Pawn, uint32 GripId, const FVector& Goal, FVector2D RotationDelta)
{
	const int32 Index = FindBoneGrip(Pawn, GripId);
	if (!HasAuthority() || Index == INDEX_NONE || Goal.ContainsNaN()) return false;
	BoneGrips[Index].Goal = Goal;
	BoneGrips[Index].LastUpdate = GetWorld()->GetTimeSeconds();
	return true;
}

void ALomRagdollTKBody::ReleaseGrip(APawn* Pawn, uint32 GripId)
{
	const int32 Index = FindBoneGrip(Pawn, GripId);
	if (!HasAuthority() || Index == INDEX_NONE) return;
	BoneGrips.RemoveAt(Index);
	PublishBoneGrips();
}

bool ALomRagdollTKBody::RequestThrow(APawn* Pawn, uint32 GripId, const FVector& Direction,
	double AbilityImpulse, FSimpleDelegate OnThrown)
{
	if (!HasAuthority() || !HasGrip(Pawn, GripId) || !IsAvailableForGrip() || Direction.ContainsNaN()
		|| !Direction.IsNormalized() || !FMath::IsFinite(AbilityImpulse) || AbilityImpulse < 0.
		|| BoneGrips.Num() < MinGrabbers) return false;
	const double Now = GetWorld()->GetTimeSeconds();
	if (PendingThrowCount && Now >= ThrowDeadline) ClearBoneVotes();
	FBoneGrip& Grip = BoneGrips[FindBoneGrip(Pawn, GripId)];
	if (!Grip.ThrowDirection.IsZero()) return false;
	if (!PendingThrowCount) ThrowDeadline = Now + ThrowWindowSeconds;
	Grip.ThrowDirection = Direction;
	Grip.AbilityImpulse = AbilityImpulse;
	Grip.OnThrown = MoveTemp(OnThrown);
	++PendingThrowCount;
	ForceNetUpdate();
	// Commit with the last vote. A release sent right after it must not cancel the throw.
	return PendingThrowCount < MinGrabbers || ResolveBoneThrow();
}

void ALomRagdollTKBody::ClearBoneVotes()
{
	for (FBoneGrip& Grip : BoneGrips)
	{
		Grip.ThrowDirection = FVector::ZeroVector;
		Grip.AbilityImpulse = 0.;
		Grip.OnThrown.Unbind();
	}
	PendingThrowCount = 0;
	ForceNetUpdate();
}

bool ALomRagdollTKBody::ResolveBoneThrow()
{
	FVector Sum = FVector::ZeroVector;
	double TotalImpulse = 0.;
	for (const FBoneGrip& Grip : BoneGrips)
	{
		Sum += Grip.ThrowDirection;
		TotalImpulse += Grip.AbilityImpulse;
	}
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	const double Mass = Ragdoll->GetMesh()->GetMass();
	// Players who throw in opposite directions keep holding.
	if (!Sum.Normalize(0.01) || Mass <= 0.)
	{
		ClearBoneVotes();
		return false;
	}
	// Average the charges as the rigid body does. The arena sends no impulse.
	const double Speed = TotalImpulse > 0.
		? FMath::Min(TotalImpulse / PendingThrowCount / Mass, double(ThrowSpeed)) : ThrowSpeed;
	TArray<FSimpleDelegate, TInlineAllocator<4>> Completed;
	for (FBoneGrip& Grip : BoneGrips)
		if (Grip.OnThrown.IsBound()) Completed.Add(MoveTemp(Grip.OnThrown));
	BoneGrips.Reset();
	PublishBoneGrips();
	// The same change of speed in every body throws the ragdoll as a whole.
	for (int32 I = 0; I < Ragdoll->GetBodyCount(); ++I)
	{
		if (FBodyInstance* Body = Ragdoll->GetSimulatedBody(I)) Body->AddImpulse(Sum * Speed, true);
	}
	++ThrowCount;
	// Paying the cost can run gameplay callbacks. Finish the throw first.
	for (auto& Callback : Completed) Callback.ExecuteIfBound();
	return true;
}

void ALomRagdollTKBody::PublishBoneGrips()
{
	LocalAnchors.Reset(BoneGrips.Num());
	GripBodies.Reset(BoneGrips.Num());
	Holders.Reset(BoneGrips.Num());
	if (BoneGrips.Num() < MinGrabbers && PendingThrowCount) ClearBoneVotes();
	PendingThrowCount = 0;
	for (const FBoneGrip& Grip : BoneGrips)
	{
		LocalAnchors.Add(Grip.Anchor);
		GripBodies.Add(uint8(Grip.Body));
		Holders.Add(Grip.Pawn.Get());
		if (!Grip.ThrowDirection.IsZero()) ++PendingThrowCount;
	}
	if (ULomRagdollSyncComponent* Ragdoll = GetRagdoll())
	{
		// Too few carriers still tug at the body, so it stays awake until the last one lets go.
		const bool bLifted = BoneGrips.Num() >= MinGrabbers;
		Ragdoll->SetHeld(bLifted, !bLifted && !BoneGrips.IsEmpty()
			&& LomTKCarryRules::StrainForceLimit(GetWorld()->GetGravityZ()) > 0.);
	}
	SetActorTickEnabled(!BoneGrips.IsEmpty());
	RefreshGripEffects();
	ForceNetUpdate();
}

void ALomRagdollTKBody::EndPlay(const EEndPlayReason::Type Reason)
{
	if (HasAuthority() && !BoneGrips.IsEmpty())
	{
		BoneGrips.Reset();
		if (ULomRagdollSyncComponent* Ragdoll = GetRagdoll()) Ragdoll->SetHeld(false);
	}
	SetGripGlow(false);
	Super::EndPlay(Reason);
}

void ALomRagdollTKBody::SetGripGlow(bool bGlow)
{
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	USkeletalMeshComponent* Skin = Ragdoll ? Ragdoll->GetMesh() : nullptr;
	UMaterialInterface* Glow = ULomTKBeamComponent::GetGlowMaterial();
	if (!IsValid(Skin) || !Glow || bGlowing == bGlow) return;
	bGlowing = bGlow;
	if (bGlow)
	{
		PreviousOverlay = Skin->GetOverlayMaterial();
		Skin->SetOverlayMaterial(Glow);
	}
	else
	{
		if (Skin->GetOverlayMaterial() == Glow) Skin->SetOverlayMaterial(PreviousOverlay);
		PreviousOverlay = nullptr;
	}
}

FVector ALomRagdollTKBody::LimitGoal(const FVector& Anchor, const FVector& Goal) const
{
	// Test only the held part. A box around all limbs would catch on every door frame.
	constexpr double PreloadCm = 10.;
	constexpr double RadiusCm = 6.;
	const FVector Delta = Goal - Anchor;
	const double Distance = Delta.Size();
	if (Distance <= PreloadCm) return Goal;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(LomRagdollGoal), false, Target);
	FHitResult Hit;
	if (!GetWorld()->SweepSingleByChannel(Hit, Anchor, Goal, FQuat::Identity, ECC_PhysicsBody,
		FCollisionShape::MakeSphere(RadiusCm), Query) || Hit.bStartPenetrating) return Goal;
	// Slide along the surface and keep a small push against it, so a door can still open.
	const FVector Rest = FVector::VectorPlaneProject(Goal - Hit.Location, Hit.ImpactNormal);
	return Hit.Location + Rest - Hit.ImpactNormal * FMath::Min(PreloadCm, Distance);
}

void ALomRagdollTKBody::Tick(float DeltaSeconds)
{
	// The base simulates one rigid mesh. Only the actor's own tick is shared.
	AActor::Tick(DeltaSeconds);
	LastStrainCount = 0;
	if (!HasAuthority() || DeltaSeconds <= 0.f) return;

	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	if (!IsAvailableForGrip())
	{
		BoneGrips.Reset();
		PublishBoneGrips();
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bSupported = BoneGrips.Num() >= MinGrabbers;
	const int32 Removed = BoneGrips.RemoveAll([&](FBoneGrip& Grip)
	{
		const FVector Anchor = AnchorLocation(Grip);
		Grip.FarSeconds = bSupported && FVector::DistSquared(Anchor, Grip.Goal) > FMath::Square(double(BreakDistance))
			? Grip.FarSeconds + DeltaSeconds : 0.f;
		return Now - Grip.LastUpdate > RagdollGripTimeout || Grip.FarSeconds >= BreakSeconds
			|| !CanReachBone(Grip.Pawn.Get(), Anchor);
	});
	if (Removed) PublishBoneGrips();
	if (PendingThrowCount && Now >= ThrowDeadline) ClearBoneVotes();
	if (BoneGrips.IsEmpty()) return;
	if (BoneGrips.Num() < MinGrabbers) return ApplyBoneStrain(DeltaSeconds);

	double TotalMass = 0.;
	FVector Momentum = FVector::ZeroVector;
	for (int32 I = 0; I < Ragdoll->GetBodyCount(); ++I)
	{
		if (const FBodyInstance* Body = Ragdoll->GetSimulatedBody(I))
		{
			TotalMass += Body->GetBodyMass();
			Momentum += Body->GetUnrealWorldVelocity() * Body->GetBodyMass();
		}
	}
	if (TotalMass <= 0.) return;
	const FVector CenterVelocity = Momentum / TotalMass;
	const double Gravity = -GetWorld()->GetGravityZ();
	const double Share = 1. / BoneGrips.Num();
	// Soften the spring at low frame rates.
	const double Gain = 1. / (1. + DeltaSeconds * (Damping + Stiffness * DeltaSeconds));

	FVector Common = FVector::ZeroVector;
	for (const FBoneGrip& Grip : BoneGrips)
	{
		FBodyInstance* Bone = Ragdoll->GetSimulatedBody(Grip.Body);
		if (!Bone) continue;
		const FVector Anchor = AnchorLocation(Grip);
		const FVector Pull = (LimitGoal(Anchor, Grip.Goal) - Anchor) * Stiffness;
		const double AnchorMass = FMath::Min(Bone->GetBodyMass() * AnchorMassRatio, TotalMass * Share);
		const FVector AtBone = (Gain * (Pull - Damping * Bone->GetUnrealWorldVelocityAtPoint(Anchor)))
			.GetClampedToMaxSize(MaxAcceleration);
		const FVector Hanging(0., 0., (1. - WeightSupport) * TotalMass * Gravity * Share);
		Bone->AddForceAtPosition(AtBone * AnchorMass + Hanging, Anchor);
		Common += (Gain * (Pull - Damping * CenterVelocity)).GetClampedToMaxSize(MaxAcceleration) * Share;
	}
	Common.Z += WeightSupport * Gravity;
	for (int32 I = 0; I < Ragdoll->GetBodyCount(); ++I)
	{
		if (FBodyInstance* Body = Ragdoll->GetSimulatedBody(I)) Body->AddForce(Common, true, true);
	}
}

void ALomRagdollTKBody::ApplyBoneStrain(float DeltaSeconds)
{
	const ULomRagdollSyncComponent* Ragdoll = GetRagdoll();
	const double Limit = LomTKCarryRules::StrainForceLimit(GetWorld()->GetGravityZ());
	const double TotalMass = Ragdoll->GetMesh()->GetMass();
	if (Limit <= 0. || TotalMass <= 0.) return;
	FVector Common = FVector::ZeroVector;
	for (const FBoneGrip& Grip : BoneGrips)
	{
		FBodyInstance* Bone = Ragdoll->GetSimulatedBody(Grip.Body);
		if (!Bone) continue;
		const FVector Anchor = AnchorLocation(Grip);
		const double AnchorMass = FMath::Min(Bone->GetBodyMass() * AnchorMassRatio, TotalMass / BoneGrips.Num());
		FVector Force = LomTKCarryRules::StrainForce(LimitGoal(Anchor, Grip.Goal) - Anchor,
			Bone->GetUnrealWorldVelocityAtPoint(Anchor), AnchorMass, DeltaSeconds, Limit);
		if (IsStandingOn(Grip.Pawn.Get(), Target)) Force.Z = FMath::Min(Force.Z, 0.);
		const double Share = StrainBoneShare(Bone->GetBodyMass());
		Bone->AddForceAtPosition(Force * Share, Anchor);
		Common += Force * ((1. - Share) / TotalMass);
		++LastStrainCount;
	}
	for (int32 I = 0; I < Ragdoll->GetBodyCount(); ++I)
	{
		if (FBodyInstance* Body = Ragdoll->GetSimulatedBody(I)) Body->AddForce(Common, true, true);
	}
}
