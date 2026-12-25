#include "Telekinesis/LomRagdollPose.h"

#include "Engine/NetSerialization.h"

namespace
{
	constexpr double MaxSmallComponent = UE_DOUBLE_INV_SQRT_2;
	constexpr uint32 ComponentMask = 1023;
	constexpr int32 MaxBodies = 64;
	constexpr int32 MaxEntries = 24;
}

uint32 FLomRagdollSnapshot::PackRotation(const FQuat& Rotation)
{
	FQuat Q = Rotation;
	Q.Normalize();
	const double Parts[] = {Q.X, Q.Y, Q.Z, Q.W};
	uint32 Largest = 0;
	for (uint32 I = 1; I < 4; ++I)
	{
		if (FMath::Abs(Parts[I]) > FMath::Abs(Parts[Largest])) Largest = I;
	}
	// Q and -Q are the same rotation. Make the dropped component positive.
	const double Sign = Parts[Largest] < 0. ? -1. : 1.;
	uint32 Packed = Largest;
	for (uint32 I = 0; I < 4; ++I)
	{
		if (I == Largest) continue;
		const double Unit = (Parts[I] * Sign / MaxSmallComponent + 1.) * 0.5;
		Packed = (Packed << 10) | uint32(FMath::Clamp(FMath::RoundToInt32(Unit * ComponentMask), 0, int32(ComponentMask)));
	}
	return Packed;
}

FQuat FLomRagdollSnapshot::UnpackRotation(uint32 Packed)
{
	double Parts[4] = {};
	const uint32 Largest = Packed >> 30;
	double Sum = 0.;
	int32 Shift = 20;
	for (uint32 I = 0; I < 4; ++I)
	{
		if (I == Largest) continue;
		Parts[I] = (double((Packed >> Shift) & ComponentMask) / ComponentMask * 2. - 1.) * MaxSmallComponent;
		Sum += Parts[I] * Parts[I];
		Shift -= 10;
	}
	Parts[Largest] = FMath::Sqrt(FMath::Max(0., 1. - Sum));
	return FQuat(Parts[0], Parts[1], Parts[2], Parts[3]).GetNormalized();
}

bool FLomRagdollSnapshot::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	bOutSuccess = true;
	uint8 Count = uint8(FMath::Min(Rotations.Num(), MaxBodies));
	Ar << Count;
	if (Count > MaxBodies)
	{
		bOutSuccess = false;
		Ar.SetError();
		return true;
	}
	Ar << Epoch;
	if (Ar.IsLoading()) Rotations.SetNumUninitialized(Count);
	if (!Count) return true;

	uint8 Resting = bResting;
	Ar.SerializeBits(&Resting, 1);
	bResting = Resting & 1;
	Ar << ServerMs;
	bOutSuccess = SerializePackedVector<10, 24>(Root, Ar);
	for (int32 I = 0; I < Count; ++I) Ar << Rotations[I];
	return true;
}

bool FLomRagdollSnapshot::operator==(const FLomRagdollSnapshot& Other) const
{
	return ServerMs == Other.ServerMs && Epoch == Other.Epoch && bResting == Other.bResting
		&& Root == Other.Root && Rotations == Other.Rotations;
}

void FLomRagdollTimeline::Reset()
{
	Entries.Reset();
	ClockOffset = 0.;
}

bool FLomRagdollTimeline::Push(const FLomRagdollSnapshot& Snapshot, double LocalSeconds)
{
	if (!Snapshot.IsActive()) return false;
	const bool bJump = Entries.IsEmpty() || Snapshot.Epoch != Epoch
		|| Snapshot.Rotations.Num() != Entries.Last().Pose.Rotations.Num();
	if (!bJump && int32(Snapshot.ServerMs - Entries.Last().ServerMs) <= 0) return false;

	const double Time = Snapshot.ServerMs * 0.001;
	const double Offset = Time - LocalSeconds;
	if (bJump)
	{
		Reset();
		ClockOffset = Offset;
	}
	else
	{
		// Packets are only ever late. Follow an early one quickly and a late one slowly.
		ClockOffset = FMath::Lerp(ClockOffset, Offset, Offset > ClockOffset ? 0.5 : 0.05);
		// A resting pose may be minutes old. It was still current just before this movement.
		constexpr double MaxGap = 0.25;
		FEntry& Last = Entries.Last();
		if (Time - Last.Time > MaxGap)
		{
			const FEntry Held = Last;
			Entries.Reset();
			Entries.Add(Held);
			Entries[0].Time = Time - 0.05;
			Entries[0].bResting = false;
		}
	}
	Epoch = Snapshot.Epoch;

	FEntry& Entry = Entries.AddDefaulted_GetRef();
	Entry.Time = Time;
	Entry.ServerMs = Snapshot.ServerMs;
	Entry.bResting = Snapshot.bResting;
	Entry.Pose.Root = Snapshot.Root;
	Entry.Pose.Rotations.Reserve(Snapshot.Rotations.Num());
	for (uint32 Packed : Snapshot.Rotations)
		Entry.Pose.Rotations.Add(FLomRagdollSnapshot::UnpackRotation(Packed));
	if (Entries.Num() > MaxEntries) Entries.RemoveAt(0, Entries.Num() - MaxEntries);
	return bJump;
}

bool FLomRagdollTimeline::Sample(double LocalSeconds, double DelaySeconds, FLomRagdollPose& Out, bool& bOutSettled) const
{
	bOutSettled = false;
	if (Entries.IsEmpty()) return false;
	const double Time = LocalSeconds + ClockOffset - DelaySeconds;
	if (Time >= Entries.Last().Time)
	{
		// Hold the newest pose. Guessing limb motion would push hands through walls.
		Out = Entries.Last().Pose;
		bOutSettled = Entries.Last().bResting;
		return true;
	}
	if (Time <= Entries[0].Time)
	{
		Out = Entries[0].Pose;
		return true;
	}
	int32 Next = 1;
	while (Entries[Next].Time < Time) ++Next;
	const FEntry& A = Entries[Next - 1];
	const FEntry& B = Entries[Next];
	const double Alpha = (Time - A.Time) / FMath::Max(B.Time - A.Time, UE_DOUBLE_SMALL_NUMBER);
	Out.Root = FMath::Lerp(A.Pose.Root, B.Pose.Root, Alpha);
	Out.Rotations.SetNumUninitialized(B.Pose.Rotations.Num());
	for (int32 I = 0; I < Out.Rotations.Num(); ++I)
		Out.Rotations[I] = FQuat::Slerp(A.Pose.Rotations[I], B.Pose.Rotations[I], Alpha);
	return true;
}

void FLomRagdollStuckFilter::Reset()
{
	*this = FLomRagdollStuckFilter();
}

FLomRagdollStuckFilter::EAction FLomRagdollStuckFilter::Step(double DeltaSeconds, const FVector& Root,
	double WindowSeconds, double MinTravelCm)
{
	if (!bStarted)
	{
		bStarted = true;
		Start = Root;
	}
	Elapsed += DeltaSeconds;
	if (Elapsed < WindowSeconds) return EAction::None;

	const bool bInPlace = FVector::Dist(Start, Root) < MinTravelCm;
	Start = Root;
	Elapsed = 0.;
	Strikes = bInPlace ? Strikes + 1 : 0;
	return Strikes == 0 ? EAction::None : Strikes == 1 ? EAction::Calm : EAction::Sleep;
}
