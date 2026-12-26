#include "Telekinesis/LomRagdollSyncComponent.h"

#include "Animation/AnimNodeBase.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Telekinesis/LomRagdollTKBody.h"

DEFINE_LOG_CATEGORY_STATIC(LogLomRagdoll, Log, All);

namespace
{
	constexpr float RestingTickSeconds = 0.1f;
	/** No ragdoll travels this far between two sends. Clients jump instead of gliding. */
	constexpr double TeleportCm = 500.;
}

void FLomRagdollAnimProxy::PreUpdate(UAnimInstance* Instance, float DeltaSeconds)
{
	Super::PreUpdate(Instance, DeltaSeconds);
	LocalPose = CastChecked<ULomRagdollAnimInstance>(Instance)->LocalPose;
}

bool FLomRagdollAnimProxy::Evaluate(FPoseContext& Output)
{
	Output.ResetToRefPose();
	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
	{
		const int32 MeshBone = Bones.MakeMeshPoseIndex(Bone).GetInt();
		if (LocalPose.IsValidIndex(MeshBone)) Output.Pose[Bone] = LocalPose[MeshBone];
	}
	return true;
}

ULomRagdollSyncComponent::ULomRagdollSyncComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void ULomRagdollSyncComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ULomRagdollSyncComponent, Snapshot);
}

USkeletalMeshComponent* ULomRagdollSyncComponent::GetMesh() const
{
	const AActor* Owner = GetOwner();
	if (const auto* Character = Cast<ACharacter>(Owner)) return Character->GetMesh();
	return Owner ? Owner->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
}

void ULomRagdollSyncComponent::BeginPlay()
{
	Super::BeginPlay();
	// The server reads bodies after the physics step. Clients set bones before animation runs.
	if (GetOwner()->HasAuthority()) SetTickGroup(TG_PostPhysics);
	else if (Snapshot.IsActive()) OnRep_Snapshot();
}

void ULomRagdollSyncComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	SetComponentTickEnabled(false);
	if (IsValid(Handle)) Handle->Destroy();
	Super::EndPlay(Reason);
}

bool ULomRagdollSyncComponent::ResolveBodies()
{
	const USkeletalMeshComponent* Mesh = GetMesh();
	const USkeletalMesh* Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const UPhysicsAsset* Physics = Mesh ? Mesh->GetPhysicsAsset() : nullptr;
	if (!Asset || !Physics || !Mesh->IsRegistered()) return false;

	Bodies.Reset();
	for (const USkeletalBodySetup* Setup : Physics->SkeletalBodySetups)
	{
		if (!Setup) continue;
		const int32 Bone = Asset->GetRefSkeleton().FindBoneIndex(Setup->BoneName);
		if (Bone != INDEX_NONE) Bodies.Add({Setup->BoneName, Bone});
	}
	Bodies.Sort([](const FBody& A, const FBody& B) { return A.BoneIndex < B.BoneIndex; });
	return !Bodies.IsEmpty();
}

FBodyInstance* ULomRagdollSyncComponent::GetSimulatedBody(int32 Index) const
{
	USkeletalMeshComponent* Mesh = GetMesh();
	return Mesh && bEntered && GetOwner()->HasAuthority() && Bodies.IsValidIndex(Index)
		? Mesh->GetBodyInstance(Bodies[Index].Bone) : nullptr;
}

FTransform ULomRagdollSyncComponent::GetBodyTransform(int32 Index) const
{
	if (const FBodyInstance* Body = GetSimulatedBody(Index)) return Body->GetUnrealWorldTransform();
	const USkeletalMeshComponent* Mesh = GetMesh();
	return Mesh && Bodies.IsValidIndex(Index)
		? Mesh->GetSocketTransform(Bodies[Index].Bone, RTS_World) : FTransform::Identity;
}

