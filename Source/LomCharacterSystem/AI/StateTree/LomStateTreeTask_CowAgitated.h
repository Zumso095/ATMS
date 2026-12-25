#pragma once

#include "CoreMinimal.h"
#include "StateTreeTaskBase.h"
#include "LomStateTreeTask_CowAgitated.generated.h"

class AAIController;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomCowAgitatedData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	double EnteredAt = 0.;
	double CheckAt = 0.;
	double Deadline(double LastImpact, float Duration) const
	{
		return FMath::Max(EnteredAt, LastImpact) + FMath::Max(.1f, Duration);
	}
	bool CanSettle(double Now, double LastImpact, float Duration, bool bTouching) const
	{
		return !bTouching && Now >= Deadline(LastImpact, Duration);
	}
};

USTRUCT(meta=(DisplayName="Cow Agitated", Category="AI|Cow"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_CowAgitated : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	FLomStateTreeTask_CowAgitated();
	using FInstanceDataType = FLomCowAgitatedData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
};
