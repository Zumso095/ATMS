#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LomAIHabitat.generated.h"

class UBoxComponent;
class USplineComponent;
class AAIController;

/** Per-walker progress, never shared by users of the same spline. */
struct LOMCHARACTERSYSTEM_API FLomPatrolProgress
{
	TWeakObjectPtr<USplineComponent> Path;
	float Distance = 0.f;
	bool bForward = true;
};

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

	/** Radius for random patrol and checking whether the area is clear. Zero keeps the NPC default. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Patrol", meta=(ClampMin="0", Units="cm"))
	float PatrolRadius = 0.f;

	/** Pick a placed BP_J_Patrool_Spline or another actor with a spline component. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Patrol")
	TObjectPtr<AActor> PatrolSpline;

	/** Maximum distance along the curve between successive navigation goals. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Patrol", meta=(Units="cm", ClampMin="100"))
	float PatrolStep = 250.f;

	bool NextPatrolPoint(const FVector& Feet, FLomPatrolProgress& Progress, FVector& Goal) const;

	/** Fallback loop in local space when no usable spline is assigned. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Patrol", meta=(MakeEditWidget="true"))
	TArray<FVector> PatrolRoute;

	/** Local search locations near cover. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Patrol", meta=(MakeEditWidget="true"))
	TArray<FVector> HidingPlaces;

	/** Outside thresholds of houses, in habitat space. Used only for waiting at an entrance. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Patrol", meta=(MakeEditWidget="true"))
	TArray<FVector> Entrances;

	/** Local positions near exits and escape routes. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Patrol", meta=(MakeEditWidget="true"))
	TArray<FVector> InterceptPoints;

	FVector ToWorldPoint(const FVector& LocalPoint) const;
	float ResolvePatrolRadius(float DefaultRadius) const;

	bool Contains(const FVector& Point) const;
	FVector Sample(int32 Attempt, int32 FirstAnchor) const;
};

/** Per-pawn home data, independent of which AI controller possesses the pawn. */
struct LOMCHARACTERSYSTEM_API FLomAIHabitatData
{
	static const FLomAIHabitatData* Find(const APawn* Pawn);

	TWeakObjectPtr<ALomAIHabitat> Zone;
	FName GroupId = NAME_None;
	bool bConfigured = false;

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
