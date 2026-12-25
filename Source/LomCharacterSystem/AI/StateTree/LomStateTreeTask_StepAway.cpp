#include "AI/StateTree/LomStateTreeTask_StepAway.h"
#include "StateTreeExecutionContext.h"
#include "AI/LomAIController.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "NavigationSystem.h"

EStateTreeRunStatus FLomStateTreeTask_StepAway::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	auto* AI = Cast<ALomAIController>(Data.AIController);
	auto* Animal = IsValid(AI) ? Cast<ACharacter>(AI->GetPawn()) : nullptr;
	if (!IsValid(Animal) || !AI->HasAuthority()) return EStateTreeRunStatus::Failed;
	auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(AI->GetWorld());
	if (!Nav) return EStateTreeRunStatus::Failed;
	const FVector Start = Animal->GetNavAgentLocation();
	const FVector Source = AI->StepSource;
	FVector Away = (Start - Source).GetSafeNormal2D();
	if (Away.IsNearlyZero()) Away = Animal->GetActorForwardVector();
	const auto* Body = Animal->GetCapsuleComponent();
	const float Distance = FMath::FRandRange(Data.MinDistance, FMath::Max(Data.MinDistance, Data.MaxDistance));
	const float Side = FMath::RandBool() ? 1.f : -1.f;
	for (float Angle : {0.f, 40.f, -40.f, 75.f, -75.f})
	{
		FNavLocation Projected;
		if (!Nav->ProjectPointToNavigation(Start + Away.RotateAngleAxis(Side * Angle, FVector::UpVector) * Distance,
			Projected, FVector(40., 40., 100.), &Animal->GetNavAgentPropertiesRef())) continue;
		const FVector Goal = Projected.Location;
		const double Length = FVector::Dist2D(Start, Goal);
		if (Length < Data.MinDistance * 0.8f || Length > Data.MaxDistance * 1.05f ||
			FVector::Dist2D(Goal, Source) <= FVector::Dist2D(Start, Source)) continue;
		if (Data.bKeepGuardRange && FVector::Dist2D(Goal, Source) > AI->GetGuardRadius()) continue;
		FVector Hit;
		if (UNavigationSystemV1::NavigationRaycast(Animal, Start, Goal, Hit, AI->GetDefaultNavigationFilterClass(), AI)) continue;
		const FVector Center = Animal->GetActorLocation();
		if (Animal->GetWorld()->SweepTestByProfile(Center, Center + (Goal - Start), FQuat::Identity,
			Body->GetCollisionProfileName(), Body->GetCollisionShape(-3.f),
			FCollisionQueryParams(SCENE_QUERY_STAT(AnimalStep), false, Animal))) continue;
		const auto Status = Data.Move.Start(*AI, Goal, Data.AcceptanceRadius, Data.Timeout, Data.bKeepGuardRange);
		if (Status != EStateTreeRunStatus::Failed) return Status;
	}
	return EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FLomStateTreeTask_StepAway::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	return Data.Move.Update(Data.AIController, DeltaTime);
}

void FLomStateTreeTask_StepAway::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	Data.Move.Cancel(Data.AIController);
}
