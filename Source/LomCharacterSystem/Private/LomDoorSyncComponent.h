#pragma once

#include "Components/ActorComponent.h"
#include "LomDoorSyncComponent.generated.h"

class UPrimitiveComponent;

/** Hinge maths, kept apart from the component so it can be tested without a world. Angles in degrees. */
namespace LomDoorSwing
{
	/** Signed turn around the hinge (local Z of the closed door). */
	float Angle(const FQuat& Closed, const FQuat& Current);
	FQuat Rotation(const FQuat& Closed, float AngleDegrees);
	/** Door turned around its hinge. HingeLocal is the hinge in the closed door's space, without scale. */
	FTransform Pose(const FTransform& Closed, const FVector& HingeLocal, float AngleDegrees);

	/**
	 * Speed for the client's own copy of a pushed door. While the player is touching it, the player leads
	 * and the correction only becomes strong for a large error. Afterwards the server's swing wins quickly.
	 */
	float CorrectedSpeed(float Speed, float Error, float ServerSpeed, float DeltaSeconds, bool bTouching);
}

/** Swing of the server's door. */
USTRUCT()
struct FLomDoorSwing
{
	GENERATED_BODY()

	/** 0.01 degree. */
	UPROPERTY()
	int16 Angle = 0;

	/** 0.1 degree per second. */
	UPROPERTY()
	int16 Speed = 0;

	/** False while a lock or a latch holds the door. */
	UPROPERTY()
	bool bFree = false;

	static FLomDoorSwing Pack(float AngleDegrees, float SpeedDegrees, bool bInFree);
	float GetAngle() const { return Angle * 0.01f; }
	float GetSpeed() const { return Speed * 0.1f; }
	bool operator==(const FLomDoorSwing& Other) const
	{
		return Angle == Other.Angle && Speed == Other.Speed && bFree == Other.bFree;
	}
};

/**
 * Network movement of a hinged physics door. The server always simulates it, whoever pushes, and the door
 * never gets a network owner. A client that walks into the door simulates its own copy at once and then
 * converges to the server's swing; everyone else interpolates.
 */
UCLASS(ClassGroup=(Gameplay), meta=(BlueprintSpawnableComponent))
class ULomDoorSyncComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ULomDoorSyncComponent();

	/** Server: a player starts or stops holding the door with telekinesis. Returns whether anyone still holds it. */
	UFUNCTION(BlueprintCallable, Category="Door", meta=(DisplayName="Set Door Holder"))
	bool SetHolder(AActor* Player, bool bHolding);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	UFUNCTION()
	void OnRep_Swing();

	UFUNCTION()
	void HandleHit(UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent,
		FVector NormalImpulse, const FHitResult& Hit);

	FTransform ClosedPose() const;
	float CurrentAngle() const;
	/** Server swing, moved forward by the time since it arrived. */
	float ServerAngle() const;
	void Predict(float DeltaTime);
	void StopPredicting();

	/** Name of the swinging physics mesh. Its pose at BeginPlay is the closed one. The hinge is the actor's physics constraint. */
	UPROPERTY(EditDefaultsOnly, Category="Door")
	FName DoorComponentName = TEXT("Door");

	/** How fast a client that does not push the door follows the server, 1/s. */
	UPROPERTY(EditDefaultsOnly, Category="Door", meta=(ClampMin="1.0"))
	float FollowRate = 20.f;

	/** Longest time after the last touch in which a client keeps its own simulation, s. */
	UPROPERTY(EditDefaultsOnly, Category="Door", meta=(ClampMin="0.0"))
	float SettleSeconds = 1.5f;

	UPROPERTY(ReplicatedUsing=OnRep_Swing)
	FLomDoorSwing Swing;

	UPROPERTY(Transient)
	TObjectPtr<UPrimitiveComponent> Door;

	TSet<TWeakObjectPtr<AActor>> Holders;
	FTransform ClosedRelative = FTransform::Identity;
	FVector HingeLocal = FVector::ZeroVector;
	double SwingTime = 0.;
	double LastTouch = 0.;
	float ShownAngle = 0.f;
	bool bShown = false;
	bool bPredicting = false;
};
