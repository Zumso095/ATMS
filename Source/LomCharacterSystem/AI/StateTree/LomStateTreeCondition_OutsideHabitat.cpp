#include "AI/StateTree/LomStateTreeCondition_OutsideHabitat.h"
#include "StateTreeExecutionContext.h"
#include "AIController.h"
#include "AI/LomAIHabitat.h"

bool FLomStateTreeCondition_OutsideHabitat::TestCondition(FStateTreeExecutionContext& Context) const
{
	const auto* AI = Context.GetInstanceData(*this).AIController.Get();
	const APawn* Pawn = IsValid(AI) ? AI->GetPawn() : nullptr;
	const auto* Home = FLomAIHabitatData::Find(Pawn);
	return Home && !Home->Contains(Pawn->GetActorLocation());
}
