#pragma once

#include "CoreMinimal.h"
#include "AITypes.h"
#include "Components/ActorComponent.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "StateTreeTaskBase.h"
#include "LomStateTreeTask_Escape.generated.h"

class AAIController;

/** Last known threat for the current escape, supplied by a sibling BP task on the server. */
UCLASS(Transient)
class LOMCHARACTERSYSTEM_API ULomEscapeSourceComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	TOptional<FVector> Threat;
};

UCLASS()
class LOMCHARACTERSYSTEM_API ULomEscapeLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Navigation")
	static void SetEscapeThreat(AAIController* Controller, FVector ThreatLocation);
};

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomEscapeInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	/** Bind a location directly when no Blueprint task publishes the threat. */
	UPROPERTY(EditAnywhere, Category="Parameter")
	bool bUseBoundLocation = false;

	UPROPERTY(EditAnywhere, Category="Parameter")
	FVector ThreatLocation = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="100", Units="cm"))
	float LegDistance = 800.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.2", Units="s"))
	float StuckSeconds = 0.8f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="1", Units="cm"))
	float ProgressDistance = 15.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.1", Units="s"))
	float ReplanInterval = 0.45f;

	UPROPERTY(Transient)
	TWeakObjectPtr<APawn> Pawn;

	FAIRequestID RequestId = FAIRequestID::InvalidRequest;
	FVector LastLocation = FVector::ZeroVector;
	FVector Goal = FVector::ZeroVector;
	FVector InitialDirection = FVector::ZeroVector;
	FVector BlockedDirection = FVector::ZeroVector;
	float StationaryTime = 0.f;
	float RetryIn = 0.f;
	int32 Failures = 0;

	static double ScoreRoute(TConstArrayView<FVector> Points, const FVector& Threat, const FVector& Blocked);
};

/** Movement only. The owning behavior decides when to stop fleeing. */
USTRUCT(meta=(DisplayName="STT Escape From Threat", Category="AI|Navigation"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_Escape : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	FLomStateTreeTask_Escape();
	using FInstanceDataType = FLomEscapeInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
