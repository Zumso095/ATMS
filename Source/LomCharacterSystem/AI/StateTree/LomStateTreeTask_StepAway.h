#pragma once

#include "CoreMinimal.h"
#include "StateTreeTaskBase.h"
#include "AI/StateTree/LomStateTreeTask_Wander.h"
#include "LomStateTreeTask_StepAway.generated.h"

class AAIController;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomStepAwayData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="1", Units="cm"))
	float MinDistance = 115.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="1", Units="cm"))
	float MaxDistance = 115.f;

	UPROPERTY(EditAnywhere, Category="Parameter")
	bool bKeepGuardRange = false;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.1", Units="s"))
	float Timeout = 14.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0", Units="cm"))
	float AcceptanceRadius = 10.f;

	FLomAnimalMoveRequest Move;
};

USTRUCT(meta=(DisplayName="Step Away", Category="AI|Animals"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_StepAway : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomStepAwayData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
