#pragma once

#include "CoreMinimal.h"
#include "AI/LomIdleActivity.h"
#include "GameplayInteractionsTypes.h"
#include "GameplayTagContainer.h"
#include "LomStateTreeTask_InteractionActivity.generated.h"

UENUM()
enum class ELomInteractionPhase : uint8 { Perform, Prepare, Finish };

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomInteractionActivityData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Parameter")
	ELomInteractionPhase Phase = ELomInteractionPhase::Perform;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(EditCondition="Phase == ELomInteractionPhase::Perform"))
	ELomActivityEnd Completion = ELomActivityEnd::Duration;

	/** Matches the target name on the Motion Warping notify window of an authored montage. */
	UPROPERTY(EditAnywhere, Category="Parameter")
	FName WarpTargetName = TEXT("InteractionSlot");

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.1", Units="s"))
	float Timeout = 15.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(Categories="Jelly.AI.Idle"))
	FGameplayTag Activity;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(TitleProperty="Sequence"))
	TArray<FLomActivityClip> Animations;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.1", Units="s"))
	float MinSeconds = 1.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.1", Units="s"))
	float MaxSeconds = 3.f;

	UPROPERTY(Transient)
	TWeakObjectPtr<ULomIdleActivityComponent> Component;

	float Remaining = 0.f;
	uint32 Token = 0;
};

/** Each slot user has its own execution data. Leaving Perform cancels only its own activity. */
USTRUCT(meta=(DisplayName="Interaction Activity", Category="Gameplay Interaction"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_InteractionActivity : public FGameplayInteractionStateTreeTask
{
	GENERATED_BODY()
	using FInstanceDataType = FLomInteractionActivityData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
