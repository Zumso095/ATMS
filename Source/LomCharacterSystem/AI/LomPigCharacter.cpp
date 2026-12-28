#include "AI/LomPigCharacter.h"
#include "AI/LomPigAIController.h"
#include "AI/LomAIVoiceComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

ALomPigCharacter::ALomPigCharacter()
{
	CreateAIComponents();
	bReactToThrownItems = true;
	MinimumImpactSpeed = 80.f;
	AIControllerClass = ALomPigAIController::StaticClass();
	GetCapsuleComponent()->InitCapsuleSize(42.f, 50.f);
	GetCharacterMovement()->RotationRate = FRotator(0.f, 360.f, 0.f);
	GuardZone = CreateDefaultSubobject<USphereComponent>(TEXT("GuardZone"));
	GuardZone->SetupAttachment(GetCapsuleComponent());
	GuardZone->InitSphereRadius(300.f);
	GuardZone->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	GuardZone->SetCollisionResponseToAllChannels(ECR_Ignore);
	GuardZone->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	GuardZone->SetCanEverAffectNavigation(false);
}

void ALomPigCharacter::VoicePulse()
{
	if (!HasAuthority()) return;
	EmitPigNoise(Voice->GetActiveVoice() == FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Guard"))
		? SnortRadius : SquealRadius);
}

void ALomPigCharacter::PlayerContact(APawn* Player)
{
	if (auto* AI = Cast<ALomPigAIController>(GetController())) AI->DirectStimulus(Player, Player->GetActorLocation());
}

void ALomPigCharacter::OnThrownItemImpact_Implementation(AActor* Item, FVector ImpactPoint)
{
	if (auto* AI = Cast<ALomPigAIController>(GetController())) AI->DirectStimulus(Item, ImpactPoint);
}
