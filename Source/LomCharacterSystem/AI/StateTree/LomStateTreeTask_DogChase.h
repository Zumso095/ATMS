#pragma once

#include "CoreMinimal.h"
#include "AI/StateTree/LomStateTreeTask_DogPatrol.h"
#include "LomStateTreeTask_DogChase.generated.h"

USTRUCT(meta=(DisplayName="Dog Pursue", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogPursue : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogPursue() : FLomDogBranch(ELomDogMode::Pursue) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};

USTRUCT(meta=(DisplayName="Dog Intercept", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogIntercept : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogIntercept() : FLomDogBranch(ELomDogMode::Intercept) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};
