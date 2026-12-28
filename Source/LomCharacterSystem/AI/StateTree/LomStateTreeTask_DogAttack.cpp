#include "AI/StateTree/LomStateTreeTask_DogAttack.h"
#include "AI/LomDogCharacter.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystem/Attribute/HealthAttributeSet.h"

void FLomDogBranch::FinishAttack(ALomDogAIController& AI)
{
	const auto* Memory = AI.Contacts.Find(AI.Target);
	if (Memory && AI.Target.IsValid() && !Memory->bVisible)
	{
		AI.RecordSearch(Memory->LastPoint, true);
	}
	else if (Memory && Memory->bConfirmed && AI.Target.IsValid())
	{
		// Rebid after an attack. The next assignment is the only place that counts a selection.
		AI.Target.Reset();
		AI.Signal(TEXT("Jelly.AI.Dog.LeadAssigned"));
	}
	else AI.ClearTarget();
}

bool FLomDogBranch::CheckAttackTarget(ALomDogAIController& AI)
{
	const auto* Memory = AI.Contacts.Find(AI.Target);
	if (!AI.Target.IsValid() || !Memory)
	{
		FinishAttack(AI);
		return false;
	}
	// A committed lunge finishes at the last observed point. Losing sight cannot
	// redirect it to a concealed actor. A physical hold still enforces the boundary.
	if (Memory->bVisible) AI.SetFocalPoint(Memory->LastPoint);
	else if (AI.Mode != ELomDogMode::Maul) return true;
	if (AI.Outdoors(AI.Target.Get())) return true;
	AI.RecordBoundary(Memory->LastPoint);
	return false;
}

void FLomStateTreeTask_DogWarn::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	Data.Deadline = Now + AI.WarningSeconds;
}

void FLomStateTreeTask_DogWarn::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	if (CheckAttackTarget(AI) && Now >= Data.Deadline) AI.Signal(TEXT("Jelly.AI.Dog.WarningFinished"));
}

void FLomStateTreeTask_DogPounce::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	Data.Deadline = Now + AI.LungeSeconds;
	if (const auto* Memory = AI.Contacts.Find(AI.Target)) Data.MoveNear(Memory->LastPoint, 38.f);
}

void FLomStateTreeTask_DogPounce::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	if (!CheckAttackTarget(AI) || Now < Data.Deadline) return;
	if (AI.IsInGrabRange()) AI.Signal(TEXT("Jelly.AI.Dog.BiteContact"));
	else FinishAttack(AI);
}

void FLomStateTreeTask_DogMaul::Start(ALomDogAIController& AI, FLomDogBranchData&, double) const
{
	if (!AI.IsInGrabRange()) return;
	if (auto* VictimASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(AI.Target.Get()))
	{
		AI.ObservedHealth = VictimASC->GetSet<UHealthAttributeSet>();
		if (AI.ObservedHealth.IsValid())
			AI.HealthChanged = AI.ObservedHealth->OnHealthChanged.AddWeakLambda(&AI,
				[Owner = &AI](AActor* InstigatorActor, const FGameplayEffectSpec*, float, float Before, float After)
				{
					if (Owner->Dog && InstigatorActor == Owner->Dog && After < Before) Owner->RecordDamage();
				});
	}
	FGameplayEventData Event;
	Event.EventTag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Events.Bite"));
	Event.Instigator = AI.Dog;
	Event.Target = AI.Target.Get();
	AI.Dog->GetAbilitySystemComponent()->HandleGameplayEvent(Event.EventTag, &Event);
}

void FLomStateTreeTask_DogMaul::Update(ALomDogAIController& AI, FLomDogBranchData&, double) const
{
	if (!CheckAttackTarget(AI) || AI.IsHolding()) return;
	AI.CancelBite();
	FinishAttack(AI);
}
