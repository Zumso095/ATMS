#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "LomAIBehaviorStateComponent.generated.h"

/** A single active behavior on the replicated pawn. Only the server owns the state lease. */
UCLASS(ClassGroup=(AI), meta=(BlueprintSpawnableComponent))
class LOMCHARACTERSYSTEM_API ULomAIBehaviorStateComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	ULomAIBehaviorStateComponent();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintPure, Category="AI|Behavior")
	FGameplayTag GetBehaviorState() const { return BehaviorState; }

	uint32 EnterBehavior(FGameplayTag State);
	void ExitBehavior(uint32 Token);

private:
	UPROPERTY(Replicated)
	FGameplayTag BehaviorState;

	uint32 Generation = 0;
};
