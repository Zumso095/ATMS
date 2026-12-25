#include "AI/StateTree/LomStateTreeCondition_PigSevereThreat.h"
#include "StateTreeExecutionContext.h"
#include "AI/LomPigAIController.h"

bool FLomStateTreeCondition_PigSevereThreat::TestCondition(FStateTreeExecutionContext& Context) const
{
	const auto* AI = Cast<ALomPigAIController>(Context.GetInstanceData(*this).AIController);
	return AI && AI->HasSevereThreat();
}
