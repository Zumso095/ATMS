#pragma once

#include "CoreMinimal.h"
#include "StateTreeConditionBase.h"
#include "LomStateTreeCondition_OutsideHabitat.generated.h"

class AAIController;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomOutsideHabitatData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;
};

USTRUCT(meta=(DisplayName="Outside Habitat", Category="AI|Animals"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeCondition_OutsideHabitat : public FStateTreeConditionCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomOutsideHabitatData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};
