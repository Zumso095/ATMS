#pragma once
#include "CoreMinimal.h"
#include "AITypes.h"
#include "GameplayInteractionContext.h"
#include "SmartObjectSubsystem.h"
#include "StateTreeTaskBase.h"
#include "LomStateTreeTask_HunterCombat.generated.h"

class ULomHunterCombatComponent;
class AAIController;

UENUM()
enum class ELomHunterAction : uint8
{
	Work, Guard, Draw, Patrol, Trap, Windup, Shield, Rage, PursueSource, Investigate, Chase, Attack, Search, Alerted, Cooldown
};

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomHunterTaskData
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category="Parameter") ELomHunterAction Action = ELomHunterAction::Work;
	UPROPERTY(Transient) TWeakObjectPtr<AAIController> AI;
	UPROPERTY(Transient) TWeakObjectPtr<ULomHunterCombatComponent> Combat;
	UPROPERTY(Transient) TWeakObjectPtr<AActor> Spot;
	UPROPERTY(Transient) TWeakObjectPtr<AActor> Focus;
	FAIRequestID Move = FAIRequestID::InvalidRequest;
	FSmartObjectClaimHandle Claim;
	FGameplayInteractionContext Interaction;
	FVector Goal = FVector::ZeroVector;
	double Until = 0;
	double Next = 0;
	int32 Index = 0;
	bool bStarted = false;
	bool bInteracting = false;
	bool bDeferred = false;
};

USTRUCT(meta=(DisplayName="Hunter Action", Category="AI|Hunter"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_HunterCombat : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomHunterTaskData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
