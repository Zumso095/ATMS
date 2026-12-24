#include "AI/StateTree/LomPigStateTree.h"
#include "AI/LomPigAIController.h"
#include "AI/LomPigCharacter.h"
#include "AI/LomAIHabitat.h"
#include "Components/SphereComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "StateTreeExecutionContext.h"

bool FLomPigOutsideHabitat::TestCondition(FStateTreeExecutionContext& Context) const
{
	const auto* AI = Cast<ALomPigAIController>(Context.GetInstanceData(*this).AIController);
	return AI && AI->NeedsReturn();
}

EStateTreeRunStatus FLomPigAction::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& D = Context.GetInstanceData(*this);
	auto* AI = Cast<ALomPigAIController>(D.AIController);
	auto* Pig = AI ? Cast<ALomPigCharacter>(AI->GetPawn()) : nullptr;
	if (!Pig || !Pig->HasAuthority()) return EStateTreeRunStatus::Failed;
	D.Move = FAIRequestID::InvalidRequest;
	D.Remaining = D.Timeout;
	if (D.Action == ELomPigAction::Rest)
	{
		D.Remaining = FMath::Max(FMath::FRandRange(0.4f, 1.1f), float(AI->ResumeAt - Pig->GetWorld()->GetTimeSeconds()));
		return EStateTreeRunStatus::Running;
	}
	if (D.Action == ELomPigAction::Watch) return EStateTreeRunStatus::Running;
	const bool bWander = D.Action == ELomPigAction::Wander;
	const FVector Start = Pig->GetNavAgentLocation();
	FVector Away = (Start - AI->Threat).GetSafeNormal2D();
	if (Away.IsNearlyZero()) Away = Pig->GetActorForwardVector();
	const bool bSmall = D.Action == ELomPigAction::BackAway;
	const float Distance = bSmall ? 85.f : FMath::FRandRange(125.f, 285.f);
	auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Pig->GetWorld());
	if (!Nav) return EStateTreeRunStatus::Failed;
	for (float Angle : {0.f, 40.f, -40.f, 75.f, -75.f})
	{
		FVector Goal;
		if (bWander)
		{
			if (!ULomAIHabitatLibrary::FindHabitatWanderPoint(AI, Goal)) break;
		}
		else
		{
			FNavLocation Projected;
			if (!Nav->ProjectPointToNavigation(Start + Away.RotateAngleAxis(Angle, FVector::UpVector) * Distance,
				Projected, FVector(40.,40.,100.), &Pig->GetNavAgentPropertiesRef())) continue;
			Goal = Projected.Location;
			const double Length = FVector::Dist2D(Start, Goal);
			if (Length < (bSmall ? 35. : 110.) || Length > (bSmall ? 120. : 300.)) continue;
			if (FVector::Dist2D(Goal, AI->Threat) <= FVector::Dist2D(Start, AI->Threat)) continue;
			if (bSmall && FVector::Dist2D(Goal, AI->Threat) > Pig->GuardZone->GetScaledSphereRadius()) continue;
			FVector Hit;
			if (UNavigationSystemV1::NavigationRaycast(Pig, Start, Goal, Hit, nullptr, AI)) continue;
		}
		FAIMoveRequest Request(Goal);
		Request.SetAcceptanceRadius(8.f);
		Request.SetReachTestIncludesAgentRadius(false);
		Request.SetAllowPartialPath(false);
		Request.SetProjectGoalLocation(false);
		Request.SetCanStrafe(bSmall);
		auto Move = AI->MoveTo(Request);
		if (Move.Code == EPathFollowingRequestResult::RequestSuccessful)
		{
			D.Move = Move.MoveId;
			return EStateTreeRunStatus::Running;
		}
		if (bWander) break;
	}
	return EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FLomPigAction::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& D = Context.GetInstanceData(*this);
	if (D.Action == ELomPigAction::Watch) return EStateTreeRunStatus::Running;
	D.Remaining -= DeltaTime;
	if (D.Remaining <= 0.f) return EStateTreeRunStatus::Succeeded;
	if (D.Action == ELomPigAction::Rest) return EStateTreeRunStatus::Running;
	const auto* Path = IsValid(D.AIController) ? D.AIController->GetPathFollowingComponent() : nullptr;
	return Path && Path->GetCurrentRequestId() == D.Move && Path->GetStatus() != EPathFollowingStatus::Idle
		? EStateTreeRunStatus::Running : EStateTreeRunStatus::Succeeded;
}

void FLomPigAction::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& D = Context.GetInstanceData(*this);
	auto* AI = Cast<ALomPigAIController>(D.AIController);
	if (!AI) return;
	if (D.Action == ELomPigAction::BackAway) AI->FinishRetreat();
	auto* Path = AI->GetPathFollowingComponent();
	if (D.Move.IsValid() && Path && Path->GetCurrentRequestId() == D.Move)
		Path->AbortMove(*AI, FPathFollowingResultFlags::OwnerFinished, D.Move);
	D.Move = FAIRequestID::InvalidRequest;
}
