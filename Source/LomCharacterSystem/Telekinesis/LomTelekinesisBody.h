#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Telekinesis/LomTKCarryRules.h"
#include "Telekinesis/LomTKMotionProbe.h"
#include "LomTelekinesisBody.generated.h"

class ULomTKBeamComponent;
class UStaticMeshComponent;

/** Physical state supplied by the game adapter. Only the server chooses profiles. */
USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomTKPhysicsProfile
{
	GENERATED_BODY()

	UPROPERTY()
	float MassKg = 0.f;

	UPROPERTY()
	float LinearDamping = 0.f;

	UPROPERTY()
	float AngularDamping = 0.f;

	bool IsValid() const;
};

/** One instance per displayed rigid body. Works on transforms alone, independently of grips and actors. */
struct LOMCHARACTERSYSTEM_API FLomMotionSmoother
{
	void Reset();

	/** Offset from physics if the previous grip point were kept fixed, then advanced by the visual spring.
	 *  The pull back to physics grows smoothly with the lead, so the display never rides on a hard limit. */
	static FVector LeadGripOffset(const FVector& FixedOffset, const FVector& Error, double LeadCm,
		double DeltaSeconds, bool bSettling, FVector& InOutVelocity);

	/** Velocity is measured at the transform origin in cm/s, angular velocity in world radians/s. */
	FTransform Step(const FTransform& Previous, const FTransform& Target, const FVector& Velocity,
		const FVector& Omega, double RadiusCm, double MaxOffsetCm, double TauMs, double Weight,
		float DeltaSeconds, bool bFilterVelocity, bool bTK06Reference = false);
	bool WasLimited() const { return bLimited; }

private:
	bool bLimited = false;
	FVector VisualVelocity = FVector::ZeroVector;
	FVector VisualAngularVelocity = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FLomTelekinesisTrial
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Telekinesis")
	FVector DimensionsCm = FVector(30, 300, 30);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Telekinesis", meta = (ClampMin = "1"))
	float MassKg = 80.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Telekinesis")
	bool bPredictive = false;

	UPROPERTY()
	bool bExternalPickup = false;

	UPROPERTY()
	bool bWorldPickup = false;

	UPROPERTY()
	FLomTKPhysicsProfile Rest;

	UPROPERTY()
	FLomTKPhysicsProfile Held;
};

/** A server-simulated rigid body shared by all active grips. */
UCLASS()
class LOMCHARACTERSYSTEM_API ALomTelekinesisBody : public AActor
{
	GENERATED_BODY()

public:
	ALomTelekinesisBody();
	virtual void PostInitializeComponents() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Call between SpawnActorDeferred and FinishSpawning. */
	void ConfigureTrial(bool bHeavy, bool bPredictive);
	/** Only the test fixture owns its pickup. A world pickup outlives the binding. */
	bool BindExternalPickup(AActor* Pickup, const FLomTKPhysicsProfile& Rest,
		const FLomTKPhysicsProfile& Held, bool bWorldPickup = false);
	virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;
	virtual bool CanAssistPastHit(const AActor* Actor) const { return true; }
	bool IsExternalPickup() const { return Trial.bExternalPickup; }
	/** Shared by the server force model and the input path, including the Jelly pilot. */
	bool UsesTK10() const;
	bool UsesTK11() const;
	uint32 GetGripRevision() const { return GripRevision; }
	// Owner RPCs and the body actor travel on different channels. Only use server-confirmed data.
	void ConfirmLocalGrip(APawn* Pawn, uint32 Id, uint32 Revision, int32 Count, const FVector& LocalAnchor);
	void ClearLocalResponse(const APawn* Pawn, uint32 Id);
	void ReceiveGripCount(uint32 Revision, int32 Count);
	void UpdateLocalResponse(const APawn* Pawn, uint32 Id, const FVector& Aim, float DeltaSeconds);
	/** Playable targets, as opposed to arena fixtures. Overridden together with GetExternalPickup. */
	virtual bool IsWorldPickup() const { return Trial.bWorldPickup; }
	virtual AActor* GetExternalPickup() const { return ExternalPickup.Get(); }
	/** Physical component for aim assistance and the hold distance. */
	virtual const UPrimitiveComponent* GetTargetComponent() const;
	/** Whether Alt + Look turns the target instead of the camera. */
	virtual bool CanRotate() const { return true; }
	virtual bool IsAvailableForGrip() const;
	static ALomTelekinesisBody* ResolveHit(const FHitResult& Hit);
	/** Whether this body owns the component that a trace has hit. */
	virtual bool MatchesHit(const FHitResult& Hit) const;
	/** Separate actor that is moved by this body, or null. Aim traces ignore it. */
	virtual const AActor* GetHeldActor() const;
	/** Contact in the space of the replicated anchors, for the local response of the holder. */
	virtual FVector ToGripSpace(const FVector& World) const;
	/** Recompute the server quorum after replacing the physical mesh or changing its mass. */
	void RefreshCarryRequirements();
#if WITH_DEV_AUTOMATION_TESTS
	void SetTrialSmoothing(bool bEnabled) { bSmoothTrialTargets = bEnabled; }
#endif

