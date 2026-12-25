#pragma once

#include "CoreMinimal.h"
#include "LomRagdollPose.generated.h"

/**
 * One server pose of a simulated skeletal mesh. Only bodies of the physics asset are sent:
 * the position of the root body and one packed world rotation per body, in bone order.
 * An empty pose means that the ragdoll is off.
 */
USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomRagdollSnapshot
{
	GENERATED_BODY()

	uint32 ServerMs = 0;
	/** Changes when the client must jump instead of blending, for example after a teleport. */
	uint8 Epoch = 0;
	/** The last pose of a movement. Nothing else is sent until the body moves again. */
	bool bResting = false;
	FVector Root = FVector::ZeroVector;
	TArray<uint32> Rotations;

	bool IsActive() const { return !Rotations.IsEmpty(); }
	bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);
	bool operator==(const FLomRagdollSnapshot& Other) const;

	/** Largest component dropped, the other three at 10 bits. The error stays below 0.2 degrees. */
	static uint32 PackRotation(const FQuat& Rotation);
	static FQuat UnpackRotation(uint32 Packed);
};

template<>
struct TStructOpsTypeTraits<FLomRagdollSnapshot> : public TStructOpsTypeTraitsBase2<FLomRagdollSnapshot>
{
	enum
	{
		WithNetSerializer = true,
		WithIdenticalViaEquality = true
	};
};

struct FLomRagdollPose
{
	FVector Root = FVector::ZeroVector;
	TArray<FQuat> Rotations;
};

/** Client buffer. Plays poses slightly in the past so that uneven packets do not show. */
struct LOMCHARACTERSYSTEM_API FLomRagdollTimeline
{
	void Reset();
	/** Ignores repeated and older poses. Returns true if the caller must jump to this pose. */
	bool Push(const FLomRagdollSnapshot& Snapshot, double LocalSeconds);
	/** Returns false without data. bOutSettled is set once the final resting pose is shown exactly. */
	bool Sample(double LocalSeconds, double DelaySeconds, FLomRagdollPose& Out, bool& bOutSettled) const;
	int32 Num() const { return Entries.Num(); }

private:
	struct FEntry
	{
		double Time = 0.;
		uint32 ServerMs = 0;
		bool bResting = false;
		FLomRagdollPose Pose;
	};
	TArray<FEntry> Entries;
	/** Server seconds minus local seconds, from the least delayed packets. */
	double ClockOffset = 0.;
	uint8 Epoch = 0;
};

/** Finds a body that keeps shaking in place, for example wedged between a door and a wall. */
struct LOMCHARACTERSYSTEM_API FLomRagdollStuckFilter
{
	enum class EAction : uint8 { None, Calm, Sleep };

	void Reset();
	/** Call only while nobody holds the body and it has not come to rest yet. */
	EAction Step(double DeltaSeconds, const FVector& Root, double WindowSeconds, double MinTravelCm);

private:
	FVector Start = FVector::ZeroVector;
	double Elapsed = 0.;
	int32 Strikes = 0;
	bool bStarted = false;
};
