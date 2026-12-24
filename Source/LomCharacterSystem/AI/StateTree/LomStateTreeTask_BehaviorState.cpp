#include "AI/StateTree/LomStateTreeTask_BehaviorState.h"

#include "AI/LomAIBehaviorStateComponent.h"
#include "AIController.h"
#include "GameFramework/Pawn.h"
#include "StateTreeExecutionContext.h"

FLomStateTreeTask_BehaviorState::FLomStateTreeTask_BehaviorState()
{
	bShouldCallTick = false;
	bConsideredForCompletion = false;
}

EStateTreeRunStatus FLomStateTreeTask_BehaviorState::EnterState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	APawn* Pawn = IsValid(Data.AIController) ? Data.AIController->GetPawn() : nullptr;
	Data.Component = Pawn ? Pawn->FindComponentByClass<ULomAIBehaviorStateComponent>() : nullptr;
	Data.Token = Data.Component.IsValid() ? Data.Component->EnterBehavior(Data.State) : 0;
	return EStateTreeRunStatus::Running;
}

void FLomStateTreeTask_BehaviorState::ExitState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	if (Data.Component.IsValid()) Data.Component->ExitBehavior(Data.Token);
	Data.Component.Reset();
	Data.Token = 0;
}
