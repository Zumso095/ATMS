#pragma once

#include "CoreMinimal.h"
#include "AI/LomIdleActivity.h"
#include "Engine/DataAsset.h"
#include "LomIdleProfile.generated.h"

USTRUCT(BlueprintType)
struct LOMCHARACTERSYSTEM_API FLomIdleObjectPreference
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Categories="Jelly.AI.SmartObjects"))
	FGameplayTag Category;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0"))
	float Weight = 1.f;
};

/** Shared configuration only. The user's component owns cooldowns and selection history. */
UCLASS(BlueprintType)
class LOMCHARACTERSYSTEM_API ULomIdleProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Local Activities", meta=(TitleProperty="Activity"))
	TArray<FLomIdleOption> Options;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Selection")
	bool bAvoidImmediateRepeat = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Smart Objects", meta=(Categories="Jelly.AI.Users"))
	FGameplayTagContainer UserTags;

	/** Weight of attempting one interaction relative to the sum of eligible local weights. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Smart Objects", meta=(ClampMin="0"))
	float SmartObjectWeight = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Smart Objects", meta=(ClampMin="0", Units="s"))
	float SmartObjectCooldown = 8.f;

	/** Empty allows any compatible interaction. Otherwise the highest matching positive weight wins. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Smart Objects", meta=(TitleProperty="Category"))
	TArray<FLomIdleObjectPreference> Preferences;

	/** At 1, a slot at the search radius receives half the weight of a nearby slot. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Selection", meta=(ClampMin="0"))
	float DistanceBias = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Navigation", meta=(ClampMin="1", Units="cm"))
	float SearchRadius = 800.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Navigation", meta=(ClampMin="5", Units="cm"))
	float AcceptanceRadius = 35.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Navigation", meta=(ClampMin="0.5", Units="s"))
	float ApproachTimeout = 12.f;

	float CollectLocalOptions(const ULomIdleActivityComponent& User, double Now, TArray<int32>& OutIndices) const;
	float ScoreSlot(const FGameplayTagContainer& Tags, double Distance, FGameplayTag& OutCategory) const;
};
