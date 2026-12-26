#pragma once

#include "CoreMinimal.h"
#include "AI/StateTree/LomStateTreeTask_DogPatrol.h"
#include "LomStateTreeTask_DogAttack.generated.h"

USTRUCT(meta=(DisplayName="Dog Warn", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogWarn : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogWarn() : FLomDogBranch(ELomDogMode::Warn) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const override;
};

USTRUCT(meta=(DisplayName="Dog Pounce", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogPounce : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogPounce() : FLomDogBranch(ELomDogMode::Pounce) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const override;
};

USTRUCT(meta=(DisplayName="Dog Maul", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogMaul : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogMaul() : FLomDogBranch(ELomDogMode::Maul) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
};
