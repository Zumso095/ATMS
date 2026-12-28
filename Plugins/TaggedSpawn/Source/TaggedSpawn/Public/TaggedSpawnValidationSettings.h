#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "GameplayTagContainer.h"
#include "TaggedSpawnValidationSettings.generated.h"

struct FTaggedSpawnEntry;
struct FTaggedSpawnPointSettings;
struct FTaggedSpawnSettings;
struct FTaggedSpawnZoneData;

/** Project-wide tag vocabulary. Only descendants of configured roots are valid field values. */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Tagged Spawn"))
class TAGGEDSPAWN_API UTaggedSpawnValidationSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Structural checks and exact placement matching remain active when this is off. */
	UPROPERTY(Config, EditAnywhere, Category="Tag Validation")
	bool bEnableValidation = false;

	UPROPERTY(Config, EditAnywhere, Category="Tag Validation")
	FGameplayTagContainer SpawnTypeRoots;

	UPROPERTY(Config, EditAnywhere, Category="Tag Validation")
	FGameplayTagContainer SizeRoots;

	UPROPERTY(Config, EditAnywhere, Category="Tag Validation")
	FGameplayTagContainer ValueRoots;

	UPROPERTY(Config, EditAnywhere, Category="Tag Validation")
	FGameplayTagContainer PlacementRoots;

	UPROPERTY(Config, EditAnywhere, Category="Tag Validation")
	FGameplayTagContainer ZoneRoots;

	/** Exact spawn type to one or more allowed category branches. */
	UPROPERTY(Config, EditAnywhere, Category="Tag Validation")
	TMap<FGameplayTag, FGameplayTagContainer> CategoryRootsByType;

	FString CheckType(FGameplayTag Type) const;
	FString CheckSettings(const FTaggedSpawnSettings& Settings) const;
	FString CheckEntryTags(const FTaggedSpawnEntry& Entry) const;
	FString CheckPointTags(const FTaggedSpawnPointSettings& Point) const;
	FString CheckZoneTags(const FTaggedSpawnZoneData& Zone) const;
	FString CheckMultipliers(const TMap<FGameplayTag, float>& Weights, FGameplayTag Type = {}) const;
};
