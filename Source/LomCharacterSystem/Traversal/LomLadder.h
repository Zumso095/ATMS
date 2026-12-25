#pragma once

#include "CoreMinimal.h"
#include "Traversal/LomTraversalTarget.h"
#include "LomLadder.generated.h"

class UStaticMeshComponent;

/**
 * Vertical ladder. The actor stands on the floor at the wall, its X axis looks away from the wall
 * towards the climber. The platform is behind the top of the ladder, at Height.
 */
UCLASS(Blueprintable)
class LOMCHARACTERSYSTEM_API ALomLadder : public ALomTraversalTarget
{
	GENERATED_BODY()

public:
	ALomLadder();

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual ELomCustomMovement GetMovement() const override { return ELomCustomMovement::Ladder; }
	virtual bool IsInReach(const ACharacter& Character) const override;
	virtual double GetAlong(const ACharacter& Character) const override;
	virtual double GetMinGap(const ACharacter& Character) const override;
	virtual FRotator GetFacing() const override;

	FLomLadderRail GetRail(const ACharacter& Character) const;

	/** From the floor to the platform the player climbs onto. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "50", Units = "cm"))
	float Height = 400.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "1", Units = "cm/s"))
	float ClimbSpeed = 200.f;

	/** From the ladder to the centre of the climbing capsule. Must be larger than the capsule radius. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "cm"))
	float StandOffset = 50.f;

	/** How far behind the ladder the player is put on the platform. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "cm"))
	float TopExitDepth = 60.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "10", Units = "cm"))
	float Width = 60.f;

	/** The ladder can't be used, and shows no hint, while its bottom is higher than this above the player's feet. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "cm"))
	float MaxBottomHeight = 100.f;

protected:
	/** Centred on the actor and stretched to Height. Pick a mesh close to the needed height to avoid distortion. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Traversal")
	TObjectPtr<UStaticMeshComponent> LadderMesh;
};