void ULomRagdollSyncComponent::StartRagdoll()
{
	if (!GetOwner()->HasAuthority() || bEntered) return;
	if (!ResolveBodies())
	{
		UE_LOG(LogLomRagdoll, Warning, TEXT("%s has no registered skeletal mesh with a physics asset"), *GetNameSafe(GetOwner()));
		return;
	}
	EnterRagdoll();
	++Snapshot.Epoch;
	Wake();
	Publish(false);
	if (bCarryWithTelekinesis && !IsValid(Handle)) Handle = ALomRagdollTKBody::SpawnFor(GetOwner());
	UE_LOG(LogLomRagdoll, Log, TEXT("Ragdoll start owner=%s bodies=%d kg=%.1f"),
		*GetNameSafe(GetOwner()), Bodies.Num(), GetMesh()->GetMass());
}

bool ULomRagdollSyncComponent::FindStandLocation(FVector& Out) const
{
	auto* Character = CastChecked<ACharacter>(GetOwner());
	UCapsuleComponent* Capsule = Character->GetCapsuleComponent();
	const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const FVector Root = GetBodyTransform(0).GetLocation();
	constexpr double MaxDropCm = 300.;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(LomRagdollStand), false, Character);
	FHitResult Floor;
	const bool bFloor = GetWorld()->LineTraceSingleByChannel(Floor, Root + FVector(0, 0, 5.),
		Root - FVector(0, 0, MaxDropCm), ECC_Pawn, Query);
	Out = bFloor ? Floor.ImpactPoint + FVector(0, 0, HalfHeight + 2.) : Root;
	// The encroachment test needs a colliding capsule. Nothing moves during this call.
	Capsule->SetCollisionEnabled(SavedCapsuleCollision);
	const bool bFits = GetWorld()->FindTeleportSpot(Character, Out, Character->GetActorRotation());
	Capsule->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	return bFits;
}

bool ULomRagdollSyncComponent::StopRagdoll()
{
	if (!GetOwner()->HasAuthority() || !bEntered) return false;
	if (GetOwner()->IsA<ACharacter>())
	{
		FVector Stand;
		if (!FindStandLocation(Stand)) return false;
		GetOwner()->SetActorLocation(Stand, false, nullptr, ETeleportType::TeleportPhysics);
	}
	LeaveRagdoll();
	GetOwner()->FlushNetDormancy();
	Snapshot.Rotations.Reset();
	Snapshot.bResting = false;
	GetOwner()->ForceNetUpdate();
	UE_LOG(LogLomRagdoll, Log, TEXT("Ragdoll stop owner=%s at %s"),
		*GetNameSafe(GetOwner()), *GetOwner()->GetActorLocation().ToCompactString());
	return true;
}

void ULomRagdollSyncComponent::EnterRagdoll()
{
	AActor* Owner = GetOwner();
	USkeletalMeshComponent* Mesh = GetMesh();
	bEntered = true;
	SavedProfile = Mesh->GetCollisionProfileName();
	SavedParent = Mesh->GetAttachParent();
	SavedSocket = Mesh->GetAttachSocketName();
	SavedRelative = Mesh->GetRelativeTransform();
	SavedTickOption = Mesh->VisibilityBasedAnimTickOption;

	if (auto* Character = Cast<ACharacter>(Owner))
	{
		SavedCapsuleCollision = Character->GetCapsuleComponent()->GetCollisionEnabled();
		Character->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		UCharacterMovementComponent* Move = Character->GetCharacterMovement();
		SavedSmoothing = uint8(Move->NetworkSmoothingMode);
		// Smoothing offsets the mesh from the capsule and would fight the replicated pose.
		Move->NetworkSmoothingMode = ENetworkSmoothingMode::Disabled;
		Move->StopMovementImmediately();
		Move->DisableMovement();
		Move->SetComponentTickEnabled(false);
	}
	Mesh->SetCollisionProfileName(TEXT("Ragdoll"));
	// The profile ignores Visibility, but telekinesis finds its targets on that channel.
	Mesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	if (Owner->HasAuthority())
	{
		// The pose already contains the position. Clients move the actor themselves.
		bSavedReplicateMovement = Owner->IsReplicatingMovement();
		Owner->SetReplicateMovement(false);
		Mesh->SetAllUseCCD(true);
		// The actor follows the root body. An attached mesh would be moved again by the actor,
		// and every tick would throw the bodies further away.
		Mesh->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		Mesh->SetSimulatePhysics(true);
		ApplyMass();
		SetDamping(FreeDamping);
	}
	else
	{
		SavedAnimClass = Mesh->GetAnimClass();
		const auto* Single = Mesh->GetSingleNodeInstance();
		SavedAnimation = Single ? Single->GetAnimationAsset() : nullptr;
		Mesh->SetSimulatePhysics(false);
		Mesh->SetUsingAbsoluteLocation(true);
		Mesh->SetUsingAbsoluteRotation(true);
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Mesh->SetAnimInstanceClass(ULomRagdollAnimInstance::StaticClass());
		Mesh->AddTickPrerequisiteComponent(this);
	}
}

