#pragma once

#include "CoreMinimal.h"
#include "Traversal/LomTraversalTarget.h"
#include "LomZipline.generated.h"

class UStaticMeshComponent;

/** Rope from the upper point A (the actor) to the lower point B (EndPoint). Riders only go down. */
UCLASS(Blueprintable)
class LOMCHARACTERSYSTEM_API ALomZipline : public ALomTraversalTarget
{
	GENERATED_BODY()

public:
	ALomZipline();

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual ELomCustomMovement GetMovement() const override { return ELomCustomMovement::Zipline; }
	virtual bool IsUsable() const override;
	virtual bool IsInReach(const ACharacter& Character) const override;
	virtual double GetAlong(const ACharacter& Character) const override;
	virtual double GetMinGap(const ACharacter& Character) const override;
	virtual FRotator GetFacing() const override;

	FLomZiplineRail GetRail() const;

	/** The character is in the air and the rope itself is within its reach. The larger Reach around A does not count here. */
	bool CanCatch(const ACharacter& Character) const;

	/** Lower point B, relative to the actor. Must be below the actor. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (MakeEditWidget = true))
	FVector EndPoint = FVector(1000., 0., -300.);

	/** From the rope down to the centre of the hanging capsule. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "cm"))
	float HangOffset = 110.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "1", Units = "cm/s"))
	float StartSpeed = 300.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "1", Units = "cm/s"))
	float MaxSpeed = 1200.f;

	/**
	 * In the air a player may also catch the rope on the way: how far it may be to the side of the body
	 * or above the raised hands. The rope must be above the middle of the body. 0 = only at A.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "cm"))
	float RopeReach = 60.f;

	/** cm/s added every second. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0"))
	float Acceleration = 400.f;

	/** Part of the velocity kept when the rider lets go or is knocked off. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", ClampMax = "1"))
	float ReleaseVelocityScale = 0.6f;

	/** Part of the velocity kept at the lower point. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", ClampMax = "1"))
	float EndVelocityScale = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0.1", Units = "cm"))
	float RopeThickness = 4.f;

protected:
	/** Stretched from A to B. Expects a mesh along Z with a centred pivot, like the engine cylinder. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Traversal")
	TObjectPtr<UStaticMeshComponent> RopeMesh;
};