	virtual bool TryGrip(APawn* Pawn, uint32 GripId, const FVector& WorldAnchor, const FVector& Target);
	/** Accepted world-space increments in degrees (X = roll, Y = pitch). */
	virtual bool UpdateGrip(APawn* Pawn, uint32 GripId, const FVector& Target, FVector2D RotationDelta = FVector2D::ZeroVector);
	virtual void ReleaseGrip(APawn* Pawn, uint32 GripId);
	virtual bool HasGrip(const APawn* Pawn, uint32 GripId) const;
	bool HasThrowSupport() const { return GetGripCount() >= ThrowRequirement(); }
	/** Optional server-side impulse and completion for an ability-driven throw. */
	virtual bool RequestThrow(APawn* Pawn, uint32 GripId, const FVector& Direction,
		double AbilityImpulse = 0., FSimpleDelegate OnThrown = {});
	int32 GetThrowCount() const { return ThrowCount; }
	int32 GetPendingThrowCount() const { return PendingThrowCount; }

	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	int32 GetGripCount() const { return LocalAnchors.Num(); }

	/** Players in the order of the grip locations. An entry is null while its pawn is unknown here. */
	const TArray<TObjectPtr<APawn>>& GetHolders() const { return Holders; }
	/** Whether the current grips can carry the body, rather than only strain at it. */
	bool HasLiftSupport() const { return PresentationCount() >= LiftRequirement(); }
	/** Lifted, but heavier than its holders can carry with ease. */
	bool IsOverloaded() const
	{
		return WeightFeel > 0.f && Trial.Held.MassKg > LomTKCarryRules::ComfortKgPerPlayer * FMath::Max(1, PresentationCount());
	}
	const ULomTKBeamComponent* GetBeams() const { return Beams; }
	/** Whether the item hangs from the points where it is held. A manual turn ends that until everyone lets go. */
	bool HangsFromGrips() const { return bPointPull && !bKeepsTurn; }
	/** Server rule for every player and item, see Lom.TK.PointPull. */
	static void SetPointPull(bool bEnabled);

	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	int32 GetMinGrabbers() const { return MinGrabbers; }

	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	bool IsPredictive() const
	{
		return Trial.bExternalPickup && IsValid(ExternalPickup)
			? ExternalPickup->GetPhysicsReplicationMode() == EPhysicsReplicationMode::PredictiveInterpolation
			: Trial.bPredictive;
	}

	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	virtual FVector GetGripLocation(int32 Index) const;

	/** Grips that carried the body in the last step. Zero while there are too few carriers. */
	int32 GetLastForceCount() const { return LastForceCount; }
	/** Grips that only strained at a body too heavy for them in the last step. */
	int32 GetLastStrainCount() const { return LastStrainCount; }
	UStaticMeshComponent* GetMesh() const { return Mesh; }

	// Local presentation only. Traces, reach checks and forces always use the physical mesh.
	void SetVisualSmoothingEnabled(bool bEnabled);
	bool IsVisualSmoothingEnabled() const;
	bool IsShowingVisualMesh() const;
	virtual FTransform GetVisualTransform() const;
	virtual FVector GetVisualGripLocation(int32 Index) const;
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
	FTransform GetTK06ReferenceTransform() const { return ReferencePose; }
#endif

protected:
	/** Set by the adapter on both peers before binding. A heavy rolling body
	 *  can still be dragged by one player. Its throw always requires two votes. */
	bool bCanRoll = false;

	/** Called on both peers. Return null while the external mesh is still streaming. */
	virtual UStaticMeshComponent* PrepareExternalMesh(AActor* Actor);
	virtual void OnHeldPhysicsChanged(bool bHeld) {}
	virtual void ReleaseExternalMesh() {}

	// Overridden by bodies that do not simulate the inherited static mesh.
	UFUNCTION()
	virtual void ApplyTrial();

	UFUNCTION()
	virtual void OnRep_Grips();

	virtual void RefreshVisualMesh();

	/** Glow and beams follow the grips themselves, not whether they are enough to lift the body. */
	void RefreshGripEffects();
	virtual void SetGripGlow(bool bGlow) {}

