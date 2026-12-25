// Fill out your copyright notice in the Description page of Project Settings.

#include "LomCharacterMovementComponent.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "Traversal/LomLadder.h"
#include "Traversal/LomTraversalComponent.h"
#include "Traversal/LomZipline.h"

namespace LomCharacterMovement
{
	/**
	 * Actor tag for server-simulated physics actors (e.g. B_Pickupable_Door) that clients cannot push
	 * locally. While a remote client touches one, the server accepts the client's position instead of
	 * correcting it; the server still pushes the actor itself.
	 */
	static const FName AcceptClientPushTag(TEXT("AcceptClientPush"));
}

bool ULomCharacterMovementComponent::IsRemoteClientOnServer() const
{
	return CharacterOwner
		&& CharacterOwner->GetLocalRole() == ROLE_Authority
		&& CharacterOwner->GetRemoteRole() == ROLE_AutonomousProxy
		&& !CharacterOwner->IsLocallyControlled();
}

bool ULomCharacterMovementComponent::IsOwnedPhysicsItem(const FHitResult& Impact) const
{
	const UPrimitiveComponent* ImpactComponent = Impact.GetComponent();
	const AActor* ImpactActor = Impact.GetActor();
	if (!ImpactComponent || !ImpactActor || ImpactActor->GetOwner() != CharacterOwner)
	{
		return false;
	}

	return ImpactComponent->IsSimulatingPhysics(Impact.BoneName);
}

bool ULomCharacterMovementComponent::ShouldAcceptClientPushPosition(const FVector& ClientWorldLocation) const
{
	// The place on a ladder or a zipline is always checked by the server.
	if (IsTraversing() || OwnedPushClientAuthTime <= 0.f || LastOwnedPushTime < 0.0 || !UpdatedComponent || !IsRemoteClientOnServer())
	{
		return false;
	}

	const UWorld* World = GetWorld();
	if (!World || World->GetTimeSeconds() - LastOwnedPushTime > OwnedPushClientAuthTime)
	{
		return false;
	}

	return FVector::DistSquared(ClientWorldLocation, UpdatedComponent->GetComponentLocation()) <= FMath::Square(OwnedPushMaxClientError);
}

void ULomCharacterMovementComponent::ApplyImpactPhysicsForces(const FHitResult& Impact, const FVector& ImpactAcceleration, const FVector& ImpactVelocity)
{
	if (bEnablePhysicsInteraction && Impact.bBlockingHit && IsRemoteClientOnServer() && IsOwnedPhysicsItem(Impact))
	{
		if (const UWorld* World = GetWorld())
		{
			LastOwnedPushTime = World->GetTimeSeconds();
		}

		// The owning client simulates and pushes this item; the server copy follows its replicated transform.
		return;
	}

	// Landing or standing on a physics item: the engine push would point down into the floor.
	if (NoPushFromAboveNormalZ > 0.f && Impact.bBlockingHit && Impact.ImpactNormal.Z >= NoPushFromAboveNormalZ)
	{
		const UPrimitiveComponent* ImpactComponent = Impact.GetComponent();
		if (ImpactComponent && ImpactComponent->IsSimulatingPhysics(Impact.BoneName))
		{
			return;
		}
	}

	// Server-simulated actor the client cannot push locally (door): keep the server push, but trust the client position.
	if (Impact.bBlockingHit && IsRemoteClientOnServer())
	{
		const AActor* ImpactActor = Impact.GetActor();
		if (ImpactActor && ImpactActor->ActorHasTag(LomCharacterMovement::AcceptClientPushTag))
		{
			if (const UWorld* World = GetWorld())
			{
				LastOwnedPushTime = World->GetTimeSeconds();
			}
		}
	}

	Super::ApplyImpactPhysicsForces(Impact, ImpactAcceleration, ImpactVelocity);
}

