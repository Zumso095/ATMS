#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "StateTreeTaskBase.h"
#include "LomStateTreeTask_Voice.generated.h"

class AAIController;
class ULomAIVoiceComponent;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomStateTreeVoiceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(Categories="Jelly.AI.Voice"))
	FGameplayTag Voice;

	UPROPERTY(Transient)
	TWeakObjectPtr<ULomAIVoiceComponent> Component;

	int32 Token = 0;
};

/** Background task on the owning state. Does not determine when that state completes. */
USTRUCT(meta=(DisplayName="NPC Voice", Category="AI|Audio"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_Voice : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	FLomStateTreeTask_Voice();
	using FInstanceDataType = FLomStateTreeVoiceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
