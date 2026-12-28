#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TaggedSpawnMessages.generated.h"

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnRequest
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGuid RequestID;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTag Mode;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FName SpawnID;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TSoftClassPtr<UObject> SpecificClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTagQuery RequiredTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTagQuery ZoneQuery;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	int32 Count = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	int32 Priority = 0;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnModifier
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGuid ModifierID;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTag AffectedType;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	FGameplayTagQuery ZoneQuery;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	TMap<FGameplayTag, float> TagMultipliers;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	float ChanceMultiplier = 1.f;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnGenerate
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	int32 Seed = 0;

	/** False keeps the config budget. Zero is a valid explicit override. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn")
	bool bOverrideLevelBudget = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(EditCondition="bOverrideLevelBudget", ClampMin="0"))
	int32 LevelBudget = 0;
};

/** Convenience for the server system responsible for closing the request window. */
UCLASS()
class TAGGEDSPAWN_API UTaggedSpawnMessageLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** Sends messages synchronously. Observe Completed for the actual result of generation. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Tagged Spawn",
		meta=(WorldContext="WorldContextObject", AutoCreateRefTerm="Requests,Modifiers"))
	static void BroadcastSpawnBatch(const UObject* WorldContextObject, int32 Seed,
		const TArray<FTaggedSpawnRequest>& Requests, const TArray<FTaggedSpawnModifier>& Modifiers);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Tagged Spawn",
		meta=(WorldContext="WorldContextObject", AutoCreateRefTerm="Requests,Modifiers"))
	static void BroadcastSpawnBatchWithOptions(const UObject* WorldContextObject, const FTaggedSpawnGenerate& Options,
		const TArray<FTaggedSpawnRequest>& Requests, const TArray<FTaggedSpawnModifier>& Modifiers);
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGuid PointID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FName SpawnID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGuid RequestID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FName ZoneID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGameplayTag SpawnType;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGameplayTag ValueTag;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGameplayTagContainer Tags;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGameplayTagContainer ZoneTags;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FTransform InitialTransform = FTransform::Identity;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TSoftClassPtr<UObject> SourceClass;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TObjectPtr<AActor> Actor = nullptr;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnRequestResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGuid RequestID;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGameplayTag Status;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 RequestedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 SpawnedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<TObjectPtr<AActor>> SpawnedActors;
};

USTRUCT(BlueprintType)
struct TAGGEDSPAWN_API FTaggedSpawnCompleted
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 Seed = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	int32 LevelBudget = 0;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	FGameplayTag Status;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FTaggedSpawnResult> Results;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FTaggedSpawnRequestResult> Requests;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FString> Errors;

	UPROPERTY(BlueprintReadOnly, Category="Spawn")
	TArray<FString> Warnings;
};
