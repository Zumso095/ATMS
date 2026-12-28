#include "AI/LomCowAIController.h"

#include "AI/LomAIHabitat.h"
#include "AI/LomAnimalNavigation.h"
#include "AI/LomCowCharacter.h"
#include "GameFramework/CharacterMovementComponent.h"

ALomCowAIController::ALomCowAIController()
{
	DefaultNavigationFilterClass = ULomOutdoorAnimalFilter::StaticClass();
	bRestrictToDefaultNavigationFilter = true;
	ConfigureSight(TEXT("CowSight"), 1000.f, 1100.f);
}

void ALomCowAIController::PrepareBehavior_Implementation(APawn* InPawn)
{
	Super::PrepareBehavior_Implementation(InPawn);
	auto* Cow = Cast<ALomCowCharacter>(InPawn);
	if (!Cow || !HasAuthority()) return;
	LastImpact = -DBL_MAX;
	LastOccupiedAt = -DBL_MAX;
	ResumeAt = 0.;
	ULomAIHabitatLibrary::ConfigureHabitat(Cow, nullptr, Cow->HomeRadius, Cow->WalkSpeed, false);
	Cow->GetCharacterMovement()->MaxWalkSpeed = Cow->WalkSpeed;
	InitializeSenses();
}

void ALomCowAIController::Disturb(AActor* Source, FVector Location)
{
	if (!HasAuthority() || !GetPawn() || Source == GetPawn() || Source == this) return;
	StepSource = Location;
	LastImpact = GetWorld()->GetTimeSeconds();
	NotifyBehavior(TEXT("Jelly.AI.Cow.Agitated"));
}
