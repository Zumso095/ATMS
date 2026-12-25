#include "Traversal/LomTraversalComponent.h"

#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Character/LomCharacterMovementComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "EnhancedInputComponent.h"
#include "EngineUtils.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "Equipment/LomQuickBarComponent.h"
#include "FMODAudioComponent.h"
#include "FMODBlueprintStatics.h"
#include "FMODEvent.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayEffect.h"
#include "Net/UnrealNetwork.h"
#include "Traversal/LomLadder.h"
#include "Traversal/LomTraversalTarget.h"
#include "Traversal/LomZipline.h"

ULomTraversalComponent::ULomTraversalComponent()
{
	// Before physics moves the items that may hit the character.
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	SetIsReplicatedByDefault(true);
}

void ULomTraversalComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ULomTraversalComponent, Target);
	DOREPLIFETIME_CONDITION(ULomTraversalComponent, bKnockedOff, COND_OwnerOnly);
}

void ULomTraversalComponent::BeginPlay()
{
	Super::BeginPlay();
	if (ULomCharacterMovementComponent* Movement = GetMovement())
	{
		Movement->SetTraversal(this);
	}
}

void ULomTraversalComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	EndServerState();
	StopCosmetics();
	SetCatchTarget(nullptr);
	UnbindReleaseInput();
	if (Target)
	{
		Target->RemoveUser(this);
	}
	if (ULomCharacterMovementComponent* Movement = GetMovement())
	{
		Movement->SetTraversal(nullptr);
	}
	Super::EndPlay(Reason);
}

ACharacter* ULomTraversalComponent::GetCharacter() const
{
	return Cast<ACharacter>(GetOwner());
}

ULomCharacterMovementComponent* ULomTraversalComponent::GetMovement() const
{
	const ACharacter* Character = GetCharacter();
	return Character ? Cast<ULomCharacterMovementComponent>(Character->GetCharacterMovement()) : nullptr;
}

UAbilitySystemComponent* ULomTraversalComponent::GetAbilitySystem() const
{
	return UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner());
}

bool ULomTraversalComponent::IsOnLadder() const
{
	const ULomCharacterMovementComponent* Movement = GetMovement();
	return Movement && Movement->IsInCustomMode(ELomCustomMovement::Ladder);
}

bool ULomTraversalComponent::IsOnZipline() const
{
	const ULomCharacterMovementComponent* Movement = GetMovement();
	return Movement && Movement->IsInCustomMode(ELomCustomMovement::Zipline);
}

bool ULomTraversalComponent::CanStart() const
{
	const ULomCharacterMovementComponent* Movement = GetMovement();
	const UWorld* World = GetWorld();
	if (!Movement || !World || Target || bKnockedOff || World->GetTimeSeconds() - EndTime < ReattachDelay)
	{
		return false;
	}
	// A dead or otherwise disabled character has no movement mode.
	if (!Movement->IsMovingOnGround() && !Movement->IsFalling())
	{
		return false;
	}
	const UAbilitySystemComponent* ASC = GetAbilitySystem();
	const UHealthAttributeSet* Health = ASC ? ASC->GetSet<UHealthAttributeSet>() : nullptr;
	return !Health || Health->GetHealthMax() <= 0.f || Health->GetHealth() > 0.f;
}

bool ULomTraversalComponent::TryStart(ALomTraversalTarget* NewTarget)
{
	ACharacter* Character = GetCharacter();
	ULomCharacterMovementComponent* Movement = GetMovement();
	if (!Character || !Character->HasAuthority() || !NewTarget || !CanStart())
	{
		return false;
	}
	if (!NewTarget->IsUsable() || !NewTarget->IsInReach(*Character) || !NewTarget->HasPlaceFor(*Character))
	{
		return false;
	}

	SetTarget(NewTarget);
	Movement->SetMovementMode(MOVE_Custom, static_cast<uint8>(NewTarget->GetMovement()));
	return Target == NewTarget;
}

void ULomTraversalComponent::KnockOff()
{
	if (!Target || !GetOwner()->HasAuthority())
	{
		return;
	}
	// Leaving the custom mode clears Target through HandleMovementModeChanged.
	bKnockedOff = true;
	if (ULomCharacterMovementComponent* Movement = GetMovement(); Movement && Movement->IsTraversing())
	{
		Movement->LeaveTraversal(false);
	}
	else
	{
		SetTarget(nullptr);
	}
}

