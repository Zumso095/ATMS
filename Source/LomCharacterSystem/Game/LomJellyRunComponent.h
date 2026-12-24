#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LomJellyRunComponent.generated.h"

class AGameModeBase;
class UAbilitySystemComponent;

/** One server-owned decision per GameMode. Gameplay and reward calculation stay in Jelly. */
UCLASS(Transient)
class LOMCHARACTERSYSTEM_API ULomJellyRunComponent : public UActorComponent
{
	GENERATED_BODY()

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class ULomJellyRunLibrary;
	friend struct FLomJellyRunTestAccess;

	enum class EDecision : uint8 { Open, Starting, Evacuated, Defeated, Closed };
	EDecision Decision = EDecision::Open;
	FTimerHandle DefeatTimer;
	uint32 Generation = 0;
	FDelegateHandle SpawnListener;
	TWeakObjectPtr<UClass> PendingPawnClass;
	TMap<TWeakObjectPtr<UAbilitySystemComponent>, FDelegateHandle> DeathListeners;

	bool CommitStart(bool bReady, FTimerHandle& CheckTimer, FTimerHandle& StartTimer);
	bool CommitOutcome(EDecision Outcome, FTimerHandle& Leaving);
	void Schedule(UClass* PawnClass);
	void OnDeathTagChanged(FGameplayTag Tag, int32 Count);
	void OnActorSpawned(AActor* Actor);
	void DeferDefeat(uint32 ExpectedGeneration);
	void ConfirmDefeat(uint32 ExpectedGeneration);
	bool CommitDefeat(uint32 ExpectedGeneration, FTimerHandle& Leaving);
	void CancelDefeat();
};

UCLASS()
class LOMCHARACTERSYSTEM_API ULomJellyRunLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Insert before resetting stats and recording the lobby start. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Jelly|Run",
		meta=(DefaultToSelf="GameMode", ExpandBoolAsExecs="ReturnValue"))
	static bool TryCommitRunStart(AGameModeBase* GameMode);

	/** Claim the result before FinalMoney or damage can trigger other completion paths. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Jelly|Run",
		meta=(DefaultToSelf="GameMode", ExpandBoolAsExecs="ReturnValue"))
	static bool TryFinishEvacuation(AGameModeBase* GameMode);

	/** Replaces the death delay. Calls ConfirmTeamDefeat on this GameMode once if the wipe still holds. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Jelly|Run", meta=(DefaultToSelf="GameMode"))
	static void ScheduleDefeatCheck(AGameModeBase* GameMode);
};
