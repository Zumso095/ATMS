#pragma once

#include "CoreMinimal.h"
#include "AI/StateTree/LomStateTreeTask_DogPatrol.h"
#include "LomStateTreeTask_DogSearch.generated.h"

USTRUCT(meta=(DisplayName="Dog Investigate", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogInvestigate : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogInvestigate() : FLomDogBranch(ELomDogMode::Investigate) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};

USTRUCT(meta=(DisplayName="Dog Sniff", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogSniff : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogSniff() : FLomDogBranch(ELomDogMode::Sniff) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};

USTRUCT(meta=(DisplayName="Dog Track", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogTrack : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogTrack() : FLomDogBranch(ELomDogMode::Track) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};

USTRUCT(meta=(DisplayName="Dog Boundary", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogBoundary : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogBoundary() : FLomDogBranch(ELomDogMode::Boundary) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};
