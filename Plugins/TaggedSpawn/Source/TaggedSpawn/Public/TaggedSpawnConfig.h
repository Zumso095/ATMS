#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "TaggedSpawnTypes.h"
#include "TaggedSpawnConfig.generated.h"

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FTaggedSpawnWeights Weights;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnValuableRow : public FTaggedSpawnRow
{
	GENERATED_BODY()

	/** The project defines the inventory class hierarchy and supplies its base price. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TSoftClassPtr<UObject> ItemDefinition;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, float> SizeWeights;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTag ValueTag;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnTrapRow : public FTaggedSpawnRow
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TSoftClassPtr<AActor> ActorClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTag PlacementTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0"))
	float PlacementWeight = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ClampMin="0"))
	int32 ZoneBudgetBonus = 0;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnHideRow : public FTaggedSpawnRow
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TSoftClassPtr<AActor> ActorClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, float> SizeWeights;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnTableSource
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Spawn")
	FGameplayTag SpawnType;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Spawn")
	TObjectPtr<UDataTable> Table = nullptr;
};

/** The integration owns these references. The planner only consumes Entry. */
USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnCatalogRecord
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category="Spawn")
	FTaggedSpawnEntry Entry;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TSoftClassPtr<UObject> ItemDefinition;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TSoftClassPtr<AActor> ActorClass;
};

UCLASS(BlueprintType, Blueprintable)
class TAGGEDSPAWN_API UTaggedSpawnConfig : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Spawn")
	FTaggedSpawnSettings Settings;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Spawn")
	TArray<FTaggedSpawnTableSource> Sources;

	/** Does not load soft classes. Resolve prices of budgeted records before planning. */
	UFUNCTION(BlueprintCallable, Category="Tagged Spawn")
	bool BuildCatalog(TArray<FTaggedSpawnCatalogRecord>& OutRecords, TArray<FString>& OutErrors) const;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
