#include "AI/StateTree/LomStateTreeTask_BehaviorState.h"

#include "AI/LomAICharacter.h"
#include "AIController.h"
#include "GameFramework/Pawn.h"
#include "StateTreeExecutionContext.h"

FLomStateTreeTask_BehaviorState::FLomStateTreeTask_BehaviorState()
{
	bShouldCallTick = false;
#if WITH_EDITORONLY_DATA
	bConsideredForCompletion = false;
#endif
}

EStateTreeRunStatus FLomStateTreeTask_BehaviorState::EnterState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	APawn* Pawn = IsValid(Data.AIController) ? Data.AIController->GetPawn() : nullptr;
	Data.Character = Cast<ALomAICharacter>(Pawn);
	Data.Token = Data.Character.IsValid() ? Data.Character->EnterBehavior(Data.State) : 0;
	return EStateTreeRunStatus::Running;
}

void FLomStateTreeTask_BehaviorState::ExitState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	if (Data.Character.IsValid()) Data.Character->ExitBehavior(Data.Token);
	Data.Character.Reset();
	Data.Token = 0;
}
