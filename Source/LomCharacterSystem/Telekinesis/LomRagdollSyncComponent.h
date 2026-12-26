#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Components/ActorComponent.h"
#include "Telekinesis/LomRagdollPose.h"
#include "LomRagdollSyncComponent.generated.h"

class ALomRagdollTKBody;
class USkeletalMeshComponent;
struct FBodyInstance;

/** Shows local bone transforms computed by the sync component. Used on clients only. */
USTRUCT()
struct FLomRagdollAnimProxy : public FAnimInstanceProxy
{
	GENERATED_BODY()

	FLomRagdollAnimProxy() = default;
	explicit FLomRagdollAnimProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}
	virtual void PreUpdate(UAnimInstance* Instance, float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	TArray<FTransform> LocalPose;
};

UCLASS(Transient, NotBlueprintable)
class ULomRagdollAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	/** One transform per bone of the mesh, relative to the parent bone. */
	TArray<FTransform> LocalPose;

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FLomRagdollAnimProxy(this); }
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) override { delete Proxy; }
};

/**
 * Server-simulated ragdoll for any actor with a skeletal mesh and a physics asset.
 * Clients never simulate it: they play back poses, so limbs cannot drift apart. Poses are
 * only sent while the body moves. The final resting pose stays replicated for late joiners.
 */
UCLASS(ClassGroup=(Lom), meta=(BlueprintSpawnableComponent))
class LOMCHARACTERSYSTEM_API ULomRagdollSyncComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ULomRagdollSyncComponent();

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Ragdoll")
	void StartRagdoll();

	/**
	 * Stand up. Restores animation, collision and movement on every machine and ends all grips.
	 * Returns false and stays a ragdoll when a character has no room to stand here.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Ragdoll")
	bool StopRagdoll();

	UFUNCTION(BlueprintPure, Category="Ragdoll")
	bool IsRagdoll() const { return Snapshot.IsActive(); }

	UFUNCTION(BlueprintPure, Category="Ragdoll")
	bool IsResting() const { return Snapshot.IsActive() && Snapshot.bResting; }

	/** Authority only. Keeps the body awake and calms the limbs while somebody carries it. */
	void SetHeld(bool bInHeld, bool bInPulled = false);

	USkeletalMeshComponent* GetMesh() const;
	/** Weight for the carrying quorum. The exact setting, free of the rounding in a sum over the bodies. */
	float GetCarryMass() const;
	int32 GetBodyCount() const { return Bodies.Num(); }
	/** Physical body on the server, displayed bone on a client. */
	FTransform GetBodyTransform(int32 Index) const;
	/** Null on clients, where the bodies only follow the displayed bones. */
	FBodyInstance* GetSimulatedBody(int32 Index) const;
	int32 GetSentCount() const { return SentCount; }

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;

	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Network", meta=(ClampMin="5", ClampMax="60", Units="Hz"))
	float SendRate = 20.f;

	/** Used when no player is within NearDistance. */
	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Network", meta=(ClampMin="1", ClampMax="60", Units="Hz"))
	float FarSendRate = 5.f;

	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Network", meta=(ClampMin="0", Units="cm"))
	float NearDistance = 3000.f;

	/** How far in the past clients show the body. Cover at least one send interval. */
	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Network", meta=(ClampMin="0", ClampMax="0.5", Units="s"))
	float PlaybackDelay = 0.08f;

	/** Every body must stay below this speed for RestSeconds before sending stops. */
	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Rest", meta=(ClampMin="0", Units="cm/s"))
	float RestSpeed = 6.f;

	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Rest", meta=(ClampMin="0", Units="s"))
	float RestSeconds = 0.5f;

	/** A body that shakes in place for one window gets extra damping, after a second one it sleeps. */
	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Rest", meta=(ClampMin="0.2", Units="s"))
	float StuckWindow = 1.5f;

	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Rest", meta=(ClampMin="0", Units="cm"))
	float StuckTravel = 5.f;

	/** Let players grab the ragdoll with telekinesis. */
	UPROPERTY(EditDefaultsOnly, Category="Ragdoll")
	bool bCarryWithTelekinesis = true;

	/**
	 * Weight of the whole ragdoll, shared among the bodies in the proportions of the physics asset.
	 * One player lifts 40 kg. Zero keeps the mass of the physics asset. Applied when the ragdoll starts.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ragdoll", meta=(ClampMin="0", Units="kg"))
	float MassKg = 80.f;

	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Physics", meta=(ClampMin="0"))
	FVector2D FreeDamping = FVector2D(0.05, 0.5);

	/** X = linear, Y = angular. */
	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Physics", meta=(ClampMin="0"))
	FVector2D HeldDamping = FVector2D(0.5, 4.);

	UPROPERTY(EditDefaultsOnly, Category="Ragdoll|Physics", meta=(ClampMin="0"))
	FVector2D StuckDamping = FVector2D(6., 12.);

private:
	struct FBody
	{
		FName Bone;
		int32 BoneIndex = INDEX_NONE;
	};

	UFUNCTION()
	void OnRep_Snapshot();

	/** Same order on both peers: bodies of the physics asset sorted by bone index. */
	bool ResolveBodies();
	void EnterRagdoll();
	void LeaveRagdoll();
	/** Capsule location on the floor under the body. */
	bool FindStandLocation(FVector& Out) const;
	void TickServer(float DeltaTime);
	void TickClient();
	void Publish(bool bResting);
	void Wake();
	void SetDamping(const FVector2D& Damping);
	void ApplyMass();
	float CurrentSendRate() const;
	void ShowPose(const FLomRagdollPose& Pose, bool bJump);

	UPROPERTY(ReplicatedUsing=OnRep_Snapshot)
	FLomRagdollSnapshot Snapshot;

	/** Kept between ragdolls and unavailable while the owner stands. */
	UPROPERTY(Transient)
	TObjectPtr<ALomRagdollTKBody> Handle;

	TArray<FBody> Bodies;
	bool bEntered = false;
	bool bHeld = false;
	/** Pulled by too few carriers. Moves with free damping, but must not be put to sleep. */
	bool bPulled = false;
	bool bPendingJump = false;
	float QuietSeconds = 0.f;
	float SendAccumulator = 0.f;
	int32 SentCount = 0;
	FLomRagdollStuckFilter Stuck;
	FLomRagdollTimeline Timeline;

	// Restored when the ragdoll ends.
	FName SavedProfile;
	FTransform SavedRelative = FTransform::Identity;
	TWeakObjectPtr<USceneComponent> SavedParent;
	FName SavedSocket;
	TSubclassOf<UAnimInstance> SavedAnimClass;
	UPROPERTY(Transient)
	TObjectPtr<UAnimationAsset> SavedAnimation;
	EVisibilityBasedAnimTickOption SavedTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPose;
	ECollisionEnabled::Type SavedCapsuleCollision = ECollisionEnabled::QueryAndPhysics;
	bool bSavedReplicateMovement = false;
	uint8 SavedSmoothing = 0;
};
