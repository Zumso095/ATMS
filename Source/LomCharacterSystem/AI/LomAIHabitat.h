#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LomAIHabitat.generated.h"

class UBoxComponent;
class AAIController;

/** A shared, oriented designer volume. It never contributes collision or carves the navmesh. */
UCLASS(Blueprintable, meta=(DisplayName="AI Habitat"))
class LOMCHARACTERSYSTEM_API ALomAIHabitat : public AActor
{
	GENERATED_BODY()
public:
	ALomAIHabitat();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Habitat")
	TObjectPtr<UBoxComponent> Bounds;

	/** Optional local-space anchors. Invalid and unreachable anchors are skipped. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Habitat", meta=(MakeEditWidget="true"))
	TArray<FVector> IdlePoints;

	bool Contains(const FVector& Point) const;
	FVector Sample(int32 Attempt, int32 FirstAnchor) const;
};

/** Per-pawn home data, independent of which AI controller possesses the pawn. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomAIHabitatComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UPROPERTY(Transient)
	TWeakObjectPtr<ALomAIHabitat> Zone;

	FVector SpawnPoint = FVector::ZeroVector;
	float SpawnRadius = 650.f;
	float WalkSpeed = 0.f;
	bool bTrace = false;

	bool Contains(const FVector& Point) const;
	bool FindGoal(AAIController& AI, bool bWandering, FVector& OutGoal, bool bPreferAnchors = true) const;
};

UCLASS()
class LOMCHARACTERSYSTEM_API ULomAIHabitatLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Habitat")
	static void ConfigureHabitat(APawn* Pawn, ALomAIHabitat* Habitat, float HomeRadius, float WalkSpeed, bool bDebug);

	UFUNCTION(BlueprintPure, Category="AI|Habitat")
	static bool IsInHabitat(const APawn* Pawn);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Habitat")
	static bool FindHabitatWanderPoint(AAIController* Controller, FVector& Point);
};
