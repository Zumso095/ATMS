#include "AI/LomCowCharacter.h"
#include "AI/LomAIIdentity.h"
#include "AI/LomCowAIController.h"
#include "AI/LomAIVoiceComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"

ALomCowCharacter::ALomCowCharacter()
{
	CreateAIComponents();
	bReactToThrownItems = true;
	MinimumImpactSpeed = 80.f;
	AIControllerClass = ALomCowAIController::StaticClass();
	GetCapsuleComponent()->InitCapsuleSize(57.f, 85.f);
	GetCharacterMovement()->RotationRate = FRotator(0.f, 150.f, 0.f);
}

void ALomCowCharacter::VoicePulse()
{
	if (HasAuthority() && Voice->GetActiveVoice() == FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Agitated")))
		EmitCowNoise(MooRadius);
}

void ALomCowCharacter::PlayerContact(APawn* Player)
{
	if (auto* AI = Cast<ALomCowAIController>(GetController())) AI->Disturb(Player, Player->GetActorLocation());
}

void ALomCowCharacter::OnThrownItemImpact_Implementation(AActor* Item, FVector ImpactPoint)
{
	if (auto* AI = Cast<ALomCowAIController>(GetController())) AI->Disturb(Item, ImpactPoint);
}

bool ALomCowCharacter::HasPlayerContact() const
{
	// Test the physical capsule only when calming down. Ignore unrelated overlapping sensors.
	TArray<FOverlapResult> Hits;
	GetWorld()->OverlapMultiByObjectType(Hits, GetActorLocation(), FQuat::Identity,
		FCollisionObjectQueryParams::AllObjects, GetCapsuleComponent()->GetCollisionShape(3.f),
		FCollisionQueryParams(SCENE_QUERY_STAT(CowContact), false, this));
	for (const FOverlapResult& Hit : Hits)
	{
		const auto* Pawn = Cast<APawn>(Hit.GetActor());
		if (Pawn && ULomAIIdentity::IsPlayerTarget(Pawn) && Hit.GetComponent() == Pawn->GetRootComponent()) return true;
	}
	return false;
}
