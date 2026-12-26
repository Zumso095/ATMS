#pragma once

#include "CoreMinimal.h"
#include "AITypes.h"
#include "StateTreeTaskBase.h"
#include "LomStateTreeTask_ReturnToHabitat.generated.h"

class AAIController;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomReturnToHabitatInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.5", Units="s"))
	float StuckSeconds = 2.5f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="1", Units="cm"))
	float ProgressDistance = 15.f;

	/** Zero keeps direct return. Positive values measure each leg along the navigable route. */
	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0", Units="cm"))
	float StepDistance = 0.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0", Units="cm"))
	float StepVariation = 0.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0", Units="s"))
	float PauseMin = 0.3f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0", Units="s"))
	float PauseMax = 0.7f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="1"))
	int32 MaxFailures = 4;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="1", Units="s"))
	float RetryPause = 8.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="1", Units="s"))
	float MaxReturnSeconds = 60.f;

	float Elapsed = 0.f;
	bool Exhausted() const { return Failures >= FMath::Max(1, MaxFailures) || Elapsed >= FMath::Max(1.f, MaxReturnSeconds); }

	UPROPERTY(Transient)
	TWeakObjectPtr<APawn> Pawn;

	FAIRequestID RequestId = FAIRequestID::InvalidRequest;
	FVector LastLocation = FVector::ZeroVector;
	FVector Destination = FVector::ZeroVector;
	FVector Waypoint = FVector::ZeroVector;
	bool bHasDestination = false;
	bool bIntermediate = false;
	float StationaryTime = 0.f;
	float RetryIn = 0.f;
	int32 Failures = 0;

	static FVector PointAlongRoute(TConstArrayView<FVector> Points, float Distance);
};

USTRUCT(meta=(DisplayName="STT Return To Habitat", Category="AI|Navigation"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_ReturnToHabitat : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomReturnToHabitatInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
