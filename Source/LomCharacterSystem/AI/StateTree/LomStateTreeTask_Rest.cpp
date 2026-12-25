#include "AI/StateTree/LomStateTreeTask_Rest.h"
#include "StateTreeExecutionContext.h"
#include "AI/LomAIController.h"

EStateTreeRunStatus FLomStateTreeTask_Rest::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	auto* AI = Data.AIController.Get();
	if (!IsValid(AI) || !AI->GetPawn()) return EStateTreeRunStatus::Failed;
	Data.Remaining = FMath::FRandRange(Data.MinSeconds, FMath::Max(Data.MinSeconds, Data.MaxSeconds));
	if (auto* Animal = Cast<ALomAIController>(AI))
		Data.Remaining = FMath::Max(Data.Remaining, float(Animal->ResumeAt - AI->GetWorld()->GetTimeSeconds()));
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FLomStateTreeTask_Rest::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	Data.Remaining -= DeltaTime;
	return Data.Remaining <= 0.f ? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Running;
}
