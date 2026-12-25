#include "AI/StateTree/LomStateTreeTask_CowAgitated.h"
#include "AI/LomCowAIController.h"
#include "AI/LomCowCharacter.h"
#include "StateTreeExecutionContext.h"

FLomStateTreeTask_CowAgitated::FLomStateTreeTask_CowAgitated()
{
	bShouldCallTick = true;
	bConsideredForCompletion = false;
}

EStateTreeRunStatus FLomStateTreeTask_CowAgitated::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	auto* AI = Cast<ALomCowAIController>(Data.AIController);
	if (!AI || !AI->HasAuthority() || !AI->GetPawn()) return EStateTreeRunStatus::Failed;
	Data.EnteredAt = AI->GetWorld()->GetTimeSeconds();
	Data.CheckAt = Data.Deadline(AI->LastImpact, AI->CalmSeconds);
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FLomStateTreeTask_CowAgitated::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	auto* AI = Cast<ALomCowAIController>(Data.AIController);
	auto* Cow = AI ? Cast<ALomCowCharacter>(AI->GetPawn()) : nullptr;
	if (!Cow) return EStateTreeRunStatus::Failed;
	const double Now = AI->GetWorld()->GetTimeSeconds();
	if (AI->IsAIBlocked() || Now < Data.CheckAt) return EStateTreeRunStatus::Running;
	Data.CheckAt = Data.Deadline(AI->LastImpact, AI->CalmSeconds);
	if (Now < Data.CheckAt) return EStateTreeRunStatus::Running;
	Data.CheckAt = Now + .2;
	if (Data.CanSettle(Now, AI->LastImpact, AI->CalmSeconds, Cow->HasPlayerContact()))
	{
		AI->ResumeAt = Now + AI->ReturnDelay;
		AI->NotifyBehavior(TEXT("Jelly.AI.Cow.Idle"));
	}
	return EStateTreeRunStatus::Running;
}
