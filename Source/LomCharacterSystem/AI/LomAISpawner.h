#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LomAISpawner.generated.h"

class ALomAIHabitat;
class USphereComponent;

UENUM(BlueprintType)
enum class ELomAISpawnMode : uint8
{
	Habitat,
	Radius,
	Points,
	Exact
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FLomSpawnedNPCEvent, APawn*, NPC);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FLomPopulationDepletedEvent);

/** One server-owned population. Spawn points are ground positions in spawner-local space. */
UCLASS(Blueprintable, meta=(DisplayName="AI Spawner"))
class LOMCHARACTERSYSTEM_API ALomAISpawner : public AActor
{
	GENERATED_BODY()
public:
	ALomAISpawner();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Population")
	TSubclassOf<APawn> NPCClass;

	/** Spawners with the same ID share a group. None keeps the NPC's default group. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Population", meta=(DisplayName="Group ID"))
	FName GroupId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Population", meta=(ClampMin="0", ClampMax="512"))
	int32 MinCount = 1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Population", meta=(ClampMin="0", ClampMax="512"))
	int32 MaxCount = 1;

	/** Zero selects a fresh seed at runtime. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Population")
	int32 RandomSeed = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Placement")
	ELomAISpawnMode SpawnMode = ELomAISpawnMode::Radius;

	/** Required in Habitat mode. Also supplies the home for NPCs placed in other modes. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Placement")
	TObjectPtr<ALomAIHabitat> Habitat;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Placement", meta=(ClampMin="0", Units="cm", EditCondition="SpawnMode == ELomAISpawnMode::Radius"))
	float SpawnRadius = 500.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Placement", meta=(ClampMin="0", Units="cm"))
	float MinDistance = 100.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Placement", meta=(MakeEditWidget="true", EditCondition="SpawnMode == ELomAISpawnMode::Points"))
	TArray<FVector> SpawnPoints;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Placement", meta=(ClampMin="1", ClampMax="64"))
	int32 MaxPlacementAttempts = 12;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Activation")
	bool bSpawnOnBeginPlay = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Activation", meta=(ClampMin="0", Units="s"))
	float SpawnInterval = 0.1f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Respawn")
	bool bRespawnEnabled = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Respawn", meta=(ClampMin="0", Units="s", EditCondition="bRespawnEnabled"))
	float DelayMin = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Respawn", meta=(ClampMin="0", Units="s", EditCondition="bRespawnEnabled"))
	float DelayMax = 10.f;

	/** Lifetime limit for successful automatic replacements. Zero means unlimited. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Respawn", meta=(ClampMin="0", EditCondition="bRespawnEnabled"))
	int32 MaxRespawns = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Debug")
	bool bDrawSpawnArea = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Debug")
	bool bEnableLogging = false;

	UPROPERTY(BlueprintAssignable, Category="AI|Population")
	FLomSpawnedNPCEvent OnNPCSpawned;

	UPROPERTY(BlueprintAssignable, Category="AI|Population")
	FLomSpawnedNPCEvent OnNPCDestroyed;

	/** Fired when the last live NPC is destroyed, even if a respawn is pending. */
	UPROPERTY(BlueprintAssignable, Category="AI|Population")
	FLomPopulationDepletedEvent OnPopulationDepleted;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Population")
	void ActivateSpawner();

	/** Stop queued spawns without removing existing pawns. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Population")
	void DeactivateSpawner();

	/** Fill the selected population, including any already scheduled replacements. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Population")
	void SpawnPopulation();

	/** Spawn immediately if there is room below MaxCount, including reservations. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Population")
	APawn* SpawnSingle();

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Population")
	void DespawnAll();

	UFUNCTION(BlueprintPure, Category="AI|Population")
	int32 GetAliveCount() const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnConstruction(const FTransform& Transform) override;

private:
	friend class FLomAISpawnerTest;
	friend class FLomAISpawnerPlacementTest;

	struct FPendingSpawn
	{
		double Due;
		bool bRespawn;
		int32 Retries = 0;
	};

	UPROPERTY(Transient)
	TArray<TObjectPtr<APawn>> Population;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<USphereComponent> RadiusPreview;
#endif

	TArray<FPendingSpawn> Pending;
	FTimerHandle SpawnTimer;
	FRandomStream Random;
	double NextSpawnTime = 0.;
	int32 TargetCount = -1;
	int32 RespawnCount = 0;
	bool bActive = false;
	bool bSpawning = false;
	bool bClearing = false;
	bool bEndingPlay = false;

	bool CanRun() const;
	bool Prepare();
	int32 Capacity() const;
	bool GetCandidate(int32 Attempt, int32 FirstPoint, FVector& Out) const;
	bool IsSpaced(const FVector& Point) const;
	static float GetSpawnHalfHeight(const APawn& Defaults);
	APawn* BeginSpawnAt(const FTransform& Transform);
	FString LastSpawnFailure;
	APawn* TrySpawn(bool bReplacement);
	void Schedule();
	void ProcessNext();
	void Track(APawn* Pawn);

	UFUNCTION()
	void HandleDestroyed(AActor* Actor);
};