	/** Nobody can lift the body they are standing on. */
	static bool IsStandingOn(const APawn* Pawn, const AActor* Actor);
	int32 LastStrainCount = 0;

	// Unlike the trial configuration, this can change while the same grips are active.
	UPROPERTY(ReplicatedUsing = OnRep_Grips)
	int32 MinGrabbers = 2;

	// Only the anchors are needed to draw current grips on clients, including late joiners.
	UPROPERTY(ReplicatedUsing = OnRep_Grips)
	TArray<FVector> LocalAnchors;

	// Parallel to LocalAnchors. Only used to draw the beams.
	UPROPERTY(ReplicatedUsing = OnRep_Holders)
	TArray<TObjectPtr<APawn>> Holders;

	UFUNCTION()
	void OnRep_Holders() { RefreshGripEffects(); }

	UPROPERTY(EditDefaultsOnly, Category = "Telekinesis", meta = (ClampMin = "0.01", Units = "s"))
	float ThrowWindowSeconds = 0.2f;

	UPROPERTY(Replicated)
	int32 PendingThrowCount = 0;

	int32 ThrowCount = 0;
	double ThrowDeadline = 0.;

private:
	/** Limited pull at every grip while there are too few carriers to lift the body. */
	void ApplyStrain(const FTransform& Pose, float DeltaSeconds);
	int32 LiftRequirement() const;
	int32 ThrowRequirement() const { return bCanRoll ? 2 : MinGrabbers; }
	float GripForceLimit(float MassKg, int32 Count) const;

	UPROPERTY(VisibleAnywhere, Category = "Telekinesis")
	TObjectPtr<UStaticMeshComponent> Mesh;

	UPROPERTY(Transient)
	TObjectPtr<ULomTKBeamComponent> Beams;

	// The pilot delegates physics to one real pickup. Its own default root stays inert.
	UPROPERTY(ReplicatedUsing=ApplyTrial)
	TObjectPtr<AActor> ExternalPickup;

	UFUNCTION()
	void OnPickupEndPlay(AActor* Actor, EEndPlayReason::Type Reason);

	void DisableTrialRoot();
	void ResetClientPickup();
	double BindDeadline = 0.;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> VisualMesh;

	bool bVisualSmoothingEnabled = true;
	bool bShowingVisualMesh = false;
	bool bWasMeshVisible = false;
	FLomMotionSmoother Smoother;
	// Last displayed offset from physics. Blended out after a release instead of snapping.
	FVector DisplayOffset = FVector::ZeroVector;
	FQuat DisplayTurn = FQuat::Identity;
	float ReleaseSeconds = 0.f;
	bool CanBlendRelease() const;
	FTransform ClearDisplay(const FTransform& Target, const FTransform& Display, const FVector& Extent,
		const FVector& CenterOffset, FVector* InOutVelocity, bool& bOutObstructed) const;
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
	// Benchmark only. No second component, collision body or network stream.
	FLomMotionSmoother ReferenceSmoother;
	FTransform ReferencePose = FTransform::Identity;
	int32 LimitedFrames = 0;
	int32 ObstructedFrames = 0;
	int32 ReferenceLimitedFrames = 0;
	bool bCompareMotion = false;
#endif

	UPROPERTY(EditDefaultsOnly, ReplicatedUsing = ApplyTrial, Category = "Telekinesis")
	FLomTelekinesisTrial Trial;

	float CarryMassKg = 0.f;
	bool bHeldPhysics = false;
	// Only set when this replica temporarily suspended gravity for a fully supported pickup.
	TWeakObjectPtr<UStaticMeshComponent> SupportedReplica;
	void SyncClientSupport(bool bHeld);
	void SetHeldPhysics(bool bHeld, bool bForce = false);
	float GetResponseScale() const;

	UPROPERTY(ReplicatedUsing = OnRep_Grips)
	uint32 GripRevision = 0;

	uint32 ConfirmedRevision = 0;
	int32 ConfirmedCount = 0;
	int32 PresentationCount() const;
	void RefreshGripPresentation();

	struct FLocalResponse
	{
		TWeakObjectPtr<APawn> Pawn;
		uint32 Id = 0;
		FVector Anchor = FVector::ZeroVector;
		FVector Aim = FVector::ZeroVector;
		FVector Goal = FVector::ZeroVector;
		FVector DisplayVelocity = FVector::ZeroVector;
		float QuietSeconds = 0.f;
		float Weight = 0.f;
		bool bActive = false;
	};
	FLocalResponse LocalResponse;
	void StopLocalPrediction();

