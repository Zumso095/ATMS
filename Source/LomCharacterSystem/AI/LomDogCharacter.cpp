#include "AI/LomDogCharacter.h"
#include "AI/LomDogAIController.h"
#include "AI/LomIdleActivity.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

ALomDogCharacter::ALomDogCharacter()
{
	CreateAIComponents();
	bReactToThrownItems = true;
	Tags.AddUnique(TEXT("Dog"));
	AIControllerClass = ALomDogAIController::StaticClass();
	GetCapsuleComponent()->InitCapsuleSize(35.f, 49.f);
	GetCharacterMovement()->RotationRate = FRotator(0.f, 520.f, 0.f);
}

void ALomDogCharacter::BeginPlay()
{
	Super::BeginPlay();
	if (!HasAuthority()) return;
	Activities->OnActivityChanged.AddUniqueDynamic(this, &ThisClass::ActivityChanged);
}

void ALomDogCharacter::EndPlay(const EEndPlayReason::Type Reason)
{
	Activities->OnActivityChanged.RemoveDynamic(this, &ThisClass::ActivityChanged);
	Super::EndPlay(Reason);
}

void ALomDogCharacter::VoicePulse()
{
	if (HasAuthority()) EmitBark(BarkRadius);
}

void ALomDogCharacter::ActivityChanged(FGameplayTag, FGameplayTag Current)
{
	if (auto* AI = Cast<ALomDogAIController>(GetController())) AI->RefreshSenses(Current);
}

void ALomDogCharacter::OnThrownItemImpact_Implementation(AActor* Item, FVector ImpactPoint)
{
	if (auto* AI = Cast<ALomDogAIController>(GetController())) AI->Provoke(Item, ImpactPoint, true);
}
