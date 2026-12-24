#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Telekinesis/LomTKMotionProbe.h"
#include "LomTelekinesisBody.generated.h"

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

	/** Offset from physics if the previous grip point were kept fixed, then advanced by the visual spring. */
	static FVector BoundGripOffset(const FVector& FixedOffset, const FVector& Error, double BudgetCm,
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
	bool IsWorldPickup() const { return Trial.bWorldPickup; }
	AActor* GetExternalPickup() const { return ExternalPickup.Get(); }
	virtual bool IsAvailableForGrip() const;
	static ALomTelekinesisBody* ResolveHit(const FHitResult& Hit);
	/** Recompute the server quorum after replacing the physical mesh or changing its mass. */
	void RefreshCarryRequirements();
#if WITH_DEV_AUTOMATION_TESTS
	void SetTrialSmoothing(bool bEnabled) { bSmoothTrialTargets = bEnabled; }
#endif

	bool TryGrip(APawn* Pawn, uint32 GripId, const FVector& WorldAnchor, const FVector& Target);
	/** Accepted world-space increments in degrees (X = roll, Y = pitch). */
	bool UpdateGrip(APawn* Pawn, uint32 GripId, const FVector& Target, FVector2D RotationDelta = FVector2D::ZeroVector);
	void ReleaseGrip(APawn* Pawn, uint32 GripId);
	bool HasGrip(const APawn* Pawn, uint32 GripId) const;
	bool HasThrowSupport() const { return GetGripCount() >= ThrowRequirement(); }
	/** Optional server-side impulse and completion for an ability-driven throw. */
	bool RequestThrow(APawn* Pawn, uint32 GripId, const FVector& Direction,
		double AbilityImpulse = 0., FSimpleDelegate OnThrown = {});
	int32 GetThrowCount() const { return ThrowCount; }
	int32 GetPendingThrowCount() const { return PendingThrowCount; }

	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	int32 GetGripCount() const { return LocalAnchors.Num(); }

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
	FVector GetGripLocation(int32 Index) const;

	int32 GetLastForceCount() const { return LastForceCount; }
	UStaticMeshComponent* GetMesh() const { return Mesh; }

	// Local presentation only. Traces, reach checks and forces always use the physical mesh.
	void SetVisualSmoothingEnabled(bool bEnabled);
	bool IsVisualSmoothingEnabled() const;
	bool IsShowingVisualMesh() const;
	FTransform GetVisualTransform() const;
	FVector GetVisualGripLocation(int32 Index) const;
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

private:
	int32 LiftRequirement() const;
	int32 ThrowRequirement() const { return bCanRoll ? 2 : MinGrabbers; }
	float GripForceLimit(float MassKg, int32 Count) const;

	UPROPERTY(VisibleAnywhere, Category = "Telekinesis")
	TObjectPtr<UStaticMeshComponent> Mesh;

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

	// Unlike the trial configuration, this can change while the same grips are active.
	UPROPERTY(ReplicatedUsing = OnRep_Grips)
	int32 MinGrabbers = 2;

	float CarryMassKg = 0.f;
	bool bHeldPhysics = false;
	// Only set when this replica temporarily suspended gravity for a fully supported pickup.
	TWeakObjectPtr<UStaticMeshComponent> SupportedReplica;
	void SyncClientSupport(bool bHeld);
	void SetHeldPhysics(bool bHeld, bool bForce = false);
	float GetResponseScale() const;

	// Only the anchors are needed to draw current grips on clients, including late joiners.
	UPROPERTY(ReplicatedUsing = OnRep_Grips)
	TArray<FVector> LocalAnchors;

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

	UPROPERTY(EditDefaultsOnly, Category = "Telekinesis", meta = (ClampMin = "0.01", Units = "s"))
	float ThrowWindowSeconds = 0.2f;

	UPROPERTY(Replicated)
	int32 PendingThrowCount = 0;

	int32 ThrowCount = 0;
	double ThrowDeadline = 0.;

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

	UFUNCTION()
	void ApplyTrial();

	UFUNCTION()
	void OnRep_Grips();

	void RefreshVisualMesh();

	void HideVisualMesh();
	void SyncPickupAppearance();
	void UpdateVisualTransform(float DeltaSeconds);

	int32 FindGrip(const APawn* Pawn, uint32 GripId) const;
	void PublishGrips();
	void ClearThrowVotes();
	bool ResolveThrow(double Now);
};