bool ULomCharacterMovementComponent::ServerCheckClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel, const FVector& ClientWorldLocation, const FVector& RelativeClientLocation, FMovementBaseInterfaceData* ClientMovementBaseInterfaceData, FName ClientBaseBoneName, uint8 ClientMovementMode)
{
	if (ShouldAcceptClientPushPosition(ClientWorldLocation))
	{
		return false;
	}

	return Super::ServerCheckClientError(ClientTimeStamp, DeltaTime, Accel, ClientWorldLocation, RelativeClientLocation, ClientMovementBaseInterfaceData, ClientBaseBoneName, ClientMovementMode);
}

void ULomCharacterMovementComponent::ServerMoveHandleClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel, const FVector& RelativeClientLocation, FMovementBaseInterfaceData* ClientMovementBaseInterfaceData, FName ClientBaseBoneName, uint8 ClientMovementMode)
{
	bAcceptedPushPositionThisMove = false;
	const FVector OldLocation = UpdatedComponent ? UpdatedComponent->GetComponentLocation() : FVector::ZeroVector;
	const FQuat OldRotation = UpdatedComponent ? UpdatedComponent->GetComponentQuat() : FQuat::Identity;

	Super::ServerMoveHandleClientError(ClientTimeStamp, DeltaTime, Accel, RelativeClientLocation, ClientMovementBaseInterfaceData, ClientBaseBoneName, ClientMovementMode);

	// The engine snaps the capsule to the accepted client position without smoothing.
	// On a listen server, smooth the mesh over that snap like a regular remote client move.
	if (bAcceptedPushPositionThisMove && UpdatedComponent && CharacterOwner
		&& IsNetMode(NM_ListenServer) && CharacterOwner->GetRemoteRole() == ROLE_AutonomousProxy)
	{
		const FVector NewLocation = UpdatedComponent->GetComponentLocation();
		if (!NewLocation.Equals(OldLocation))
		{
			SmoothCorrection(OldLocation, OldRotation, NewLocation, UpdatedComponent->GetComponentQuat());
		}
	}

	bAcceptedPushPositionThisMove = false;
}

bool ULomCharacterMovementComponent::ServerShouldUseAuthoritativePosition(float ClientTimeStamp, float DeltaTime, const FVector& Accel, const FVector& ClientWorldLocation, const FVector& RelativeClientLocation, FMovementBaseInterfaceData* ClientMovementBaseInterfaceData, FName ClientBaseBoneName, uint8 ClientMovementMode)
{
	if (ShouldAcceptClientPushPosition(ClientWorldLocation))
	{
		bAcceptedPushPositionThisMove = true;
		return true;
	}

	return Super::ServerShouldUseAuthoritativePosition(ClientTimeStamp, DeltaTime, Accel, ClientWorldLocation, RelativeClientLocation, ClientMovementBaseInterfaceData, ClientBaseBoneName, ClientMovementMode);
}

bool ULomCharacterMovementComponent::ShouldTickRemotePoseEveryFrame() const
{
	if (!bServerTickRemotePoseEveryFrame || !CharacterOwner || !CharacterOwner->GetMesh())
	{
		return false;
	}

	// Server-side copy of a character controlled by a remote client.
	if (CharacterOwner->GetLocalRole() != ROLE_Authority
		|| CharacterOwner->GetRemoteRole() != ROLE_AutonomousProxy
		|| CharacterOwner->IsLocallyControlled())
	{
		return false;
	}

	// Root motion has to stay in sync with client moves.
	return !CharacterOwner->IsPlayingNetworkedRootMotionMontage();
}

void ULomCharacterMovementComponent::TickCharacterPose(float DeltaTime)
{
	if (ShouldTickRemotePoseEveryFrame())
	{
		// Skip the per-move tick and let the mesh tick its own pose every frame.
		// The engine sets the flag again on possession changes, so clear it on every move.
		CharacterOwner->GetMesh()->bOnlyAllowAutonomousTickPose = false;
		return;
	}

	// Engine behaviour: restore the flag (e.g. a root motion montage started) and tick per move.
	if (CharacterOwner && CharacterOwner->GetMesh())
	{
		CharacterOwner->UpdateMeshAllowAutonomousTickPose();
	}

	Super::TickCharacterPose(DeltaTime);
}

