#pragma once

#include "CoreMinimal.h"
#include "StateTreeTaskBase.h"
#include "AITypes.h"
#include "LomStateTreeTask_Wander.generated.h"

class AAIController;
class UPathFollowingComponent;

/** Request owned by a single running task. Only that request may be aborted on exit. */
struct FLomAnimalMoveRequest
{
	FAIRequestID Id = FAIRequestID::InvalidRequest;
	float Remaining = 0.f;
	// StateTree can relocate task data. Never capture its address in a path delegate.
	TSharedPtr<TOptional<bool>> Completion;
	FDelegateHandle FinishedHandle;

	EStateTreeRunStatus Start(AAIController& AI, FVector Goal, float Acceptance, float Timeout, bool bStrafe,
		bool bPartial = false, bool bProjectGoal = false);
	void Track(UPathFollowingComponent& Path, FAIRequestID RequestId, float Timeout);
	EStateTreeRunStatus Update(AAIController* AI, float DeltaTime);
	void Cancel(AAIController* AI);
};

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomWanderData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.1", Units="s"))
	float Timeout = 14.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0", Units="cm"))
	float AcceptanceRadius = 10.f;

	FLomAnimalMoveRequest Move;
};

USTRUCT(meta=(DisplayName="Wander in Habitat", Category="AI|Animals"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_Wander : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomWanderData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