void ULomTraversalComponent::RequestRelease()
{
	const UWorld* World = GetWorld();
	ULomCharacterMovementComponent* Movement = GetMovement();
	if (World && Movement && Movement->IsTraversing() && World->GetTimeSeconds() - StartTime >= ReleaseInputDelay)
	{
		Movement->RequestTraversalRelease();
	}
}

void ULomTraversalComponent::HandleMovementModeChanged()
{
	const ULomCharacterMovementComponent* Movement = GetMovement();
	if (!Movement || !GetOwner()->HasAuthority())
	{
		return;
	}
	if (Movement->IsMovingOnGround() || Movement->IsSwimming())
	{
		bKnockedOff = false;
	}
	if (Target && !Movement->IsTraversing())
	{
		SetTarget(nullptr);
	}
}

void ULomTraversalComponent::SetTarget(ALomTraversalTarget* NewTarget)
{
	ALomTraversalTarget* OldTarget = Target;
	if (OldTarget == NewTarget)
	{
		return;
	}
	Target = NewTarget;
	if (Target)
	{
		BeginServerState();
	}
	else
	{
		EndServerState();
	}
	TargetChanged(OldTarget);
	GetOwner()->ForceNetUpdate();
}

void ULomTraversalComponent::OnRep_Target(ALomTraversalTarget* OldTarget)
{
	TargetChanged(OldTarget);

	// The owning client does not receive its own movement mode, only corrections. Follow the server at once.
	const ACharacter* Character = GetCharacter();
	ULomCharacterMovementComponent* Movement = GetMovement();
	if (Character && Movement && Character->GetLocalRole() == ROLE_AutonomousProxy)
	{
		if (Target)
		{
			Movement->SetMovementMode(MOVE_Custom, static_cast<uint8>(Target->GetMovement()));
		}
		else if (Movement->IsTraversing())
		{
			Movement->LeaveTraversal(false);
		}
	}
}

void ULomTraversalComponent::TargetChanged(ALomTraversalTarget* OldTarget)
{
	if (OldTarget)
	{
		OldTarget->RemoveUser(this);
	}
	SetCatchTarget(nullptr);
	StopCosmetics();
	if (Target)
	{
		Target->AddUser(this);
		StartTime = GetWorld()->GetTimeSeconds();
		StartCosmetics();
	}
	else
	{
		EndTime = GetWorld()->GetTimeSeconds();
		PlaySound(ReleaseSound);
	}
	UpdateInputBinding();
	OnTraversalChanged.Broadcast(Target, OldTarget);
}

void ULomTraversalComponent::BeginServerState()
{
	bServerStateActive = true;
	ACharacter* Character = GetCharacter();
	if (UAbilitySystemComponent* ASC = GetAbilitySystem())
	{
		if (TraversalEffect)
		{
			const FGameplayEffectSpecHandle Spec = ASC->MakeOutgoingSpec(TraversalEffect, 1.f, ASC->MakeEffectContext());
			if (Spec.IsValid())
			{
				EffectHandle = ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
			}
		}
		if (const UHealthAttributeSet* Health = ASC->GetSet<UHealthAttributeSet>())
		{
			BoundHealth = Health;
			HealthHandle = Health->OnHealthChanged.AddUObject(this, &ThisClass::OnHealthChanged);
		}
	}

	UCapsuleComponent* Capsule = Character->GetCapsuleComponent();
	bHadHitEvents = Capsule->BodyInstance.bNotifyRigidBodyCollision;
	Capsule->SetNotifyRigidBodyCollision(true);
	Capsule->OnComponentHit.AddUniqueDynamic(this, &ThisClass::OnCapsuleHit);

	if (Target->bPutGadgetAway)
	{
		ULomQuickBarComponent* QuickBar = Character->FindComponentByClass<ULomQuickBarComponent>();
		if (!QuickBar && Character->GetController())
		{
			QuickBar = Character->GetController()->FindComponentByClass<ULomQuickBarComponent>();
		}
		if (!QuickBar && Character->GetPlayerState())
		{
			QuickBar = Character->GetPlayerState()->FindComponentByClass<ULomQuickBarComponent>();
		}
		if (QuickBar)
		{
			QuickBar->DeactivateActiveSlot();
		}
	}
}

