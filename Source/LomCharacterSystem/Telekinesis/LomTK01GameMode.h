#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "LomTK01GameMode.generated.h"

class ALomRagdollTestNPC;
class ALomTelekinesisBody;
class UStaticMeshComponent;

/** Place once at the origin of L_TK01. The room is part of the map on every peer. */
UCLASS()
class LOMCHARACTERSYSTEM_API ALomTK01Arena : public AActor
{
	GENERATED_BODY()

public:
	ALomTK01Arena();

protected:
	virtual void BeginPlay() override;

private:
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Floor;
};

/** Server-only controls for the isolated replication comparison. */
UCLASS()
class LOMCHARACTERSYSTEM_API ALomTK01GameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ALomTK01GameMode();
	void ResetTrial(bool bPredictive);
	/** Replaces the previous test ragdoll. It is optional, and ResetTrial removes it. */
	ALomRagdollTestNPC* SpawnRagdoll(const FVector& Location = FVector(20, -250, 110), UClass* Class = nullptr);

protected:
	virtual void BeginPlay() override;

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<ALomTelekinesisBody>> TrialBodies;

	UPROPERTY(Transient)
	TObjectPtr<ALomRagdollTestNPC> TrialRagdoll;
};
