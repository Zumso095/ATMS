#pragma once

#include "CoreMinimal.h"

/** Custom movement modes of ULomCharacterMovementComponent. Values go over the network, do not reorder. */
enum class ELomCustomMovement : uint8
{
	None = 0,
	Ladder = 1,
	Zipline = 2
};

/** Path of the capsule centre along a vertical ladder. */
struct FLomLadderRail
{
	/** Point of the path at ground level. */
	FVector Base = FVector::ZeroVector;
	FVector Up = FVector::UpVector;
	/** Horizontal shift from the path to the platform behind the top of the ladder. */
	FVector ExitOffset = FVector::ZeroVector;
	double MinAlong = 0.;
	double MaxAlong = 0.;

	double GetAlong(const FVector& Location) const { return FVector::DotProduct(Location - Base, Up); }
	FVector GetClosestPoint(const FVector& Location) const;
};

/** Path of the capsule centre below a zipline rope, from the upper point to the lower one. */
struct FLomZiplineRail
{
	FVector Start = FVector::ZeroVector;
	FVector Direction = FVector::ForwardVector;
	double Length = 0.;

	double GetAlong(const FVector& Location) const { return FVector::DotProduct(Location - Start, Direction); }
};

/**
 * Traversal maths without a world. The step depends only on position, velocity and input,
 * so the owning client can replay it after a server correction and get the same result.
 */
namespace LomTraversal
{
	struct FLadderStep
	{
		FVector Delta = FVector::ZeroVector;
		bool bReachedTop = false;
		bool bReachedBottom = false;
	};

	struct FZiplineStep
	{
		FVector Delta = FVector::ZeroVector;
		double Speed = 0.;
		bool bAttached = false;
		bool bReachedEnd = false;
	};

	/** W/S from a world movement input, relative to the body it was built from: 1 up, -1 down. Strafing gives 0. */
	LOMCHARACTERSYSTEM_API int8 GetClimbInput(const FVector& InputVector, double BodyYaw);

	/** Keeps MinGap to other users of the same path. Never pushes anyone and always allows moving away. */
	LOMCHARACTERSYSTEM_API double LimitByOthers(double Current, double Desired, TConstArrayView<double> Others, double MinGap);

	LOMCHARACTERSYSTEM_API bool IsPlaceFree(double Along, TConstArrayView<double> Others, double MinGap);

	LOMCHARACTERSYSTEM_API FLadderStep StepLadder(const FLomLadderRail& Rail, const FVector& Location, int8 Input,
		double ClimbSpeed, double AttachSpeed, TConstArrayView<double> Others, double MinGap, double DeltaTime);

	LOMCHARACTERSYSTEM_API FZiplineStep StepZipline(const FLomZiplineRail& Rail, const FVector& Location, const FVector& Velocity,
		double StartSpeed, double Acceleration, double MaxSpeed, double AttachSpeed,
		TConstArrayView<double> Others, double MinGap, double DeltaTime);

	/** Turns the view back inside CenterYaw +- Limit, by at most MaxStep degrees. Limit <= 0 means no limit. */
	LOMCHARACTERSYSTEM_API double LimitViewYaw(double Yaw, double CenterYaw, double Limit, double MaxStep);

	/**
	 * Speed at which a physics item arrived, from what a hit event gives after the solver.
	 * The item has often lost its velocity by then, so its velocity change (impulse / mass) counts too,
	 * minus the part explained by the character's own motion.
	 */
	LOMCHARACTERSYSTEM_API double GetItemHitSpeed(const FVector& ItemVelocity, const FVector& NormalImpulse, double ItemMass,
		const FVector& CharacterVelocity);
}