void ULomTraversalComponent::EndServerState()
{
	if (!bServerStateActive)
	{
		return;
	}
	bServerStateActive = false;
	if (UAbilitySystemComponent* ASC = GetAbilitySystem(); ASC && EffectHandle.IsValid())
	{
		ASC->RemoveActiveGameplayEffect(EffectHandle);
	}
	EffectHandle.Invalidate();
	if (const UHealthAttributeSet* Health = BoundHealth.Get())
	{
		Health->OnHealthChanged.Remove(HealthHandle);
	}
	BoundHealth.Reset();
	HealthHandle.Reset();
	if (const ACharacter* Character = GetCharacter(); Character && Character->GetCapsuleComponent())
	{
		UCapsuleComponent* Capsule = Character->GetCapsuleComponent();
		Capsule->OnComponentHit.RemoveDynamic(this, &ThisClass::OnCapsuleHit);
		Capsule->SetNotifyRigidBodyCollision(bHadHitEvents);
	}
}

void ULomTraversalComponent::OnHealthChanged(AActor* Instigator, const FGameplayEffectSpec* Spec, float Magnitude, float OldValue, float NewValue)
{
	if (NewValue < OldValue)
	{
		KnockOff();
	}
}

void ULomTraversalComponent::OnCapsuleHit(UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent,
	FVector NormalImpulse, const FHitResult& Hit)
{
	if (!Target || !OtherActor || !OtherComponent)
	{
		return;
	}

	// Two riders of crossing ziplines knock each other off. Riders of one rope only wait for each other.
	if (ULomTraversalComponent* Other = OtherActor->FindComponentByClass<ULomTraversalComponent>())
	{
		if (Other->Target && Other->Target != Target && Target->IsA<ALomZipline>() && Other->Target->IsA<ALomZipline>())
		{
			Other->KnockOff();
			KnockOff();
		}
		return;
	}

	if (OtherComponent->IsSimulatingPhysics(Hit.BoneName))
	{
		const double Speed = LomTraversal::GetItemHitSpeed(OtherComponent->GetPhysicsLinearVelocity(Hit.BoneName),
			NormalImpulse, OtherComponent->GetMass(), GetOwner()->GetVelocity());
		if (Speed >= KnockOffItemSpeed)
		{
			KnockOff();
		}
	}
}

void ULomTraversalComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Target)
	{
		UpdateCatchTarget();
		if (GetOwner()->HasAuthority())
		{
			UpdateDeadBody(DeltaTime);
		}
	}
	else if (bServerStateActive && IsHitByItem(DeltaTime))
	{
		KnockOff();
	}
	else
	{
		UpdateCosmetics(DeltaTime);
	}
}

void ULomTraversalComponent::UpdateDeadBody(float DeltaTime)
{
	static const FGameplayTag DeathTag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Death"), false);
	const UAbilitySystemComponent* ASC = GetAbilitySystem();
	const ULomCharacterMovementComponent* Movement = GetMovement();
	if (!ASC || !Movement || Movement->MovementMode != MOVE_None || !DeathTag.IsValid() || !ASC->HasMatchingGameplayTag(DeathTag))
	{
		BodyFallSpeed = 0.;
		bBodyLanded = false;
		return;
	}
	// Carried bodies are moved by whoever holds them.
	if (bBodyLanded || GetOwner()->GetAttachParentActor())
	{
		return;
	}

	constexpr double MaxFallSpeed = 4000.;
	BodyFallSpeed = FMath::Min(BodyFallSpeed - Movement->GetGravityZ() * DeltaTime, MaxFallSpeed);
	const UCapsuleComponent* Capsule = GetCharacter()->GetCapsuleComponent();
	const FVector Start = GetOwner()->GetActorLocation();
	FVector End = Start - FVector::UpVector * BodyFallSpeed * DeltaTime;

	// Never below the world: the body would be destroyed and could not be revived.
	const double Bottom = GetWorld()->GetWorldSettings()->KillZ + 200.;
	if (End.Z < Bottom)
	{
		bBodyLanded = true;
		return;
	}

	// The capsule has no collision after death, but its responses are kept. Players and items do not hold the body.
	// Narrower than the capsule, so it does not get stuck on the wall of the ladder.
	FCollisionResponseContainer Responses = Capsule->GetCollisionResponseToChannels();
	Responses.SetResponse(ECC_Pawn, ECR_Ignore);
	Responses.SetResponse(ECC_PhysicsBody, ECR_Ignore);
	const FCollisionShape Shape = FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius() * 0.5f, Capsule->GetScaledCapsuleHalfHeight());
	FHitResult Hit;
	if (GetWorld()->SweepSingleByChannel(Hit, Start, End, FQuat::Identity, Capsule->GetCollisionObjectType(), Shape,
		FCollisionQueryParams(SCENE_QUERY_STAT(LomDeadBody), false, GetOwner()), FCollisionResponseParams(Responses)))
	{
		bBodyLanded = true;
		End = Hit.bStartPenetrating ? Start : Hit.Location;
	}
	GetOwner()->SetActorLocation(End, false, nullptr, ETeleportType::TeleportPhysics);
}

