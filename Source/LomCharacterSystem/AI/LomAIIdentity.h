#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LomAIIdentity.generated.h"

/** Registered species and faction tags from the actor's defaults or gameplay tag interface. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomAIIdentity : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintPure, Category="AI|Identity")
	static FGameplayTag Species(const AActor* Subject);

	UFUNCTION(BlueprintPure, Category="AI|Identity")
	static FGameplayTag Faction(const AActor* Subject);

	UFUNCTION(BlueprintPure, Category="AI|Identity")
	static bool IsPlayerTarget(const AActor* Subject);

	UFUNCTION(BlueprintPure, Category="AI|Identity")
	static bool IsFarmPredator(const AActor* Subject);

	static bool IsHumanNPC(const AActor* Subject);

	/** Source veto used by SensoryFilter before accumulating or dispatching a stimulus. */
	UFUNCTION(BlueprintPure, Category="AI|Identity")
	static bool IgnoresHumanNPC(const AActor* Observer, const AActor* Source);

	/** Farm proximity only. Hostility toward players is not hostility toward livestock. */
	UFUNCTION(BlueprintPure, Category="AI|Identity")
	static bool IsGuardThreat(const AActor* Subject);

	UFUNCTION(BlueprintPure, Category="AI|Identity")
	static bool IsDog(const AActor* Subject);

	UFUNCTION(BlueprintPure, Category="AI|Identity")
	static bool IsChicken(const AActor* Subject);
};