void ULomRagdollSyncComponent::LeaveRagdoll()
{
	AActor* Owner = GetOwner();
	USkeletalMeshComponent* Mesh = GetMesh();
	bEntered = false;
	bHeld = false;
	bPulled = false;
	SetComponentTickEnabled(false);
	Timeline.Reset();
	if (!Mesh) return;
	if (Owner->HasAuthority())
	{
		Mesh->SetSimulatePhysics(false);
		Owner->SetReplicateMovement(bSavedReplicateMovement);
	}
	else
	{
		Mesh->RemoveTickPrerequisiteComponent(this);
		Mesh->SetUsingAbsoluteLocation(false);
		Mesh->SetUsingAbsoluteRotation(false);
		if (SavedAnimation) Mesh->PlayAnimation(SavedAnimation, true);
		else Mesh->SetAnimInstanceClass(SavedAnimClass);
	}
	if (SavedParent.IsValid() && Mesh->GetAttachParent() != SavedParent.Get())
		Mesh->AttachToComponent(SavedParent.Get(), FAttachmentTransformRules::KeepRelativeTransform, SavedSocket);
	if (SavedParent.IsValid()) Mesh->SetRelativeTransform(SavedRelative, false, nullptr, ETeleportType::TeleportPhysics);
	Mesh->SetCollisionProfileName(SavedProfile);
	Mesh->VisibilityBasedAnimTickOption = SavedTickOption;
	if (auto* Character = Cast<ACharacter>(Owner))
	{
		Character->GetCapsuleComponent()->SetCollisionEnabled(SavedCapsuleCollision);
		UCharacterMovementComponent* Move = Character->GetCharacterMovement();
		Move->NetworkSmoothingMode = ENetworkSmoothingMode(SavedSmoothing);
		Move->SetComponentTickEnabled(true);
		if (Owner->HasAuthority()) Move->SetMovementMode(MOVE_Falling);
	}
}

void ULomRagdollSyncComponent::ApplyMass()
{
	const double Current = GetMesh()->GetMass();
	if (MassKg <= 0.f || Current <= 0.) return;
	// Relative to the present mass, so a second ragdoll does not change it again.
	const double Factor = MassKg / Current;
	for (int32 I = 0; I < Bodies.Num(); ++I)
	{
		FBodyInstance* Body = GetSimulatedBody(I);
		if (!Body) continue;
		// A mass scale would not affect bodies with a fixed mass in the physics asset.
		Body->SetMassOverride(Body->GetBodyMass() * Factor);
		Body->UpdateMassProperties();
	}
}

float ULomRagdollSyncComponent::GetCarryMass() const
{
	const USkeletalMeshComponent* Mesh = GetMesh();
	return MassKg > 0.f || !Mesh ? MassKg : Mesh->GetMass();
}

void ULomRagdollSyncComponent::SetDamping(const FVector2D& Damping)
{
	for (int32 I = 0; I < Bodies.Num(); ++I)
	{
		if (FBodyInstance* Body = GetSimulatedBody(I))
		{
			Body->LinearDamping = Damping.X;
			Body->AngularDamping = Damping.Y;
			Body->UpdateDampingProperties();
		}
	}
}

void ULomRagdollSyncComponent::SetHeld(bool bInHeld, bool bInPulled)
{
	bInPulled &= !bInHeld;
	if (!GetOwner()->HasAuthority() || !bEntered || (bHeld == bInHeld && bPulled == bInPulled)) return;
	bHeld = bInHeld;
	bPulled = bInPulled;
	SetDamping(bHeld ? HeldDamping : FreeDamping);
	Wake();
}