void ULomTraversalComponent::UpdateCatchTarget()
{
	const ACharacter* Character = GetCharacter();
	ALomZipline* Best = nullptr;
	if (Character && Character->IsLocallyControlled() && Character->GetCharacterMovement()->IsFalling() && CanStart())
	{
		double BestDistance = TNumericLimits<double>::Max();
		for (TActorIterator<ALomZipline> It(GetWorld()); It; ++It)
		{
			if (It->CanCatch(*Character) && It->CanUse(Character))
			{
				const FLomZiplineRail Rail = It->GetRail();
				const FVector Location = Character->GetActorLocation();
				const double Distance = FVector::DistSquared(Location, Rail.Start + Rail.Direction * FMath::Max(0., Rail.GetAlong(Location)));
				if (Distance < BestDistance)
				{
					BestDistance = Distance;
					Best = *It;
				}
			}
		}
	}
	SetCatchTarget(Best);
	UpdateInputBinding();
}

void ULomTraversalComponent::SetCatchTarget(ALomZipline* NewTarget)
{
	ALomZipline* Old = CatchTarget.Get();
	if (Old == NewTarget)
	{
		return;
	}
	CatchTarget = NewTarget;
	if (Old)
	{
		Old->SetCatcher(nullptr);
	}
	if (NewTarget)
	{
		NewTarget->SetCatcher(GetOwner());
	}
}

void ULomTraversalComponent::ServerCatch_Implementation(ALomZipline* Zipline)
{
	if (Zipline && GetCharacter() && Zipline->CanCatch(*GetCharacter()))
	{
		TryStart(Zipline);
	}
}

void ULomTraversalComponent::PlaySound(UFMODEvent* Event) const
{
	const ACharacter* Character = GetCharacter();
	if (Event && Character && GetNetMode() != NM_DedicatedServer)
	{
		UFMODBlueprintStatics::PlayEventAttached(Event, Character->GetCapsuleComponent(), NAME_None, FVector::ZeroVector,
			EAttachLocation::KeepRelativeOffset, true, true, true);
	}
}

