#pragma once

#include "CoreMinimal.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "LomRagdollTKBody.generated.h"

class ULomRagdollSyncComponent;

/**
 * Lets the existing telekinesis input hold one bone of a replicated ragdoll.
 * The inherited cube is inert. The server pulls the held part and carries most of the
 * weight in every body, so the ragdoll hangs from the grip without stretching its joints.
 */
UCLASS()
class LOMCHARACTERSYSTEM_API ALomRagdollTKBody : public ALomTelekinesisBody
{
	GENERATED_BODY()

public:
	ALomRagdollTKBody();
	/** Authority only. The target needs an active ULomRagdollSyncComponent, which calls this. */
	static ALomRagdollTKBody* SpawnFor(AActor* Target);

	ULomRagdollSyncComponent* GetRagdoll() const;

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;
	virtual bool MatchesHit(const FHitResult& Hit) const override;
	virtual const AActor* GetHeldActor() const override { return Target; }
	virtual bool IsWorldPickup() const override { return true; }
	virtual AActor* GetExternalPickup() const override { return Target; }
	virtual const UPrimitiveComponent* GetTargetComponent() const override;
	/** The other carriers hold the limbs in place, so one player cannot turn the body. */
	virtual bool CanRotate() const override { return false; }
	virtual FVector ToGripSpace(const FVector& World) const override { return World; }
	virtual bool IsAvailableForGrip() const override;
	virtual bool TryGrip(APawn* Pawn, uint32 GripId, const FVector& WorldAnchor, const FVector& Goal) override;
	virtual bool UpdateGrip(APawn* Pawn, uint32 GripId, const FVector& Goal, FVector2D RotationDelta) override;
	virtual void ReleaseGrip(APawn* Pawn, uint32 GripId) override;
	virtual bool HasGrip(const APawn* Pawn, uint32 GripId) const override;
	virtual bool RequestThrow(APawn* Pawn, uint32 GripId, const FVector& Direction,
		double AbilityImpulse, FSimpleDelegate OnThrown) override;
	virtual FVector GetGripLocation(int32 Index) const override;
	virtual FVector GetVisualGripLocation(int32 Index) const override { return GetGripLocation(Index); }
	virtual FTransform GetVisualTransform() const override;

protected:
	virtual void ApplyTrial() override;
	virtual void OnRep_Grips() override { RefreshGripEffects(); }
	virtual void SetGripGlow(bool bGlow) override;
	virtual void RefreshVisualMesh() override {}

	/** Weight for the carrying quorum, 40 kg per player. Zero uses the mass of the ragdoll. */
	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="0", Units="kg"))
	float LiftMassKg = 0.f;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="0"))
	float Stiffness = 80.f;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="0"))
	float Damping = 15.f;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="0"))
	float MaxAcceleration = 2500.f;

	/** Share of the weight carried in every body. The rest hangs from the held bone. */
	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="0", ClampMax="1"))
	float WeightSupport = 0.6f;

	/** Speed of a throw without an ability, and the limit for a charged one. */
	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="0", Units="cm/s"))
	float ThrowSpeed = 600.f;

	/** Drop the ragdoll if the held bone stays this far behind the aim, for example behind a wall. */
	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="0", Units="cm"))
	float BreakDistance = 150.f;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="0", Units="s"))
	float BreakSeconds = 1.f;

private:
	struct FBoneGrip
	{
		TWeakObjectPtr<APawn> Pawn;
		uint32 Id = 0;
		int32 Body = INDEX_NONE;
		FVector Anchor = FVector::ZeroVector;
		FVector Goal = FVector::ZeroVector;
		double LastUpdate = 0.;
		float FarSeconds = 0.f;
		FVector ThrowDirection = FVector::ZeroVector;
		double AbilityImpulse = 0.;
		FSimpleDelegate OnThrown;
	};

	int32 FindBoneGrip(const APawn* Pawn, uint32 GripId) const;
	FVector AnchorLocation(const FBoneGrip& Grip) const;
	FVector LimitGoal(const FVector& Anchor, const FVector& Goal) const;
	void PublishBoneGrips();
	/** Limited pull while there are too few carriers to lift the body. */
	void ApplyBoneStrain(float DeltaSeconds);
	void ClearBoneVotes();
	bool ResolveBoneThrow();

	UPROPERTY(Replicated)
	TObjectPtr<AActor> Target;

	/** Index of the held body for every entry in LocalAnchors. */
	UPROPERTY(Replicated)
	TArray<uint8> GripBodies;

	TArray<FBoneGrip> BoneGrips;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PreviousOverlay;
	bool bGlowing = false;
};
