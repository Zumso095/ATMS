#pragma once

#include "CoreMinimal.h"
#include "AITypes.h"
#include "AI/LomIdleActivity.h"
#include "GameplayInteractionContext.h"
#include "SmartObjectSubsystem.h"
#include "StateTreeTaskBase.h"
#include "LomStateTreeTask_IdleActivity.generated.h"

class AAIController;
class ULomIdleProfile;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomIdleActivityInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	UPROPERTY(EditAnywhere, Category="Parameter")
	TObjectPtr<ULomIdleProfile> Profile = nullptr;

	FGameplayTag PendingCategory;

	UPROPERTY(Transient)
	FGameplayInteractionContext Interaction;

	UPROPERTY(Transient)
	TWeakObjectPtr<AActor> ObjectActor;

	UPROPERTY(Transient)
	TWeakObjectPtr<APawn> Pawn;

	UPROPERTY(Transient)
	TWeakObjectPtr<ULomIdleActivityComponent> Activities;

	UPROPERTY(Transient)
	FSmartObjectClaimHandle Claim;

	FAIRequestID MoveID = FAIRequestID::InvalidRequest;
	FTransform Target = FTransform::Identity;
	int32 Choice = INDEX_NONE;
	uint32 Token = 0;
	float Remaining = 0.f;
	bool bApproaching = false;
	bool bHasTarget = false;
	bool bInteracting = false;
};

/** One owner holds the reservation continuously through approach, occupation and cancellation. */
USTRUCT(meta=(DisplayName="STT Idle Activity", Category="AI|Idle"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_IdleActivity : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomIdleActivityInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