void ULomTraversalComponent::StartCosmetics()
{
	const ACharacter* Character = GetCharacter();
	if (!Character || GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	PlaySound(AttachSound);
	LastClimbSoundZ = Character->GetActorLocation().Z;

	const bool bZipline = Target->IsA<ALomZipline>();
	UAnimSequenceBase* Animation = bZipline ? ZiplineAnimation : LadderAnimation;
	if (UAnimInstance* Anim = Character->GetMesh()->GetAnimInstance(); Anim && Animation)
	{
		// Starts in the middle of many loops, so climbing down can play it backwards.
		constexpr int32 Loops = 1000;
		ActiveMontage = Anim->PlaySlotAnimationAsDynamicMontage(Animation, TEXT("DefaultSlot"), 0.2f, 0.2f, 1.f, Loops, -1.f,
			Animation->GetPlayLength() * Loops / 2);
	}
	if (bZipline && SlideSound)
	{
		SlideCheckTime = 0.f;
		SlideAudio = UFMODBlueprintStatics::PlayEventAttached(SlideSound, Character->GetCapsuleComponent(), NAME_None,
			FVector::ZeroVector, EAttachLocation::KeepRelativeOffset, true, true, false);
	}
}

void ULomTraversalComponent::UpdateCosmetics(float DeltaTime)
{
	const ACharacter* Character = GetCharacter();
	if (const ALomLadder* Ladder = Cast<ALomLadder>(Target))
	{
		const double Z = Character->GetActorLocation().Z;
		if (FMath::Abs(Z - LastClimbSoundZ) >= ClimbSoundStep)
		{
			LastClimbSoundZ = Z;
			PlaySound(ClimbSound);
		}
		if (UAnimInstance* Anim = Character->GetMesh()->GetAnimInstance(); Anim && ActiveMontage.IsValid())
		{
			const double Rate = Character->GetVelocity().Z / FMath::Max(1.f, Ladder->ClimbSpeed);
			Anim->Montage_SetPlayRate(ActiveMontage.Get(), static_cast<float>(FMath::Clamp(Rate, -1.5, 1.5)));
		}
	}
	if (SlideAudio)
	{
		constexpr float CheckInterval = 0.25f;
		SlideCheckTime += DeltaTime;
		if (SlideCheckTime >= CheckInterval)
		{
			SlideCheckTime = 0.f;
			if (!SlideAudio->IsPlaying())
			{
				SlideAudio->Play();
			}
		}
	}
}

void ULomTraversalComponent::StopCosmetics()
{
	const ACharacter* Character = GetCharacter();
	UAnimInstance* Anim = Character && Character->GetMesh() ? Character->GetMesh()->GetAnimInstance() : nullptr;
	if (Anim && ActiveMontage.IsValid())
	{
		Anim->Montage_Stop(0.2f, ActiveMontage.Get());
	}
	ActiveMontage.Reset();
	if (SlideAudio)
	{
		SlideAudio->Stop();
		SlideAudio->DestroyComponent();
		SlideAudio = nullptr;
	}
}

bool ULomTraversalComponent::IsHitByItem(float DeltaTime) const
{
	// Pickups ignore the Pawn channel (telekinesis sets it), so they fly through the capsule without a hit event.
	constexpr double MaxItemSpeed = 5000.;
	const UCapsuleComponent* Capsule = GetCharacter()->GetCapsuleComponent();
	const FVector Location = Capsule->GetComponentLocation();
	const FCollisionShape Shape = Capsule->GetCollisionShape();
	const FCollisionShape Area = FCollisionShape::MakeSphere(Shape.GetCapsuleHalfHeight() + MaxItemSpeed * DeltaTime);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(LomTraversalItems), false, GetOwner());
	TArray<FOverlapResult> Nearby;
	GetWorld()->OverlapMultiByObjectType(Nearby, Location, FQuat::Identity,
		FCollisionObjectQueryParams(ECC_TO_BITFIELD(ECC_PhysicsBody) | ECC_TO_BITFIELD(ECC_WorldDynamic)), Area, Params);

	for (const FOverlapResult& Entry : Nearby)
	{
		UPrimitiveComponent* Item = Entry.GetComponent();
		if (!Item || !Item->IsSimulatingPhysics() || Cast<APawn>(Item->GetOwner()))
		{
			continue;
		}
		const FVector Velocity = Item->GetPhysicsLinearVelocity();
		const FVector ToCharacter = Location - Item->Bounds.Origin;
		if (Velocity.SizeSquared() < FMath::Square(KnockOffItemSpeed) || FVector::DotProduct(Velocity, ToCharacter) <= 0.)
		{
			continue;
		}
		// The item flies towards the capsule: the same as the capsule sweeping towards a resting item.
		FHitResult Hit;
		if (Item->SweepComponent(Hit, Location, Location - Velocity * DeltaTime, Capsule->GetComponentQuat(), Shape))
		{
			return true;
		}
	}
	return false;
}

void ULomTraversalComponent::UpdateInputBinding()
{
	if (!Target && !CatchTarget.IsValid())
	{
		UnbindReleaseInput();
		return;
	}
	if (BoundInput.IsValid())
	{
		return;
	}
	const ACharacter* Character = GetCharacter();
	if (!ReleaseAction || !Character || !Character->IsLocallyControlled())
	{
		return;
	}
	if (UEnhancedInputComponent* Input = Cast<UEnhancedInputComponent>(Character->InputComponent))
	{
		InputHandle = Input->BindAction(ReleaseAction, ETriggerEvent::Started, this, &ThisClass::OnReleaseInput).GetHandle();
		BoundInput = Input;
	}
}

void ULomTraversalComponent::UnbindReleaseInput()
{
	if (UEnhancedInputComponent* Input = BoundInput.Get())
	{
		Input->RemoveBindingByHandle(InputHandle);
	}
	BoundInput.Reset();
	InputHandle = 0;
}

void ULomTraversalComponent::OnReleaseInput()
{
	if (Target)
	{
		RequestRelease();
	}
	else if (ALomZipline* Zipline = CatchTarget.Get())
	{
		ServerCatch(Zipline);
	}
}
