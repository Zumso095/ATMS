#include "AI/LomPigCharacter.h"
#include "AI/LomAIStimulusLibrary.h"
#include "AI/LomAIIdentity.h"
#include "AI/LomPigAIController.h"
#include "AI/LomAIVoiceComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

ALomPigCharacter::ALomPigCharacter()
{
	CreateAIComponents();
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

void ALomPigCharacter::Contact(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent* OtherComp, FVector Impulse, const FHitResult& Hit)
{
	auto* AI = Cast<ALomPigAIController>(GetController());
	if (!AI) return;
	const APawn* Pawn = Cast<APawn>(Other);
	const bool bPlayer = Pawn && ULomAIIdentity::IsPlayerTarget(Pawn);
	const bool bThrown = ULomAIStimulusLibrary::IsThrownImpact(Other, OtherComp, Impulse, 80.f);
	if (bPlayer || bThrown) AI->DirectStimulus(Other, bPlayer ? Other->GetActorLocation() : FVector(Hit.ImpactPoint));
}
