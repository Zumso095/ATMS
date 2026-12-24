#pragma once
#include "CoreMinimal.h"
#include "AITypes.h"
#include "StateTreeTaskBase.h"
#include "StateTreeConditionBase.h"
#include "LomPigStateTree.generated.h"

class AAIController;

UENUM()
enum class ELomPigAction : uint8 { Rest, Wander, BackAway, Recoil, Watch };

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomPigActionData
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;
	UPROPERTY(EditAnywhere, Category="Parameter")
	ELomPigAction Action = ELomPigAction::Rest;
	UPROPERTY(EditAnywhere, Category="Parameter")
	float Timeout = 10.f;
	FAIRequestID Move = FAIRequestID::InvalidRequest;
	float Remaining = 0.f;
};

USTRUCT(meta=(DisplayName="Pig Action", Category="AI|Pig"))
struct LOMCHARACTERSYSTEM_API FLomPigAction : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomPigActionData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomPigConditionData
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;
};

USTRUCT(meta=(DisplayName="Pig Outside Habitat", Category="AI|Pig"))
struct LOMCHARACTERSYSTEM_API FLomPigOutsideHabitat : public FStateTreeConditionCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomPigConditionData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};
