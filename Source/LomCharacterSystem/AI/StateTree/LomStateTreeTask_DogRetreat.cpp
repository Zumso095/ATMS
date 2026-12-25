#include "AI/StateTree/LomStateTreeTask_DogRetreat.h"

void FLomStateTreeTask_DogRetreat::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	Data.Deadline = Now + AI.RetreatSeconds;
}

void FLomStateTreeTask_DogRetreat::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	if (Now < Data.Deadline) return;
	if (!AI.bResumeChaseAfterRetreat)
		for (auto& Pair : AI.Contacts) Pair.Value.IgnoreUntil = Now + AI.SearchSeconds;
	AI.ClearTarget();
}
