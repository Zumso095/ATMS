#include "AI/StateTree/LomStateTreeTask_DogSearch.h"
#include "AI/LomDogCharacter.h"
#include "AI/LomAIVoiceComponent.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"

namespace
{
	bool HasShelteredPlayer(ALomDogAIController& AI, FVector Point)
	{
		static const FGameplayTag Shelter = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Shelter"));
		for (auto It = AI.GetWorld()->GetPlayerControllerIterator(); It; ++It)
		{
			APawn* Player = It->IsValid() ? It->Get()->GetPawn() : nullptr;
			if (!IsValid(Player) || FVector::DistSquared(Player->GetNavAgentLocation(), Point) > FMath::Square(160.)) continue;
			const auto* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Player);
			if (ASC && ASC->HasMatchingGameplayTag(Shelter) && AI.Outdoors(Player)) return true;
		}
		return false;
	}
}

void FLomStateTreeTask_DogInvestigate::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	Data.SearchRevision = AI.SearchRevision;
	Data.Deadline = Now + AI.SearchSeconds;
	Data.bTriedAlternate = false;
	Data.MoveNear(AI.SearchOrigin, 65.f);
}

void FLomStateTreeTask_DogInvestigate::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	if (!RefreshAssignment(AI, Now)) return;
	if (AI.SearchRevision != Data.SearchRevision)
	{
		Start(AI, Data, Now);
		return;
	}
	const FVector Feet = AI.Dog->GetNavAgentLocation();
	if (Data.Reached(Feet, 100.) && FVector::Dist(Feet, AI.SearchOrigin) <= 240.)
	{
		AI.Signal(TEXT("Jelly.AI.Dog.NoiseReached"));
		return;
	}
	if (Now >= Data.Deadline) AI.ClearTarget();
	else if (Data.MoveResult != EStateTreeRunStatus::Running)
	{
		if (Data.bTriedAlternate) AI.ClearTarget();
		else
		{
			Data.bTriedAlternate = true;
			Data.RandomStep(AI.SearchOrigin, 160.f);
		}
	}
}

void FLomDogBranchData::StartSearch(ALomDogAIController& AI, double Now, bool bTrack)
{
	Deadline = Now + AI.SearchSeconds;
	bCheckingCover = false;
	BuildSearchPoints(AI, bTrack);
	NextSearchPoint(AI, Now);
}

void FLomDogBranchData::BuildSearchPoints(const ALomDogAIController& AI, bool bTrack)
{
	SearchPoints.Reset();
	SearchPoints.Add(AI.SearchOrigin);
	if (bTrack)
	{
		// The last observation is the first place to inspect. Trail samples are chronological.
		for (int32 I = AI.LostTrail.Num() - 1; I >= 0; --I)
		{
			const FVector& Sample = AI.LostTrail[I];
			if (FVector::DistSquared2D(Sample, SearchPoints.Last()) > FMath::Square(110.))
				SearchPoints.AddUnique(Sample);
		}
	}
	auto AddNearby = [&](const FVector& Point)
	{
		if (FVector::Dist2D(Point, AI.SearchOrigin) < 850.) SearchPoints.AddUnique(Point);
	};
	if (const auto* Zone = AI.Territory.Get())
		for (const FVector& Local : Zone->HidingPlaces) AddNearby(Zone->ToWorldPoint(Local));
	for (const auto& Cover : AI.Cover)
		if (Cover.IsValid()) AddNearby(Cover->GetActorLocation());
}

void FLomDogBranchData::NextSearchPoint(ALomDogAIController& AI, double Now)
{
	NextMove = Now + .5;
	bCheckingCover = !SearchPoints.IsEmpty();
	if (!bCheckingCover) RandomStep(AI.SearchOrigin, 480.f);
	else
	{
		MoveNear(SearchPoints[0], 70.f);
		SearchPoints.RemoveAt(0);
	}
}

void FLomDogBranch::UpdateSearch(ALomDogAIController& AI, FLomDogBranchData& Data, double Now)
{
	if (!RefreshAssignment(AI, Now)) return;
	if (Now >= Data.Deadline) AI.ClearTarget();
	else if (Now >= Data.NextMove && Data.MoveResult != EStateTreeRunStatus::Running)
	{
		// Inspect only a reached point. Scent can cause a bark but never grants sight or a bite.
		if (Data.bCheckingCover && Data.Reached(AI.Dog->GetNavAgentLocation(), 110.) &&
			HasShelteredPlayer(AI, Data.Destination))
		{
			Data.bCheckingCover = false;
			AI.Dog->Voice->StartVoice(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Warn")));
			Data.NextMove = Now + 1.;
			return;
		}
		Data.NextSearchPoint(AI, Now);
	}
}

void FLomStateTreeTask_DogSniff::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	Data.StartSearch(AI, Now, false);
}

void FLomStateTreeTask_DogSniff::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	UpdateSearch(AI, Data, Now);
}

void FLomStateTreeTask_DogTrack::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	Data.StartSearch(AI, Now, true);
}

void FLomStateTreeTask_DogTrack::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	UpdateSearch(AI, Data, Now);
}

void FLomStateTreeTask_DogBoundary::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	// Prefer reachable outside thresholds near the point of disappearance.
	TArray<FVector> Entrances;
	if (const auto* Zone = AI.Territory.Get())
	{
		for (const FVector& Local : Zone->Entrances)
		{
			const FVector Point = Zone->ToWorldPoint(Local);
			if (FVector::DistSquared2D(Point, AI.SearchOrigin) <= FMath::Square(1200.)) Entrances.Add(Point);
		}
	}
	Entrances.Sort([&AI](const FVector& A, const FVector& B)
	{
		return FVector::DistSquared(A, AI.SearchOrigin) < FVector::DistSquared(B, AI.SearchOrigin);
	});
	bool bMoving = false;
	bool bFound = false;
	for (int32 I = 0; I < FMath::Min(3, Entrances.Num()); ++I)
	{
		bMoving = Data.MoveNear(Entrances[I], 65.f);
		if (Data.MoveResult == EStateTreeRunStatus::Failed) continue;
		bFound = true;
		break;
	}
	if (!bFound) bMoving = Data.MoveNear(AI.SearchOrigin, 65.f, true);
	Data.Deadline = Now + AI.BoundarySeconds + (bMoving ? AI.SearchSeconds : 0.);
	Data.bApproaching = bMoving;
}

void FLomStateTreeTask_DogBoundary::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	if (Data.bApproaching && Data.MoveResult != EStateTreeRunStatus::Running)
	{
		Data.bApproaching = false;
		Data.Deadline = Now + AI.BoundarySeconds;
	}
	if (Now >= Data.Deadline) AI.ClearTarget();
}
