#include "AI/LomAICharacter.h"
#include "Net/UnrealNetwork.h"
#include "AI/LomAIVoiceComponent.h"
#include "AI/LomIdleActivity.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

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
	Super::EndPlay(Reason);
}

void ALomAICharacter::HandleVoice()
{
	VoicePulse();
}

void ALomAICharacter::HandleContact(UPrimitiveComponent* Body, AActor* Other, UPrimitiveComponent* Part, FVector Impulse, const FHitResult& Hit)
{
	if (HasAuthority() && IsValid(Other) && Other != this && Part)
		Contact(Body, Other, Part, Impulse, Hit);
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
