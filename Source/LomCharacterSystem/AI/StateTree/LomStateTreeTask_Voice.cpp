#include "AI/StateTree/LomStateTreeTask_Voice.h"

#include "AI/LomAIVoiceComponent.h"
#include "AIController.h"
#include "GameFramework/Pawn.h"
#include "StateTreeExecutionContext.h"

FLomStateTreeTask_Voice::FLomStateTreeTask_Voice()
{
	bShouldCallTick = false;
#if WITH_EDITORONLY_DATA
	bConsideredForCompletion = false;
#endif
}

EStateTreeRunStatus FLomStateTreeTask_Voice::EnterState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	APawn* Pawn = IsValid(Data.AIController) ? Data.AIController->GetPawn() : nullptr;
	Data.Component = Pawn ? Pawn->FindComponentByClass<ULomAIVoiceComponent>() : nullptr;
	Data.Token = Data.Component.IsValid() ? Data.Component->StartVoice(Data.Voice) : 0;
	return EStateTreeRunStatus::Running;
}

void FLomStateTreeTask_Voice::ExitState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	if (Data.Component.IsValid()) Data.Component->StopVoice(Data.Token);
	Data.Component.Reset();
	Data.Token = 0;
}
