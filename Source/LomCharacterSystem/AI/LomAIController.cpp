#include "AI/LomAIController.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Components/StateTreeAIComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Sight.h"
#include "StateTreeEvents.h"

namespace
{
	FGameplayTag AnimalKnockTag()
	{
		return FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Knock"));
	}
}

void ALomAIController::ConfigureSight(FName Name, float Radius, float LoseRadius)
{
	auto* Senses = CreateDefaultSubobject<UAIPerceptionComponent>(TEXT("AIPerception"));
	SetPerceptionComponent(*Senses);
	auto* Sight = CreateDefaultSubobject<UAISenseConfig_Sight>(Name);
	Sight->SightRadius = Radius;
	Sight->LoseSightRadius = LoseRadius;
	Sight->PeripheralVisionAngleDegrees = 180.f;
	Sight->DetectionByAffiliation.bDetectEnemies = true;
	Sight->DetectionByAffiliation.bDetectFriendlies = true;
	Sight->DetectionByAffiliation.bDetectNeutrals = true;
	Senses->ConfigureSense(*Sight);
	Senses->SetDominantSense(Sight->GetSenseImplementation());
}

void ALomAIController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	if (!HasAuthority() || !InPawn || InPawn != GetPawn() || ManagedTree) return;
	PrepareBehavior(InPawn);
	StartBehavior();
}

void ALomAIController::StartBehavior()
{
	// The Blueprint owns the configured component for the entire controller lifetime.
	auto* Component = FindComponentByClass<UStateTreeAIComponent>();
	if (!ensureMsgf(Component, TEXT("%s needs a configured StateTreeAIComponent"), *GetName())) return;
	ManagedTree = Component;
	auto* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(GetPawn());
	if (!Component->IsRunning()) Component->StartLogic();
	if (!ASC) return;
	ObservedASC = ASC;
	KnockHandle = ASC->RegisterGameplayTagEvent(AnimalKnockTag(), EGameplayTagEventType::NewOrRemoved)
		.AddUObject(this, &ThisClass::KnockChanged);
	KnockChanged(AnimalKnockTag(), ASC->GetTagCount(AnimalKnockTag()));
}

void ALomAIController::StopBehavior()
{
	if (ObservedASC.IsValid() && KnockHandle.IsValid())
		ObservedASC->RegisterGameplayTagEvent(AnimalKnockTag(), EGameplayTagEventType::NewOrRemoved).Remove(KnockHandle);
	KnockHandle.Reset();
	ObservedASC.Reset();
	if (IsValid(ManagedTree))
	{
		ManagedTree->StopLogic(TEXT("NPC control ended"));
	}
	ManagedTree = nullptr;
	StepSource = FVector::ZeroVector;
	StepGuardRadius = 0.f;
	ResumeAt = 0.;
	EscapeThreat.Reset();
	bBlocked = false;
}

void ALomAIController::OnUnPossess()
{
	StopBehavior();
	Super::OnUnPossess();
}

void ALomAIController::EndPlay(const EEndPlayReason::Type Reason)
{
	StopBehavior();
	Super::EndPlay(Reason);
}

FPathFollowingRequestResult ALomAIController::MoveTo(const FAIMoveRequest& Request, FNavPathSharedPtr* OutPath)
{
	if (bBlocked) return FPathFollowingRequestResult();
	if (!bRestrictToDefaultNavigationFilter || !DefaultNavigationFilterClass) return Super::MoveTo(Request, OutPath);
	FAIMoveRequest Filtered(Request);
	Filtered.SetNavigationFilter(DefaultNavigationFilterClass);
	return Super::MoveTo(Filtered, OutPath);
}

void ALomAIController::NotifyBehavior(FName Tag)
{
	if (!bBlocked && IsValid(ManagedTree) && ManagedTree->IsRunning())
		ManagedTree->SendStateTreeEvent(FStateTreeEvent(FGameplayTag::RequestGameplayTag(Tag)));
}

void ALomAIController::KnockChanged(const FGameplayTag, int32 Count)
{
	if (!GetPawn() || !IsValid(ManagedTree) || bBlocked == (Count > 0)) return;
	bBlocked = Count > 0;
	if (bBlocked)
	{
		StopMovement();
		ClearFocus(EAIFocusPriority::Gameplay);
	}
	OnControlChanged(bBlocked);
	if (!bBlocked) OnControlRestored();
	if (IsValid(ManagedTree) && ManagedTree->IsRunning()) SendControlEvent(bBlocked);
}

void ALomAIController::SendControlEvent(bool bBlock)
{
	const FName Name(bBlock ? TEXT("Jelly.AI.Control.BlockAi") : TEXT("Jelly.AI.Control.UnblockAi"));
	ManagedTree->SendStateTreeEvent(FStateTreeEvent(FGameplayTag::RequestGameplayTag(Name)));
}