// Ladders and ziplines

/** Adds climb input and release to the moves the client sends and replays. */
class FSavedMove_LomCharacter : public FSavedMove_Character
{
	using Super = FSavedMove_Character;

public:
	virtual void Clear() override
	{
		Super::Clear();
		ClimbInput = 0;
		bWantsRelease = false;
	}

	virtual uint8 GetCompressedFlags() const override
	{
		uint8 Flags = Super::GetCompressedFlags();
		if (bWantsRelease) Flags |= FLAG_Custom_0;
		if (ClimbInput > 0) Flags |= FLAG_Custom_1;
		if (ClimbInput < 0) Flags |= FLAG_Custom_2;
		return Flags;
	}

	virtual bool CanCombineWith(const FSavedMovePtr& NewMove, ACharacter* InCharacter, float MaxDelta) const override
	{
		const FSavedMove_LomCharacter* Other = static_cast<const FSavedMove_LomCharacter*>(NewMove.Get());
		return ClimbInput == Other->ClimbInput && !bWantsRelease && !Other->bWantsRelease
			&& Super::CanCombineWith(NewMove, InCharacter, MaxDelta);
	}

	virtual void SetMoveFor(ACharacter* Character, float InDeltaTime, FVector const& NewAccel, FNetworkPredictionData_Client_Character& ClientData) override
	{
		Super::SetMoveFor(Character, InDeltaTime, NewAccel, ClientData);
		if (const ULomCharacterMovementComponent* Movement = Cast<ULomCharacterMovementComponent>(Character->GetCharacterMovement()))
		{
			ClimbInput = Movement->ClimbInput;
			bWantsRelease = Movement->bWantsRelease;
		}
	}

private:
	int8 ClimbInput = 0;
	bool bWantsRelease = false;
};

class FNetworkPredictionData_Client_LomCharacter : public FNetworkPredictionData_Client_Character
{
public:
	using FNetworkPredictionData_Client_Character::FNetworkPredictionData_Client_Character;

	virtual FSavedMovePtr AllocateNewMove() override
	{
		return MakeShared<FSavedMove_LomCharacter>();
	}
};

void ULomCharacterMovementComponent::SetTraversal(ULomTraversalComponent* InTraversal)
{
	Traversal = InTraversal;
}

FNetworkPredictionData_Client* ULomCharacterMovementComponent::GetPredictionData_Client() const
{
	if (!ClientPredictionData)
	{
		ULomCharacterMovementComponent* MutableThis = const_cast<ULomCharacterMovementComponent*>(this);
		MutableThis->ClientPredictionData = new FNetworkPredictionData_Client_LomCharacter(*this);
	}
	return ClientPredictionData;
}

void ULomCharacterMovementComponent::UpdateFromCompressedFlags(uint8 Flags)
{
	Super::UpdateFromCompressedFlags(Flags);
	bWantsRelease = (Flags & FSavedMove_Character::FLAG_Custom_0) != 0;
	ClimbInput = (Flags & FSavedMove_Character::FLAG_Custom_1) ? 1 : ((Flags & FSavedMove_Character::FLAG_Custom_2) ? -1 : 0);
}

