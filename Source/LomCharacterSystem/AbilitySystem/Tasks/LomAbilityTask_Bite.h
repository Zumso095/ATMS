#pragma once

#include "CoreMinimal.h"
#include "Abilities/Tasks/AbilityTask.h"
#include "GameplayEffectTypes.h"
#include "LomAbilityTask_Bite.generated.h"

class ACharacter;
class UGameplayEffect;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FLomBiteFinished);

/** Server-only lifetime of one hold. Ending the owning GA also releases the victim. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomAbilityTask_Bite : public UAbilityTask
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintAssignable)
	FLomBiteFinished Finished;

	UFUNCTION(BlueprintCallable, Category="Ability|Tasks", meta=(HidePin="OwningAbility", DefaultToSelf="OwningAbility", BlueprintInternalUseOnly="true"))
	static ULomAbilityTask_Bite* Bite(UGameplayAbility* OwningAbility, FGameplayEventData EventData,
		TSubclassOf<UGameplayEffect> DamageEffect, float Damage = 5.f, float HoldSeconds = 5.f,
		float DamageInterval = 1.f, float MaxDistance = 300.f);

	virtual void Activate() override;
	virtual void OnDestroy(bool bAbilityEnded) override;
private:
	TWeakObjectPtr<ACharacter> Victim;
	TWeakObjectPtr<UAbilitySystemComponent> VictimASC;
	UPROPERTY()
	TSubclassOf<UGameplayEffect> DamageClass;
	FActiveGameplayEffectHandle Hold;
	FTimerHandle DamageTimer;
	FTimerHandle ReleaseTimer;
	FDelegateHandle VictimDeath;
	FDelegateHandle OwnerDeath;
	FDelegateHandle KnockChanged;
	void OnBlocked(const FGameplayTag Tag, int32 Count);
	double Deadline = 0.;
	float Duration = 0.f;
	float Interval = 0.f;
	float DamagePerHit = 0.f;
	float Range = 0.f;
	uint8 PreviousMode = 0;
	uint8 PreviousCustom = 0;
	bool bLocked = false;
	bool bCommitted = false;
	bool bFinished = false;

	bool ValidTarget() const;
	void DealDamage();
	void Finish();
	void Release();
};
