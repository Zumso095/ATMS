#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "StateTreeTaskBase.h"
#include "LomStateTreeTask_BehaviorState.generated.h"

class AAIController;
class ULomAIBehaviorStateComponent;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomStateTreeBehaviorStateData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(Categories="Jelly.AI.State"))
	FGameplayTag State;

	UPROPERTY(Transient)
	TWeakObjectPtr<ULomAIBehaviorStateComponent> Component;

	uint32 Token = 0;
};

/** Place on mutually exclusive behavior roots. Child tasks do not select animation clips. */
USTRUCT(meta=(DisplayName="Publish NPC Behavior", Category="AI|Behavior"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_BehaviorState : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	FLomStateTreeTask_BehaviorState();
	using FInstanceDataType = FLomStateTreeBehaviorStateData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
