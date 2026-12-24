#pragma once

#include "CoreMinimal.h"
#include "AITypes.h"
#include "Components/ActorComponent.h"
#include "StateTreeTaskBase.h"
#include "StateTreeConditionBase.h"
#include "LomAnimalStateTree.generated.h"

class AAIController;

UCLASS()
class LOMCHARACTERSYSTEM_API ULomAnimalMovementContext : public UActorComponent
{
	GENERATED_BODY()
public:
	FVector Stimulus = FVector::ZeroVector;
	double ResumeAt = 0.;
};

UENUM()
enum class ELomAnimalAction : uint8 { Rest, Wander, StepAway };

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomAnimalActionData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	UPROPERTY(EditAnywhere, Category="Parameter")
	ELomAnimalAction Action = ELomAnimalAction::Rest;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="0.1", Units="s"))
	float Timeout = 14.f;

	UPROPERTY(EditAnywhere, Category="Parameter", meta=(ClampMin="1", Units="cm"))
	float StepDistance = 115.f;

	FAIRequestID RequestId = FAIRequestID::InvalidRequest;
	float Remaining = 0.f;
};

USTRUCT(meta=(DisplayName="Animal Movement", Category="AI|Animals"))
struct LOMCHARACTERSYSTEM_API FLomAnimalAction : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomAnimalActionData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomAnimalHomeData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;
};

USTRUCT(meta=(DisplayName="Outside Habitat", Category="AI|Animals"))
struct LOMCHARACTERSYSTEM_API FLomAnimalOutsideHabitat : public FStateTreeConditionCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomAnimalHomeData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};
