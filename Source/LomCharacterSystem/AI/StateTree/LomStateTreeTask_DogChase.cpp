#include "AI/StateTree/LomStateTreeTask_DogChase.h"
#include "AI/LomDogCharacter.h"
#include "AI/LomDogPackSubsystem.h"
#include "AbilitySystemComponent.h"
#include "Engine/World.h"

bool FLomDogBranch::RefreshAssignment(ALomDogAIController& AI, double Now)
{
	auto* Pack = AI.GetWorld()->GetSubsystem<ULomDogPackSubsystem>();
	bool bLead = false;
	int32 Rank = 0;
	APawn* Selected = Pack->Select(AI, bLead, Rank);
	if (!Selected)
	{
		if (AI.Mode != ELomDogMode::Pursue && AI.Mode != ELomDogMode::Intercept) return true;
		const auto* Memory = AI.Contacts.Find(AI.Target);
		if (!Memory || !AI.Target.IsValid()) AI.ClearTarget();
		else if (Memory->bVisible && !AI.Outdoors(AI.Target.Get()))
			AI.RecordBoundary(Memory->LastPoint);
		else AI.RecordSearch(Memory->LastPoint, true);
		return false;
	}

	// Only a leading dog can inflict damage. Never penalize a dog while it covers an exit.
	if (bLead && AI.DamageWindowExpired(Selected, Now))
	{
		AI.Contacts.FindChecked(Selected).IgnoreUntil = Now + FMath::Max(.5f, AI.SearchSeconds);
		AI.Target.Reset();
		AI.DamageDeadline = 0.;
		Selected = Pack->Select(AI, bLead, Rank);
		if (!Selected)
		{
			const FVector* Nearest = nullptr;
			const FVector Here = AI.Dog->GetActorLocation();
			for (const auto& Noise : AI.RecentNoises)
			{
				if (Now - Noise.Key > AI.NoDamageSeconds) continue;
				if (!Nearest || FVector::DistSquared(Here, Noise.Value) < FVector::DistSquared(Here, *Nearest))
					Nearest = &Noise.Value;
			}
			if (Nearest) AI.RecordSearch(*Nearest, false);
			else AI.ClearTarget();
			return false;
		}
	}

	AI.AssignTarget(Selected, Rank, bLead);
	if (!bLead)
	{
		if (AI.Mode == ELomDogMode::Intercept) return true;
		AI.Signal(TEXT("Jelly.AI.Dog.FlankAssigned"));
		return false;
	}
	if (AI.Mode != ELomDogMode::Pursue)
	{
		AI.Signal(TEXT("Jelly.AI.Dog.LeadAssigned"));
		return false;
	}
	return true;
}

void FLomStateTreeTask_DogPursue::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	const auto* Contact = AI.Contacts.Find(AI.Target);
	if (!AI.Target.IsValid() || !Contact || !Contact->bVisible || !Contact->bConfirmed) return;
	Data.NextMove = Now + .5;
	Data.MoveNear(Contact->LastPoint, 38.f, true);
}

void FLomStateTreeTask_DogPursue::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	const auto Previous = AI.Target;
	if (!RefreshAssignment(AI, Now) || !AI.Target.IsValid()) return;
	auto* Player = AI.Target.Get();
	const auto& Contact = AI.Contacts.FindChecked(AI.Target);
	if (!AI.Outdoors(Player))
	{
		AI.RecordBoundary(Contact.LastPoint);
		return;
	}
	static const auto Cooldown = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Cooldown.Bite"));
	if (FVector::DistSquared2D(AI.Dog->GetNavAgentLocation(), Contact.LastPoint) <= FMath::Square(AI.AttackRange) &&
		AI.Dog->GetDistanceTo(Player) <= AI.AttackRange && AI.LineOfSightTo(Player) &&
		!AI.Dog->GetAbilitySystemComponent()->HasMatchingGameplayTag(Cooldown))
	{
		AI.Signal(TEXT("Jelly.AI.Dog.InAttackRange"));
		return;
	}
	if (Previous == AI.Target)
	{
		if (Now < Data.NextMove) return;
		if (Data.MoveResult != EStateTreeRunStatus::Running &&
			FVector::Dist2D(Data.Destination, AI.Dog->GetNavAgentLocation()) > AI.AttackRange)
		{
			AI.RecordBoundary(Contact.LastPoint);
			return;
		}
	}
	Start(AI, Data, Now);
}

void FLomStateTreeTask_DogIntercept::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	Data.NextMove = Now + 1.;
	if (AI.Target.IsValid())
	{
		TArray<FVector> Points;
		if (const auto* Zone = AI.Territory.Get(); Zone && !Zone->InterceptPoints.IsEmpty())
		{
			for (const FVector& Local : Zone->InterceptPoints) Points.Add(Zone->ToWorldPoint(Local));
		}
		else
		{
			for (const auto& Point : AI.Dog->InterceptPoints)
				if (IsValid(Point)) Points.Add(Point->GetActorLocation());
		}
		const FVector Center = AI.InterceptOrigin;
		Points.Sort([Center](const FVector& A, const FVector& B)
		{
			return FVector::DistSquared(Center,A) < FVector::DistSquared(Center,B);
		});
		const FVector Ahead = AI.InterceptDirection;
		Data.Destination = Points.IsValidIndex(AI.Position) ? Points[AI.Position] :
			Center + Ahead.RotateAngleAxis((AI.Position % 2 ? 1.f : -1.f) * (35.f + 35.f * (AI.Position/2)), FVector::UpVector) * 480.;
		Data.MoveNear(Data.Destination, 80.f, true);
	}
}

void FLomStateTreeTask_DogIntercept::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	const auto Previous = AI.Target;
	if (RefreshAssignment(AI, Now) && (Previous != AI.Target || Now >= Data.NextMove)) Start(AI, Data, Now);
}
