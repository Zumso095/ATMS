#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "TaggedSpawnMessages.h"
#include "TaggedSpawnTypes.generated.h"

class UTaggedSpawnValidationSettings;

/** Type tags belong to the project. Phases that grant bonuses must precede all spending phases. */
USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnTypeRules
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	int32 GenerationOrder = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	bool bRequireSize = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	bool bRequirePlacement = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	bool bUseValueWeight = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	bool bConsumesBudget = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	bool bCanModifyZoneBudget = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, float> TagMultipliers;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0"))
	int32 LevelBudget = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0"))
	float ValueMatchWeight = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, FTaggedSpawnTypeRules> TypeRules;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, float> TagMultipliers;

	const UTaggedSpawnValidationSettings& GetTagValidation() const;
#if WITH_DEV_AUTOMATION_TESTS
	// Isolate synthetic tag vocabularies without mutating the project's settings object.
	TWeakObjectPtr<UTaggedSpawnValidationSettings> TestValidation;
#endif
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnZoneData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FName ZoneID;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTagContainer ZoneTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0"))
	float BudgetWeightMin = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0"))
	float BudgetWeightMax = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, float> TagMultipliers;
};

/** Editable part of a point. Its identity, zone and world transform are supplied by the level. */
USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnPointSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	bool bEnabled = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0", ClampMax="1"))
	float SpawnChance = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTag SpawnType;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTagContainer CategoryTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTagContainer SizeTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTag ValueTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTag PlacementTag;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnPointData : public FTaggedSpawnPointSettings
{
	GENERATED_BODY()

	/** Optional actor label for diagnostics. Never used as a placement key. */
	FString DebugName;

	/** Kept in the report even if no unique zone could be resolved in the world. */
	bool bUnassigned = false;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FGuid PointID;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FName ZoneID;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FTransform Transform = FTransform::Identity;
};

/** Shared catalogue fields. A zero limit means unlimited. */
USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnWeights
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0.000001"))
	float BaseWeight = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, float> CategoryWeights;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0"))
	int32 MaxPerZone = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTagContainer AdditionalTags;

	/** Only allow matching Additional or EnsureMinimum requests to place this entry. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	bool bRequestOnly = false;
};

/** Resolved catalogue record. The planner never loads the referenced gameplay assets. */
USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnEntry : public FTaggedSpawnWeights
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FName SpawnID;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FGameplayTag SpawnType;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, float> SizeWeights;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FGameplayTag ValueTag;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FGameplayTag PlacementTag;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	float PlacementWeight = 0.f;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	int32 ZoneBudgetBonus = 0;

	/** Soft identity for matching exact class requests. No load is performed here. */
	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	TSoftClassPtr<UObject> SourceClass;

	/** Supplied by the integration. A negative price is unresolved and invalid for budgeted types. */
	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	int32 Price = -1;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnGenerationInput
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	int32 Seed = 0;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FTaggedSpawnSettings Settings;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	TArray<FTaggedSpawnEntry> Catalog;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	TArray<FTaggedSpawnZoneData> Zones;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	TArray<FTaggedSpawnPointData> Points;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	TArray<FTaggedSpawnRequest> Requests;

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	TArray<FTaggedSpawnModifier> Modifiers;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnPlanEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGuid PointID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FName ZoneID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FName SpawnID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGameplayTag SpawnType;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FTransform Transform = FTransform::Identity;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 Cost = 0;

	/** Set only when this object was placed specifically to fulfil a request. */
	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGuid RequestID;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnZoneBudget
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 Initial = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 AfterBonuses = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 Remaining = 0;
};

/** One record per input point, in input order. No reflected data or actor references. */
struct FTaggedSpawnPointTrace
{
	FGameplayTag Outcome;
	float EffectiveChance = 0;
	FName SpawnID;
	int32 Cost = 0;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnPlan
{
	GENERATED_BODY()

	TArray<FTaggedSpawnPointTrace> Trace;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FTaggedSpawnPlanEntry> Entries;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, FTaggedSpawnZoneBudget> Budgets;

	/** Any errors invalidate the whole plan. Warnings only exclude individual points. */
	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FString> Errors;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FString> Warnings;

	bool IsValid() const { return Errors.IsEmpty(); }
};

/** Accumulated over successful plans. Divide totals by Iterations for per-round averages. */
USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnZoneStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 ActivePoints = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int64 Initial = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int64 AfterBonuses = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int64 Remaining = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int64 Placements = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FGameplayTag, int64> ByType;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, int64> CopiesByID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, int32> RoundsWithID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, int32> MinCopies;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, int32> MaxCopies;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnPointStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGuid PointID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FString Label;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FName ZoneID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGameplayTag SpawnType;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 FilledRounds = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FGameplayTag, int32> Outcomes;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnSimulation
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 FirstSeed = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 LevelBudget = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, FTaggedSpawnZoneStats> Zones;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FTaggedSpawnPointStats> Points;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FGameplayTag, int64> Outcomes;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, int32> MinCopies;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, int32> MaxCopies;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 Iterations = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int64 TotalPlacements = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int64 TotalCost = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int64 UnspentBudget = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, int64> CopiesByID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TMap<FName, int32> RoundsWithID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FString> Errors;
};
