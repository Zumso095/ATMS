#pragma once

#include "CoreMinimal.h"
#include "StateTreeConditionBase.h"
#include "LomStateTreeCondition_PigSevereThreat.generated.h"

class AAIController;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomPigSevereThreatData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;
};

USTRUCT(meta=(DisplayName="Pig Severe Threat", Category="AI|Pig"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeCondition_PigSevereThreat : public FStateTreeConditionCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomPigSevereThreatData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};
