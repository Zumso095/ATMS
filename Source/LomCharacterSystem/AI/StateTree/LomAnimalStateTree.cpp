#include "AI/StateTree/LomAnimalStateTree.h"

#include "AI/LomAIHabitat.h"
#include "AIController.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "StateTreeExecutionContext.h"

bool FLomAnimalOutsideHabitat::TestCondition(FStateTreeExecutionContext& Context) const
{
	const auto* AI = Context.GetInstanceData(*this).AIController.Get();
	const APawn* Pawn = IsValid(AI) ? AI->GetPawn() : nullptr;
	return Pawn && Pawn->FindComponentByClass<ULomAIHabitatComponent>() && !ULomAIHabitatLibrary::IsInHabitat(Pawn);
}

namespace LomAnimal
{
	static bool Step(AAIController& AI, ACharacter& Animal, const FVector& Source, float Distance, FVector& Goal)
	{
		auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Animal.GetWorld());
		if (!Nav) return false;
		const FVector Start = Animal.GetNavAgentLocation();
		FVector Away = (Start - Source).GetSafeNormal2D();
		if (Away.IsNearlyZero()) Away = Animal.GetActorForwardVector();
		const auto* Body = Animal.GetCapsuleComponent();
		const FVector Center = Animal.GetActorLocation();
		const float Side = FMath::RandBool() ? 1.f : -1.f;
		for (float Angle : {0.f, 40.f, -40.f, 70.f, -70.f})
		{
			FNavLocation Projected;
			if (!Nav->ProjectPointToNavigation(Start + Away.RotateAngleAxis(Side * Angle, FVector::UpVector) * Distance,
				Projected, FVector(30., 30., 65.), &Animal.GetNavAgentPropertiesRef())) continue;
			Goal = Projected.Location;
			if (FVector::Dist2D(Goal, Source) <= FVector::Dist2D(Start, Source) ||
				FVector::Dist2D(Start, Goal) < Distance * 0.6 || FVector::Dist2D(Start, Goal) > Distance * 1.2) continue;
			FVector Hit;
			if (UNavigationSystemV1::NavigationRaycast(&Animal, Start, Goal, Hit, AI.GetDefaultNavigationFilterClass(), &AI)) continue;
			if (!Animal.GetWorld()->SweepTestByProfile(Center, Center + (Goal - Start), FQuat::Identity,
				Body->GetCollisionProfileName(), Body->GetCollisionShape(-3.f),
				FCollisionQueryParams(SCENE_QUERY_STAT(AnimalStep), false, &Animal))) return true;
		}
		return false;
	}
}

EStateTreeRunStatus FLomAnimalAction::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& D = Context.GetInstanceData(*this);
	auto* AI = D.AIController.Get();
	auto* Animal = IsValid(AI) ? Cast<ACharacter>(AI->GetPawn()) : nullptr;
	if (!Animal || !Animal->HasAuthority()) return EStateTreeRunStatus::Failed;
	D.RequestId = FAIRequestID::InvalidRequest;
	D.Remaining = D.Timeout;
	auto* Motion = AI->FindComponentByClass<ULomAnimalMovementContext>();
	if (D.Action == ELomAnimalAction::Rest)
	{
		D.Remaining = FMath::FRandRange(1.f, 2.5f);
		if (Motion) D.Remaining = FMath::Max(D.Remaining, float(Motion->ResumeAt - AI->GetWorld()->GetTimeSeconds()));
		return EStateTreeRunStatus::Running;
	}
	FVector Goal;
	const bool bFound = D.Action == ELomAnimalAction::Wander
		? ULomAIHabitatLibrary::FindHabitatWanderPoint(AI, Goal)
		: Motion && LomAnimal::Step(*AI, *Animal, Motion->Stimulus, D.StepDistance, Goal);
	if (!bFound) return EStateTreeRunStatus::Failed;
	FAIMoveRequest Request(Goal);
	Request.SetAllowPartialPath(false);
	Request.SetProjectGoalLocation(false);
	Request.SetReachTestIncludesAgentRadius(false);
	Request.SetAcceptanceRadius(10.f);
	const auto Result = AI->MoveTo(Request);
	if (Result.Code != EPathFollowingRequestResult::RequestSuccessful) return EStateTreeRunStatus::Failed;
	D.RequestId = Result.MoveId;
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FLomAnimalAction::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& D = Context.GetInstanceData(*this);
	D.Remaining -= DeltaTime;
	if (D.Remaining <= 0.f) return EStateTreeRunStatus::Succeeded;
	if (D.Action == ELomAnimalAction::Rest) return EStateTreeRunStatus::Running;
	const auto* Path = IsValid(D.AIController) ? D.AIController->GetPathFollowingComponent() : nullptr;
	return Path && Path->GetCurrentRequestId() == D.RequestId && Path->GetStatus() != EPathFollowingStatus::Idle
		? EStateTreeRunStatus::Running : EStateTreeRunStatus::Succeeded;
}

void FLomAnimalAction::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& D = Context.GetInstanceData(*this);
	auto* Path = IsValid(D.AIController) ? D.AIController->GetPathFollowingComponent() : nullptr;
	if (D.RequestId.IsValid() && Path && Path->GetCurrentRequestId() == D.RequestId)
		Path->AbortMove(*D.AIController, FPathFollowingResultFlags::OwnerFinished, D.RequestId);
	D.RequestId = FAIRequestID::InvalidRequest;
}
