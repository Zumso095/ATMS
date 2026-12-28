#include "AI/LomAICharacter.h"
#include "AI/LomAIIdentity.h"
#include "AI/LomAIStimulusLibrary.h"
#include "Net/UnrealNetwork.h"
#include "AI/LomAIVoiceComponent.h"
#include "AI/LomIdleActivity.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Telekinesis/LomTKPickupAdapter.h"

ALomAICharacter::ALomAICharacter()
{
	bReplicates = true;
	Activities = CreateDefaultSubobject<ULomIdleActivityComponent>(TEXT("IdleActivities"));
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	bUseControllerRotationYaw = false;
	GetCapsuleComponent()->SetNotifyRigidBodyCollision(true);
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->bEnablePhysicsInteraction = false;
}

void ALomAICharacter::CreateAIComponents()
{
	Voice = CreateDefaultSubobject<ULomAIVoiceComponent>(TEXT("AIVoice"));
}

void ALomAICharacter::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	// SCS components are available now. Never create a second copy of a BP component.
	if (!Voice) Voice = FindComponentByClass<ULomAIVoiceComponent>();
}

void ALomAICharacter::BeginPlay()
{
	Super::BeginPlay();
	// Keep queries consistent on both peers. Only the server needs physics notifications.
	auto* MeshComponent = GetMesh();
	if (bReactToThrownItems && MeshComponent && MeshComponent->GetPhysicsAsset() &&
		MeshComponent->GetCollisionEnabled() == ECollisionEnabled::QueryOnly)
	{
		MeshComponent->SetCollisionObjectType(ECC_WorldDynamic);
		if (HasAuthority())
		{
			MeshComponent->SetCollisionEnabled(ECollisionEnabled::QueryAndProbe);
			MeshComponent->SetNotifyRigidBodyCollision(true);
			MeshComponent->SetNotifyRigidBodyCollisionBelow(true, NAME_None, true);
			MeshComponent->OnComponentHit.AddUniqueDynamic(this, &ThisClass::HandleContact);
		}
	}
	if (!HasAuthority()) return;
	if (AbilitySet) AbilitySet->GiveAbility(GetAbilitySystemComponent(), nullptr, &GrantedAbilities);
	if (Voice) Voice->OnGameplayNoise.AddUniqueDynamic(this, &ThisClass::HandleVoice);
	GetCapsuleComponent()->OnComponentHit.AddUniqueDynamic(this, &ThisClass::HandleContact);
}

void ALomAICharacter::EndPlay(const EEndPlayReason::Type Reason)
{
	GrantedAbilities.TakeFromAbilitySystem();
	if (Voice) Voice->OnGameplayNoise.RemoveDynamic(this, &ThisClass::HandleVoice);
	GetCapsuleComponent()->OnComponentHit.RemoveDynamic(this, &ThisClass::HandleContact);
	if (auto* MeshComponent = GetMesh())
		MeshComponent->OnComponentHit.RemoveDynamic(this, &ThisClass::HandleContact);
	RecentProbeHits.Reset();
	Super::EndPlay(Reason);
}

void ALomAICharacter::HandleVoice()
{
	VoicePulse();
}

void ALomAICharacter::HandleContact(UPrimitiveComponent* Body, AActor* Other, UPrimitiveComponent* Part, FVector Impulse, const FHitResult& Hit)
{
	if (!HasAuthority() || !IsValid(Other) || Other == this || !IsValid(Part)) return;
	if (auto* Pawn = Cast<APawn>(Other))
	{
		if (Body == GetCapsuleComponent() && ULomAIIdentity::IsPlayerTarget(Pawn)) PlayerContact(Pawn);
		return;
	}
	if (!bReactToThrownItems) return;
	const bool bProbe = Body == GetMesh();
	// Blocking objects already hit the capsule. A probe only fills the Pawn-ignore gap.
	if (bProbe && Part->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Ignore) return;
	if (!ULomAIStimulusLibrary::IsThrownImpact(Other, Part, Impulse, MinimumImpactSpeed)) return;
	if (bProbe)
	{
		if (!ULomTKPickupLibrary::IsLoosePickup(Other)) return;
		constexpr double ContactGapSeconds = 0.15;
		const double Now = GetWorld()->GetTimeSeconds();
		for (auto It = RecentProbeHits.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid() || Now - It.Value() >= ContactGapSeconds) It.RemoveCurrent();
		}
		if (double* Last = RecentProbeHits.Find(Other))
		{
			*Last = Now;
			return;
		}
		RecentProbeHits.Add(Other, Now);
	}
	OnThrownItemImpact(Other, Hit.ImpactPoint);
}

void ALomAICharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ALomAICharacter, BehaviorState);
}

uint32 ALomAICharacter::EnterBehavior(FGameplayTag State)
{
	static const FGameplayTag Root = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State"));
	if (!HasAuthority() || State == Root || !State.MatchesTag(Root)) return 0;
	if (++BehaviorGeneration == 0) ++BehaviorGeneration;
	if (BehaviorState != State)
	{
		FlushNetDormancy();
		BehaviorState = State;
		ForceNetUpdate();
	}
	return BehaviorGeneration;
}

void ALomAICharacter::ExitBehavior(uint32 Token)
{
	if (!Token || Token != BehaviorGeneration || !BehaviorState.IsValid() || !HasAuthority()) return;
	FlushNetDormancy();
	BehaviorState = FGameplayTag();
	ForceNetUpdate();
}