void ULomCharacterMovementComponent::ControlledCharacterMove(const FVector& InputVector, float DeltaSeconds)
{
	bWantsRelease = bReleasePressed;
	bReleasePressed = false;
	ClimbInput = 0;

	if (IsTraversing() && CharacterOwner)
	{
		// Input is built from the body's axes (B_CharacterBase, IA_Move), and here the body does not follow the camera.
		ClimbInput = LomTraversal::GetClimbInput(InputVector, CharacterOwner->GetActorRotation().Yaw);

		const ALomTraversalTarget* Target = Traversal.IsValid() ? Traversal->GetTarget() : nullptr;
		if (AController* Controller = CharacterOwner->GetController(); Controller && Target)
		{
			const FRotator View = Controller->GetControlRotation();
			// Fast enough to feel like a stop, but the view does not jump when the character attaches with its back to the wall.
			constexpr double ReturnSpeed = 540.;
			FRotator Limited = View;
			Limited.Yaw = LomTraversal::LimitViewYaw(View.Yaw, Target->GetFacing().Yaw, Target->ViewYawLimit, ReturnSpeed * DeltaSeconds);
			if (!Limited.Equals(View))
			{
				Controller->SetControlRotation(Limited);
			}
		}
	}

	// Climbing goes with ClimbInput. Acceleration would only make the animation walk.
	Super::ControlledCharacterMove(IsTraversing() ? FVector::ZeroVector : InputVector, DeltaSeconds);
}

void ULomCharacterMovementComponent::UpdateCharacterStateBeforeMovement(float DeltaSeconds)
{
	Super::UpdateCharacterStateBeforeMovement(DeltaSeconds);
	if (bWantsRelease)
	{
		bWantsRelease = false;
		if (IsTraversing())
		{
			LeaveTraversal(false);
		}
	}
}

void ULomCharacterMovementComponent::LeaveTraversal(bool bReachedEnd)
{
	if (!IsTraversing())
	{
		return;
	}
	const ALomZipline* Zipline = Traversal.IsValid() ? Cast<ALomZipline>(Traversal->GetTarget()) : nullptr;
	const FVector ExitVelocity = Zipline
		? Velocity * (bReachedEnd ? Zipline->EndVelocityScale : Zipline->ReleaseVelocityScale)
		: FVector::ZeroVector;
	SetMovementMode(MOVE_Falling);
	Velocity = ExitVelocity;
}

void ULomCharacterMovementComponent::OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode)
{
	Super::OnMovementModeChanged(PreviousMovementMode, PreviousCustomMode);
	if (IsTraversing())
	{
		// A fall ends here: neither its speed nor a pending release may leak into the new mode.
		// A rope caught in a jump keeps the speed along it.
		const ALomZipline* Zipline = Traversal.IsValid() ? Cast<ALomZipline>(Traversal->GetTarget()) : nullptr;
		const FVector Along = Zipline ? Zipline->GetRail().Direction : FVector::ZeroVector;
		Velocity = PreviousMovementMode == MOVE_Falling ? Along * FMath::Max(0., FVector::DotProduct(Velocity, Along)) : FVector::ZeroVector;
		bReleasePressed = false;
	}
	if (ULomTraversalComponent* Component = Traversal.Get())
	{
		Component->HandleMovementModeChanged();
	}
}

void ULomCharacterMovementComponent::PhysicsRotation(float DeltaTime)
{
	// PhysLadder and PhysZipline turn the body themselves.
	if (!IsTraversing())
	{
		Super::PhysicsRotation(DeltaTime);
	}
}

FQuat ULomCharacterMovementComponent::TurnTowards(float Yaw, float DeltaTime) const
{
	constexpr float TurnSpeed = 540.f;
	const FRotator Current(0.f, UpdatedComponent->GetComponentRotation().Yaw, 0.f);
	return FMath::RInterpConstantTo(Current, FRotator(0.f, Yaw, 0.f), DeltaTime, TurnSpeed).Quaternion();
}

void ULomCharacterMovementComponent::PhysCustom(float DeltaTime, int32 Iterations)
{
	if (!IsTraversing())
	{
		Super::PhysCustom(DeltaTime, Iterations);
		return;
	}
	if (DeltaTime < MIN_TICK_TIME || !CharacterOwner || !UpdatedComponent)
	{
		return;
	}
	if (CharacterOwner->GetLocalRole() == ROLE_SimulatedProxy)
	{
		// Other players' input is not known here: continue with the replicated velocity between updates.
		FHitResult Hit;
		SafeMoveUpdatedComponent(Velocity * DeltaTime, UpdatedComponent->GetComponentQuat(), true, Hit);
		return;
	}
	if (IsInCustomMode(ELomCustomMovement::Ladder))
	{
		PhysLadder(DeltaTime);
	}
	else
	{
		PhysZipline(DeltaTime);
	}
}