void ULomRagdollSyncComponent::Wake()
{
	USkeletalMeshComponent* Mesh = GetMesh();
	if (Mesh) Mesh->WakeAllRigidBodies();
	QuietSeconds = 0.f;
	Stuck.Reset();
	// Send the first moving pose on the next tick.
	SendAccumulator = 1.f;
	SetComponentTickInterval(0.f);
	SetComponentTickEnabled(true);
	if (Snapshot.bResting) UE_LOG(LogLomRagdoll, Log, TEXT("Ragdoll wake owner=%s held=%d"), *GetNameSafe(GetOwner()), bHeld);
	Snapshot.bResting = false;
}

float ULomRagdollSyncComponent::CurrentSendRate() const
{
	const FVector Location = GetOwner()->GetActorLocation();
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		FVector View;
		FRotator Rotation;
		if (!PC) continue;
		PC->GetPlayerViewPoint(View, Rotation);
		if (FVector::DistSquared(View, Location) <= FMath::Square(double(NearDistance))) return SendRate;
	}
	return FMath::Min(FarSendRate, SendRate);
}

void ULomRagdollSyncComponent::Publish(bool bResting)
{
	AActor* Owner = GetOwner();
	Owner->FlushNetDormancy();
	const FVector Previous = Snapshot.Root;
	const bool bHadPose = Snapshot.IsActive();
	Snapshot.Rotations.Reset(Bodies.Num());
	for (int32 I = 0; I < Bodies.Num(); ++I)
	{
		const FTransform Pose = GetBodyTransform(I);
		if (I == 0) Snapshot.Root = Pose.GetLocation();
		Snapshot.Rotations.Add(FLomRagdollSnapshot::PackRotation(Pose.GetRotation()));
	}
	if (bHadPose && FVector::DistSquared(Previous, Snapshot.Root) > FMath::Square(TeleportCm)) ++Snapshot.Epoch;
	Snapshot.ServerMs = uint32(FMath::FloorToInt64(GetWorld()->GetTimeSeconds() * 1000.));
	Snapshot.bResting = bResting;
	++SentCount;
	// The send rate is limited here, whatever update frequency the owner uses for other data.
	Owner->ForceNetUpdate();
}

void ULomRagdollSyncComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	if (GetOwner()->HasAuthority()) TickServer(DeltaTime);
	else TickClient();
}

void ULomRagdollSyncComponent::TickServer(float DeltaTime)
{
	USkeletalMeshComponent* Mesh = GetMesh();
	if (!bEntered || !Mesh) return;
	if (Snapshot.bResting)
	{
		// A hit, an explosion or a door wakes the bodies in Chaos. Nothing is sent until then.
		if (Mesh->IsAnyRigidBodyAwake()) Wake();
		return;
	}

	const FVector Root = GetBodyTransform(0).GetLocation();
	// Relevancy, distance checks and AI all use the actor, so it must follow the body.
	if (Mesh != GetOwner()->GetRootComponent())
		GetOwner()->SetActorLocation(Root, false, nullptr, ETeleportType::TeleportPhysics);

	double MaxSpeedSq = 0.;
	for (int32 I = 0; I < Bodies.Num(); ++I)
	{
		if (const FBodyInstance* Body = GetSimulatedBody(I))
			MaxSpeedSq = FMath::Max(MaxSpeedSq, Body->GetUnrealWorldVelocity().SizeSquared());
	}
	bool bRest = false;
	if (!bHeld && !bPulled)
	{
		QuietSeconds = MaxSpeedSq < FMath::Square(double(RestSpeed)) ? QuietSeconds + DeltaTime : 0.f;
		bRest = QuietSeconds >= RestSeconds || !Mesh->IsAnyRigidBodyAwake();
		switch (Stuck.Step(DeltaTime, Root, StuckWindow, StuckTravel))
		{
		case FLomRagdollStuckFilter::EAction::Calm: SetDamping(StuckDamping); break;
		case FLomRagdollStuckFilter::EAction::Sleep:
			if (!bRest) UE_LOG(LogLomRagdoll, Log, TEXT("Ragdoll stuck, forced to sleep owner=%s speed=%.1f"),
				*GetNameSafe(GetOwner()), FMath::Sqrt(MaxSpeedSq));
			bRest = true;
			break;
		default: break;
		}
	}
	if (bRest)
	{
		Mesh->PutAllRigidBodiesToSleep();
		SetDamping(FreeDamping);
		Publish(true);
		SetComponentTickInterval(RestingTickSeconds);
		UE_LOG(LogLomRagdoll, Log, TEXT("Ragdoll rest owner=%s sent=%d"), *GetNameSafe(GetOwner()), SentCount);
		return;
	}
	const float Interval = 1.f / FMath::Max(1.f, CurrentSendRate());
	SendAccumulator += DeltaTime;
	if (SendAccumulator >= Interval)
	{
		// Keep the remainder for an even rate, but never send a burst after a hitch.
		SendAccumulator = FMath::Fmod(SendAccumulator, Interval);
		Publish(false);
	}
}

