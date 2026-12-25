#pragma once

#include "CoreMinimal.h"
#include "StateTreeTaskBase.h"
#include "LomStateTreeTask_Rest.generated.h"

class AAIController;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomRestData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0", Units="s"))
	float MinSeconds = 1.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0", Units="s"))
	float MaxSeconds = 2.5f;

	float Remaining = 0.f;
};

USTRUCT(meta=(DisplayName="Rest in Habitat", Category="AI|Animals"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_Rest : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomRestData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
};
