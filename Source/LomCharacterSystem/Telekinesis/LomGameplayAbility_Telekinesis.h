#pragma once

#include "CoreMinimal.h"
#include "AbilitySystem/Ability/LomGameplayAbility.h"
#include "TimerManager.h"
#include "LomGameplayAbility_Telekinesis.generated.h"

class ULomJellyTKPilot;
class ALomTelekinesisBody;
struct FOnAttributeChangeData;

/** AbilitySet grants supply the concrete class, input and GAS settings. */
UCLASS(Blueprintable)
class LOMCHARACTERSYSTEM_API ULomGameplayAbility_Telekinesis : public ULomGameplayAbility
{
	GENERATED_BODY()

public:
	ULomGameplayAbility_Telekinesis();
	static FGameplayAbilitySpec* FindUniqueGrant(UAbilitySystemComponent* ASC);

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Telekinesis|Targeting", meta=(ClampMin="0", ClampMax="1"))
	float AimAssistMinDot = 0.995f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Telekinesis|Targeting", meta=(ClampMin="0", Units="cm"))
	float AimAssistExtraRange = 50.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Telekinesis|Targeting", meta=(ClampMin="1", Units="cm"))
	float GrabRange = 300.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Telekinesis|Targeting", meta=(ClampMin="1", Units="cm"))
	float BreakDistance = 500.f;

	TSubclassOf<UGameplayEffect> GetBreakEffect() const { return BreakEffect; }
	virtual void InputReleased(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo) override;

	virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr,
		FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;

protected:
	/** Use the cost effect as the entry check when a periodic effect already charges the hold. */
	UPROPERTY(EditDefaultsOnly, Category="Telekinesis|Effects")
	bool bPeriodicCostOnly = false;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis|Effects")
	TSubclassOf<UGameplayEffect> HoldEffect;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis|Effects")
	TSubclassOf<UGameplayEffect> MovementEffect;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis|Effects")
	TSubclassOf<UGameplayEffect> RestorationEffect;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis|Effects")
	TSubclassOf<UGameplayEffect> BreakEffect;

	/** The Blueprint owns the Jelly message payload and item presentation. */
	UFUNCTION(BlueprintImplementableEvent, Category="Telekinesis")
	void HoldChanged(AActor* Avatar, AActor* Item, bool bHolding, bool bUpdateMaterial);

	virtual void ApplyCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo) const override;
	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;

private:
	void HandleGripEnded();
	void CheckServerGripStarted();
	void HandleDeathTag(FGameplayTag Tag, int32 Count);
	void HandleManaChanged(const FOnAttributeChangeData& Change);
	void StartHoldEffects();
	void StopHoldEffects(UAbilitySystemComponent* ASC);
	void ApplyHoldEffect(UAbilitySystemComponent* ASC, TSubclassOf<UGameplayEffect> Effect, const float* Speed = nullptr);

	TWeakObjectPtr<ULomJellyTKPilot> ActivePilot;
	TWeakObjectPtr<AActor> HeldItem;
	TWeakObjectPtr<ALomTelekinesisBody> HeldBody;
	TArray<FActiveGameplayEffectHandle> AppliedEffects;
	FDelegateHandle ManaHandle;
	bool bStartedEffects = false;
	FDelegateHandle GripEndedHandle;
	FDelegateHandle ServerGripEndedHandle;
	FTimerHandle ServerGripDeadline;
};
