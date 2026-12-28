#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TaggedSpawnTypes.h"
#include "TaggedSpawnZone.generated.h"

class UBoxComponent;

/** Every box component on this actor contributes to the same logical zone. */
UCLASS(Blueprintable)
class TAGGEDSPAWN_API ATaggedSpawnZone : public AActor
{
	GENERATED_BODY()

public:
	ATaggedSpawnZone();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Spawn")
	TObjectPtr<UBoxComponent> BoundsBox;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Spawn", meta=(ShowOnlyInnerProperties))
	FTaggedSpawnZoneData Zone;

	UFUNCTION(BlueprintPure, Category="Tagged Spawn")
	bool ContainsLocation(FVector Location) const;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