void ULomRagdollSyncComponent::OnRep_Snapshot()
{
	if (!HasBegunPlay()) return;
	if (!Snapshot.IsActive())
	{
		if (bEntered) LeaveRagdoll();
		return;
	}
	bPendingJump |= Timeline.Push(Snapshot, GetWorld()->GetTimeSeconds());
	SetComponentTickEnabled(true);
}

void ULomRagdollSyncComponent::TickClient()
{
	if (!bEntered)
	{
		// The mesh asset can arrive after the first pose.
		if (!Timeline.Num() || !ResolveBodies()) return;
		EnterRagdoll();
	}
	FLomRagdollPose Pose;
	bool bSettled = false;
	if (!Timeline.Sample(GetWorld()->GetTimeSeconds(), PlaybackDelay, Pose, bSettled)) return;
	if (Pose.Rotations.Num() != Bodies.Num())
	{
		UE_LOG(LogLomRagdoll, Warning, TEXT("%s received %d bodies, expected %d. Both peers need the same physics asset"),
			*GetNameSafe(GetOwner()), Pose.Rotations.Num(), Bodies.Num());
		SetComponentTickEnabled(false);
		return;
	}
	ShowPose(Pose, bPendingJump);
	bPendingJump = false;
	// Bodies on this machine are kinematic, so the resting pose cannot change without new data.
	if (bSettled) SetComponentTickEnabled(false);
}

void ULomRagdollSyncComponent::ShowPose(const FLomRagdollPose& Pose, bool bJump)
{
	USkeletalMeshComponent* Mesh = GetMesh();
	auto* Anim = Mesh ? Cast<ULomRagdollAnimInstance>(Mesh->GetAnimInstance()) : nullptr;
	if (!Anim) return;
	const FReferenceSkeleton& Skeleton = Mesh->GetSkeletalMeshAsset()->GetRefSkeleton();
	TArray<FTransform>& Local = Anim->LocalPose;
	Local = Skeleton.GetRefBonePose();

	// The component sits on the root body without rotation, so component space rotations
	// equal the received world rotations. Bone lengths always come from the reference pose.
	TArray<FTransform> Component;
	Component.SetNumUninitialized(Local.Num());
	int32 Next = 0;
	for (int32 Bone = 0; Bone < Local.Num(); ++Bone)
	{
		const int32 Parent = Skeleton.GetParentIndex(Bone);
		const FTransform Base = Parent == INDEX_NONE ? FTransform::Identity : Component[Parent];
		Component[Bone] = Local[Bone] * Base;
		if (Next < Bodies.Num() && Bodies[Next].BoneIndex == Bone)
		{
			Component[Bone].SetRotation(Pose.Rotations[Next]);
			if (Next == 0) Component[Bone].SetTranslation(FVector::ZeroVector);
			Local[Bone] = Component[Bone].GetRelativeTransform(Base);
			++Next;
		}
	}
	const ETeleportType Teleport = bJump ? ETeleportType::ResetPhysics : ETeleportType::None;
	if (Mesh != GetOwner()->GetRootComponent())
		GetOwner()->SetActorLocation(Pose.Root, false, nullptr, ETeleportType::TeleportPhysics);
	Mesh->SetWorldLocationAndRotation(Pose.Root, FQuat::Identity, false, nullptr, Teleport);
}