void ULomCharacterMovementComponent::PhysLadder(float DeltaTime)
{
	const ALomLadder* Ladder = Traversal.IsValid() ? Cast<ALomLadder>(Traversal->GetTarget()) : nullptr;
	if (!Ladder)
	{
		// A correction may bring the mode before the target replicates.
		Velocity = FVector::ZeroVector;
		return;
	}

	TArray<double> Others;
	Ladder->GetOthersAlong(*CharacterOwner, Others);
	const FVector OldLocation = UpdatedComponent->GetComponentLocation();
	const LomTraversal::FLadderStep Step = LomTraversal::StepLadder(Ladder->GetRail(*CharacterOwner), OldLocation, ClimbInput,
		Ladder->ClimbSpeed, Ladder->AttachSpeed, Others, Ladder->GetMinGap(*CharacterOwner), DeltaTime);

	FHitResult Hit(1.f);
	SafeMoveUpdatedComponent(Step.Delta, TurnTowards(Ladder->GetFacing().Yaw, DeltaTime), true, Hit);
	if (!IsTraversing())
	{
		// The hit knocked the character off.
		return;
	}
	const bool bHitFloor = ClimbInput < 0 && Hit.IsValidBlockingHit() && IsWalkable(Hit);
	if (Hit.IsValidBlockingHit())
	{
		SlideAlongSurface(Step.Delta, 1.f - Hit.Time, Hit.Normal, Hit, true);
	}
	if (!IsTraversing())
	{
		return;
	}
	Velocity = (UpdatedComponent->GetComponentLocation() - OldLocation) / DeltaTime;

	if (Step.bReachedTop || Step.bReachedBottom || bHitFloor)
	{
		LeaveTraversal(true);
	}
}

void ULomCharacterMovementComponent::PhysZipline(float DeltaTime)
{
	const ALomZipline* Zipline = Traversal.IsValid() ? Cast<ALomZipline>(Traversal->GetTarget()) : nullptr;
	if (!Zipline)
	{
		Velocity = FVector::ZeroVector;
		return;
	}

	TArray<double> Others;
	Zipline->GetOthersAlong(*CharacterOwner, Others);
	const FLomZiplineRail Rail = Zipline->GetRail();
	const FVector OldLocation = UpdatedComponent->GetComponentLocation();
	const LomTraversal::FZiplineStep Step = LomTraversal::StepZipline(Rail, OldLocation, Velocity, Zipline->StartSpeed,
		Zipline->Acceleration, Zipline->MaxSpeed, Zipline->AttachSpeed, Others, Zipline->GetMinGap(*CharacterOwner), DeltaTime);
	Velocity = Rail.Direction * Step.Speed;

	FHitResult Hit(1.f);
	SafeMoveUpdatedComponent(Step.Delta, TurnTowards(Zipline->GetFacing().Yaw, DeltaTime), true, Hit);
	if (!IsTraversing())
	{
		return;
	}
	if (Hit.IsValidBlockingHit())
	{
		SlideAlongSurface(Step.Delta, 1.f - Hit.Time, Hit.Normal, Hit, true);
		if (!IsTraversing())
		{
			return;
		}
		// Something stands in the way: hanging in front of it forever is worse than a fall.
		constexpr double MinProgress = 0.25;
		const double Wanted = FVector::DotProduct(Step.Delta, Rail.Direction);
		const double Moved = FVector::DotProduct(UpdatedComponent->GetComponentLocation() - OldLocation, Rail.Direction);
		if (Step.bAttached && Moved < Wanted * MinProgress)
		{
			Velocity = FVector::ZeroVector;
			LeaveTraversal(false);
			return;
		}
	}
	if (Step.bReachedEnd)
	{
		LeaveTraversal(true);
	}
}
