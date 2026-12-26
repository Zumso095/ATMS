#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "GameplayTagContainer.h"
#include "LomAIController.generated.h"

class UAbilitySystemComponent;
class UStateTreeAIComponent;

/** Server lifecycle and delivery of facts shared by NPCs. State selection belongs to the tree. */
UCLASS(Blueprintable)
class LOMCHARACTERSYSTEM_API ALomAIController : public AAIController
{
	GENERATED_BODY()
public:
	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual FPathFollowingRequestResult MoveTo(const FAIMoveRequest& Request, FNavPathSharedPtr* OutPath = nullptr) override;

	UFUNCTION(BlueprintPure, Category="AI")
	bool IsAIBlocked() const { return bBlocked; }

	// Per-possession movement facts used by the active StateTree tasks.
	virtual float GetGuardRadius() const { return StepGuardRadius; }

	UPROPERTY(Transient, BlueprintReadWrite, Category="AI|Movement", meta=(Units="cm"))
	float StepGuardRadius = 0.f;

	UPROPERTY(Transient, BlueprintReadWrite, Category="AI|Movement")
	FVector StepSource = FVector::ZeroVector;

	UPROPERTY(Transient, BlueprintReadWrite, Category="AI|Movement")
	double ResumeAt = 0.;
	TOptional<FVector> EscapeThreat;

protected:
	/** Initialize perception and other Pawn-dependent facts before any evaluator can run. */
	UFUNCTION(BlueprintNativeEvent, Category="AI")
	void PrepareBehavior(APawn* PossessedPawn);
	virtual void PrepareBehavior_Implementation(APawn* PossessedPawn) {}

	UPROPERTY(Transient)
	TObjectPtr<UStateTreeAIComponent> ManagedTree;

	bool bRestrictToDefaultNavigationFilter = false;
	void ConfigureSight(FName Name, float Radius, float LoseRadius);
	void StartBehavior();
	void StopBehavior();
	void NotifyBehavior(FName Tag);
	virtual void OnControlChanged(bool bNowBlocked) {}

	UFUNCTION(BlueprintImplementableEvent, Category="AI")
	void OnControlRestored();

private:
	void KnockChanged(const FGameplayTag Tag, int32 Count);
	void SendControlEvent(bool bBlock);
	TWeakObjectPtr<UAbilitySystemComponent> ObservedASC;
	FDelegateHandle KnockHandle;
	bool bBlocked = false;
};
