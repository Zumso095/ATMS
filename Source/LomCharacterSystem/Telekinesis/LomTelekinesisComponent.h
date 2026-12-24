#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "LomTelekinesisComponent.generated.h"

class ALomTelekinesisBody;

namespace LomTKInput
{
	// Zero is reserved for an uninitialised replica. Revisions advance on the server.
	inline bool IsNewerRevision(uint32 Candidate, uint32 Current)
	{
		return Candidate && (!Current || static_cast<int32>(Candidate - Current) > 0);
	}

	/** Remember the aim offset from the pawn's eyes, never a fixed world location. */
	struct FStableAim
	{
		FVector Update(const FRotator& Control, float Distance, const FVector& FromEyes, double IdleRadiusCm = 3.);

	private:
		FVector Offset = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		float Range = 0.f;
	};

	/** Local authority can sample per frame. Network input discards missed slots. */
	struct FSendClock
	{
		void Reset(double Now, bool bLocalAuthority, bool bUseTK10, int32 Hz = 20);
		int32 Consume(double Now);
		bool IsDirect() const { return bDirect; }

	private:
		double NextSlot = 0.;
		double SendPeriod = 1. / 20.;
		double LastSend = 0.;
		bool bDirect = false;
	};

	/** All moves in one server tick share the same origin and speed allowance. */
	struct FMoveBudget
	{
		void Reset(double Now, const FVector& InitialTarget);
		FVector Limit(double Now, const FVector& LastAccepted, const FVector& Desired, float MaxSpeed);

	private:
		double LastTime = 0.;
		double StepCm = 0.;
		FVector Origin = FVector::ZeroVector;
	};

#if UE_BUILD_DEVELOPMENT
	struct FMoveIntervals
	{
		void Record(double Now, int32 Skipped, uint32 Gaps);
		void Finish(const TCHAR* Direction, const AActor* Pawn, uint32 Id);

	private:
		TArray<int32> Histogram;
		double First = 0., Last = 0., MaxMs = 0.;
		int32 Moves = 0, SameTick = 0, Under25 = 0, Over65 = 0, SkippedSlots = 0;
		uint64 SequenceGaps = 0;
	};
#endif
}

/** One input stream per possessed pawn. The body always stays server-owned. */
UCLASS(ClassGroup=(Lom), meta=(BlueprintSpawnableComponent))
class LOMCHARACTERSYSTEM_API ULomTelekinesisComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ULomTelekinesisComponent();

	/** Shared local and authoritative eligibility check for the current pawn. */
	virtual bool CanGripBody(const ALomTelekinesisBody* Body) const;
	/** Optional target for a camera-driven pilot. Arena grips use the pawn's view. */
	virtual ALomTelekinesisBody* GetPilotBody() const { return nullptr; }
	virtual bool UsesWorldTargets() const { return false; }
	/** Optional world pickup rules from the active ability, shared by the camera and server traces. */
	virtual bool GetWorldAimSettings(float& Range, float& MinDot, float& ExtraRange) const { return false; }
	virtual void OnGripOutOfRange() { ReleaseServerGrip(); }
	virtual float GetBreakDistance() const { return 0.f; }

	/** Fires once when a pending or confirmed local grip ends, including server rejection. */
	FSimpleMulticastDelegate OnLocalGripEnded;

	/** Authority only. The old grip has already been cleared when listeners run. */
	FSimpleMulticastDelegate OnServerGripEnded;
	bool HasServerGrip() const { return ActiveId != 0 && ServerBody.IsValid(); }

	UFUNCTION(BlueprintCallable, Category="Telekinesis")
	bool BeginGrip();

	UFUNCTION(BlueprintCallable, Category="Telekinesis")
	void EndGrip();

	UFUNCTION(BlueprintCallable, Category="Telekinesis")
	void AdjustDistance(float DeltaCm);

	/** Relative mouse motion in degrees, X = world roll, Y = world pitch. */
	void RotateGrip(FVector2D Axis);

	UFUNCTION(BlueprintCallable, Category="Telekinesis")
	void RequestThrow();

	UFUNCTION(BlueprintPure, Category="Telekinesis")
	bool IsGripConfirmed() const;

	ALomTelekinesisBody* GetLocalBody() const { return LocalBody.Get(); }
	float GetHoldDistance() const { return HoldDistance; }
	ALomTelekinesisBody* TraceBody(FHitResult& Hit, bool bLogAttempt = false) const;
	void ReleaseServerGrip();

protected:
	/** Ability code on the server must use the accepted grip, even on a remote pawn. */
	ALomTelekinesisBody* GetGripBody() const { return GetOwner()->HasAuthority() ? ServerBody.Get() : LocalBody.Get(); }
	uint32 GetGripId() const { return GetOwner()->HasAuthority() ? ActiveId : (bHolding ? LocalId : 0); }

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="120", ClampMax="600", Units="cm"))
	float Reach = 520.f;

	UPROPERTY(EditDefaultsOnly, Category="Telekinesis", meta=(ClampMin="100", Units="cm/s"))
	float MaxTargetSpeed = 1400.f;

private:
	UFUNCTION(Server, Reliable)
	void ServerBeginGrip(ALomTelekinesisBody* RequestedBody, uint32 Id, FVector_NetQuantizeNormal Direction);

	UFUNCTION(Server, Unreliable)
	void ServerMoveGrip(uint32 Id, uint32 Sequence, FVector_NetQuantizeNormal Direction, uint16 DistanceCm, uint32 Angles);

	UFUNCTION(Server, Reliable)
	void ServerEndGrip(uint32 Id);

	UFUNCTION(Server, Reliable)
	void ServerRequestThrow(uint32 Id, FVector_NetQuantizeNormal Direction);

	UFUNCTION(Client, Reliable)
	void ClientGripAccepted(uint32 Id, uint32 Revision, int32 Count, FVector LocalAnchor);

	UFUNCTION(Client, Reliable)
	void ClientGripEnded(uint32 Id, ALomTelekinesisBody* Body, uint32 Revision, int32 Count);

	void LocalView(const APawn& Pawn, FVector& Origin, FVector& Direction) const;
	bool Trace(const APawn& Pawn, const FVector& Origin, const FVector& Direction, FHitResult& Hit,
		const TCHAR* LogStage) const;
	static bool IsValidAim(const APawn& Pawn, const FVector& Direction);
	void ApplyServerMove(uint32 Id, uint32 Sequence, const FVector& Direction, float DistanceCm, uint32 Angles);
	void RefreshTick();
	void ClearLocalGrip(bool bNotifyServer = false);

	TWeakObjectPtr<ALomTelekinesisBody> LocalBody;
	uint32 LocalId = 0;
	uint32 LocalSequence = 0;
	FVector2D LocalAngles = FVector2D::ZeroVector;
	float HoldDistance = 0.f;
	LomTKInput::FSendClock SendClock;
	LomTKInput::FStableAim StableAim;
	bool bHolding = false;
	bool bGripShutdown = false;
	bool bConfirmed = false;
	bool bLocalResponse = false;
	double ConfirmationDeadline = 0.;

	TWeakObjectPtr<ALomTelekinesisBody> ServerBody;
	uint32 ActiveId = 0;
	uint32 LastSequence = 0;
	uint32 LastAngles = 0;
	double LastRotationTime = 0.;
	double RotationAllowance = 0.;
	LomTKInput::FMoveBudget MoveBudget;
	FVector LastTarget = FVector::ZeroVector;
#if UE_BUILD_DEVELOPMENT
	LomTKInput::FMoveIntervals SentIntervals;
	LomTKInput::FMoveIntervals AcceptedIntervals;
#endif
};
