#pragma once

#include "CoreMinimal.h"
#include "StateTreeTaskBase.h"
#include "AI/LomPigAIController.h"
#include "LomStateTreeTask_PigPhase.generated.h"

class AAIController;

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomPigPhaseInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	float UntilScan = 0.f;
	double EnteredAt = 0.;
	double StepAt = 0.;
	bool bInsideClose = false;
	bool bUseControllerRotation = false;
	bool bOrientToMovement = false;
	float PreviousSpeed = 0.f;
};

USTRUCT(meta=(Hidden))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_PigPhase : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	explicit FLomStateTreeTask_PigPhase(ELomPigPhase InPhase = ELomPigPhase::Idle);
	using FInstanceDataType = FLomPigPhaseInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
protected:
	virtual void Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const {}
	static void EndReaction(ALomPigAIController& AI, AActor* Nearby);
private:
	ELomPigPhase Phase;
};

USTRUCT(meta=(DisplayName="Pig Idle", Category="AI|Pig"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_PigIdle : public FLomStateTreeTask_PigPhase
{
	GENERATED_BODY()
	FLomStateTreeTask_PigIdle() : FLomStateTreeTask_PigPhase(ELomPigPhase::Idle) {}
	virtual void Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const override;
};

USTRUCT(meta=(DisplayName="Pig Guard", Category="AI|Pig"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_PigGuard : public FLomStateTreeTask_PigPhase
{
	GENERATED_BODY()
	FLomStateTreeTask_PigGuard() : FLomStateTreeTask_PigPhase(ELomPigPhase::Guard) {}
	virtual void Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const override;
};

USTRUCT(meta=(DisplayName="Pig Agitated", Category="AI|Pig"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_PigAgitated : public FLomStateTreeTask_PigPhase
{
	GENERATED_BODY()
	FLomStateTreeTask_PigAgitated() : FLomStateTreeTask_PigPhase(ELomPigPhase::Agitated) {}
	virtual void Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const override;
};

USTRUCT(meta=(DisplayName="Pig Escape", Category="AI|Pig"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_PigEscape : public FLomStateTreeTask_PigPhase
{
	GENERATED_BODY()
	FLomStateTreeTask_PigEscape() : FLomStateTreeTask_PigPhase(ELomPigPhase::Escape) {}
	virtual void Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const override;
};
