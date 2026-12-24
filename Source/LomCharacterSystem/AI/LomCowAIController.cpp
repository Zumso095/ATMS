#include "AI/LomCowAIController.h"

#include "AI/LomAIHabitat.h"
#include "AI/LomAnimalNavigation.h"
#include "AI/LomCowCharacter.h"
#include "AI/StateTree/LomAnimalStateTree.h"
#include "Components/StateTreeAIComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Sight.h"
#include "StateTree.h"
#include "StateTreeEvents.h"
#include "TimerManager.h"

bool FLomCowReaction::Stimulate(double Now, float Duration)
{
	const bool bEnter = !bAgitated;
	bAgitated = true;
	CalmAt = Now + FMath::Max(0.1f, Duration);
	return bEnter;
}

bool FLomCowReaction::TryCalm(double Now, bool bTouching)
{
	if (!bAgitated || Now < CalmAt || bTouching) return false;
	bAgitated = false;
	return true;
}

ALomCowAIController::ALomCowAIController()
{
	Motion = CreateDefaultSubobject<ULomAnimalMovementContext>(TEXT("AnimalMovement"));
	DefaultNavigationFilterClass = ULomOutdoorAnimalFilter::StaticClass();
	auto* Senses = CreateDefaultSubobject<UAIPerceptionComponent>(TEXT("AIPerception"));
	SetPerceptionComponent(*Senses);
	auto* Sight = CreateDefaultSubobject<UAISenseConfig_Sight>(TEXT("CowSight"));
	Sight->SightRadius = 1000.f;
	Sight->LoseSightRadius = 1100.f;
	Sight->PeripheralVisionAngleDegrees = 180.f;
	Sight->DetectionByAffiliation.bDetectEnemies = true;
	Sight->DetectionByAffiliation.bDetectFriendlies = true;
	Sight->DetectionByAffiliation.bDetectNeutrals = true;
	Senses->ConfigureSense(*Sight);
	Senses->SetDominantSense(Sight->GetSenseImplementation());
}

FPathFollowingRequestResult ALomCowAIController::MoveTo(const FAIMoveRequest& Request, FNavPathSharedPtr* OutPath)
{
	FAIMoveRequest OutdoorRequest(Request);
	OutdoorRequest.SetNavigationFilter(ULomOutdoorAnimalFilter::StaticClass());
	return Super::MoveTo(OutdoorRequest, OutPath);
}

void ALomCowAIController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	auto* Cow = Cast<ALomCowCharacter>(InPawn);
	if (!Cow || !HasAuthority()) return;
	Reaction = {};
	Motion->ResumeAt = 0.;
	ULomAIHabitatLibrary::ConfigureHabitat(Cow, nullptr, Cow->HomeRadius, Cow->WalkSpeed, false);
	Cow->GetCharacterMovement()->MaxWalkSpeed = Cow->WalkSpeed;
	InitializeSenses();
	if (!ensure(CowTree)) return;
	Tree = NewObject<UStateTreeAIComponent>(this);
	Tree->SetStateTree(CowTree);
	Tree->RegisterComponent();
	if (!Tree->IsRunning()) Tree->StartLogic();
}

void ALomCowAIController::OnUnPossess()
{
	GetWorldTimerManager().ClearTimer(CalmTimer);
	if (Tree)
	{
		Tree->StopLogic(TEXT("Unpossessed"));
		Tree->DestroyComponent();
		Tree = nullptr;
	}
	Reaction = {};
	Super::OnUnPossess();
}

void ALomCowAIController::Disturb(AActor* Source, FVector Location)
{
	if (!HasAuthority() || !GetPawn() || Source == GetPawn() || Source == this || !Tree || !Tree->IsRunning()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (Reaction.Stimulate(Now, CalmSeconds))
	{
		Motion->Stimulus = Location;
		Tree->SendStateTreeEvent(FStateTreeEvent(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Cow.Agitated"))));
	}
	// A sustained contact extends the deadline without constantly rescheduling the timer.
	if (!GetWorldTimerManager().IsTimerActive(CalmTimer))
		GetWorldTimerManager().SetTimer(CalmTimer, this, &ALomCowAIController::CheckCalm, FMath::Max(0.1f, CalmSeconds), false);
}

void ALomCowAIController::CheckCalm()
{
	const auto* Cow = Cast<ALomCowCharacter>(GetPawn());
	if (!Cow || !Reaction.bAgitated || !Tree || !Tree->IsRunning()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (!Reaction.TryCalm(Now, Now >= Reaction.CalmAt && Cow->HasPlayerContact()))
	{
		GetWorldTimerManager().SetTimer(CalmTimer, this, &ALomCowAIController::CheckCalm,
			FMath::Max(0.2f, float(Reaction.CalmAt - Now)), false);
		return;
	}
	Motion->ResumeAt = Now + ReturnDelay;
	Tree->SendStateTreeEvent(FStateTreeEvent(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Cow.Idle"))));
}
