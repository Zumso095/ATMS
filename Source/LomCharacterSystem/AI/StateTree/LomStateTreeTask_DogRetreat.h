#pragma once

#include "CoreMinimal.h"
#include "AI/StateTree/LomStateTreeTask_DogPatrol.h"
#include "LomStateTreeTask_DogRetreat.generated.h"

USTRUCT(meta=(DisplayName="Dog Retreat", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogRetreat : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogRetreat() : FLomDogBranch(ELomDogMode::Retreat) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};
