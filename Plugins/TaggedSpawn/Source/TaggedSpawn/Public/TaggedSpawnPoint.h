#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TaggedSpawnTypes.h"
#include "TaggedSpawnPoint.generated.h"

class ATaggedSpawnZone;

UCLASS(Blueprintable)
class TAGGEDSPAWN_API ATaggedSpawnPoint : public AActor
{
	GENERATED_BODY()

public:
	ATaggedSpawnPoint();

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="Spawn")
	FGuid PointID;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ShowOnlyInnerProperties))
	FTaggedSpawnPointSettings Settings;

	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="Spawn")
	TObjectPtr<ATaggedSpawnZone> ZoneOverride;

	/** Returns false for disabled points, missing zones and ambiguous assignments. */
	UFUNCTION(BlueprintCallable, Category="Tagged Spawn")
	bool GetSpawnPointData(const TArray<ATaggedSpawnZone*>& Zones, FTaggedSpawnPointData& OutPoint) const;

	virtual void PostActorCreated() override;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	virtual void PostEditImport() override;
#endif
};