	// The movement stream already includes orientation. Only the local spring
	// needs to know when it can predict again and where to pull after a turn.
	UPROPERTY(Replicated)
	bool bTurning = false;

	UPROPERTY(Replicated)
	FVector SoloTargetOffset = FVector::ZeroVector;

	// Chosen by the server for a whole hold, so prediction always uses the same spring.
	UPROPERTY(Replicated)
	bool bSoftSpring = false;

	/** Zero for carts, test bodies and the old response. Same rule as bSoftSpring. */
	UPROPERTY(Replicated)
	float WeightFeel = 0.f;

	/** The weight hangs from the grips instead of the centre of mass. A rule of the whole game set by the
	 *  server, which also applies to items already held. Never for carts, test bodies and ragdolls. */
	UPROPERTY(ReplicatedUsing = OnRep_PointPull)
	bool bPointPull = false;

	/** A player has turned the item during this hold. Instead of sagging again it keeps that orientation. */
	UPROPERTY(ReplicatedUsing = OnRep_PointPull)
	bool bKeepsTurn = false;

	UFUNCTION()
	void OnRep_PointPull();
	void RefreshPointPull();
	float HeldAngularDamping() const;
	LomTKCarryRules::FHangingGrip HangAt(const FVector& Anchor, float DeltaSeconds) const;
	void SwingReplica(float DeltaSeconds);

	FQuat HoldRotation = FQuat::Identity;
	void KeepOrientation(const FQuat& Current, float DeltaSeconds, float Scale);
	/** A single holder's item is carried by its centre of mass, so pulling never spins it: always with the
	 *  soft spring, and after a manual turn when items otherwise hang from the grip. */
	bool PullsThroughCenter(int32 HolderCount) const
	{
		return (bPointPull ? bKeepsTurn : bSoftSpring) && !bCanRoll && HolderCount == 1;
	}

	FQuat TurnGoal = FQuat::Identity;
	double LastTurnTime = 0.;
	void UpdateTurn(const FTransform& Pose, double Now, float DeltaSeconds, float Scale);
	void ResetTurn();
#if WITH_DEV_AUTOMATION_TESTS
	friend class FLomTelekinesisRotationTest;
#endif

#if UE_BUILD_DEVELOPMENT
	void TraceMotion(const FVector& Anchor, const FVector& Aim, const FVector& Goal, uint32 Id, float DeltaSeconds);
	FVector LastNetPosition = FVector::ZeroVector;
	FVector LastNetVelocity = FVector::ZeroVector;
	int32 LastNetFrame = 0;
	double LastNetChange = 0.;
#if !WITH_EDITOR
	TUniquePtr<LomTKMotion::FProbe> ManualProbe;
	double ManualStart = 0.;
#endif
#endif

	UPROPERTY(EditDefaultsOnly, Category = "Telekinesis", meta = (ClampMin = "0"))
	float StiffnessPerKg = 100.f;

	UPROPERTY(EditDefaultsOnly, Category = "Telekinesis", meta = (ClampMin = "0"))
	float DampingPerKg = 16.f;

	UPROPERTY(EditDefaultsOnly, Category = "Telekinesis", meta = (ClampMin = "0"))
	float MaxForcePerGrip = 210000.f;

	UPROPERTY(EditDefaultsOnly, Category = "Telekinesis", meta = (ClampMin = "1"))
	float TargetSpeedCmPerSec = 600.f;

	// An opt-in comparison on a fresh TK01 beam. Never changes replication or client simulation.
	bool bSmoothTrialTargets = false;

	struct FGrip
	{
		TWeakObjectPtr<APawn> Pawn;
		uint32 Id;
		FVector LocalAnchor;
		FVector Target;
		FVector SmoothedTarget;
		double LastUpdate;
		FVector ThrowDirection = FVector::ZeroVector;
		double AbilityImpulse = 0.;
		FSimpleDelegate OnThrown = {};
		FVector2D PendingTurn = FVector2D::ZeroVector;
		double LastTurn = -1.;
		FVector TurnArm = FVector::ZeroVector;
		FVector TargetOffset = FVector::ZeroVector;

		void ClearVote()
		{
			ThrowDirection = FVector::ZeroVector;
			AbilityImpulse = 0.;
			OnThrown.Unbind();
		}
	};

	TArray<FGrip> Grips;
	int32 LastForceCount = 0;

	void HideVisualMesh();
	void SyncPickupAppearance();
	void UpdateVisualTransform(float DeltaSeconds);

	int32 FindGrip(const APawn* Pawn, uint32 GripId) const;
	void PublishGrips();
	void ClearThrowVotes();
	bool ResolveThrow(double Now);
};
