#pragma once

#include "CoreMinimal.h"

namespace LomTKCarryRules
{
	constexpr double CapacityKgPerPlayer = 40.0;

	/** Invalid or unrepresentable loads require an unreachable quorum. */
	LOMCHARACTERSYSTEM_API int32 RequiredGrabbers(float MassKg);

	/** Speed multiplier per active grip, or zero on invalid input. Check RequiredGrabbers separately. */
	LOMCHARACTERSYSTEM_API float ResponseScale(float MassKg, int32 ActiveGrips);

	/** Largest force of one player on a body that is too heavy for its carriers, in kg*cm/s^2.
	 *  Always below the lifting capacity, so an incomplete team can tilt and drag it but never lift it. */
	LOMCHARACTERSYSTEM_API double StrainForceLimit(double GravityCmPerSec2);

	/** Damped pull of one player at the grip point of such a body. Gravity is not compensated.
	 *  EffectiveMassKg is the share of the mass felt at that point, including the leverage. */
	LOMCHARACTERSYSTEM_API FVector StrainForce(const FVector& ErrorCm, const FVector& PointVelocity,
		double EffectiveMassKg, float DeltaSeconds, double ForceLimit);

	/** Soft: about 2.5 times less stiff than TK10 with a slight swing and the same delay behind a moving target. */
	enum class EPullModel : uint8 { TK09, TK10, Soft };

	struct FGripForces
	{
		FVector AtAnchor = FVector::ZeroVector;
		FVector AtCenter = FVector::ZeroVector;
	};

	/** Shared by all grips for one simulation step. Spring gains include the timestep correction. */
	struct LOMCHARACTERSYSTEM_API FPullResponse
	{
		float SpeedScale = 0.f;
		/** Apply at the centre of mass within the total force budget, outside the spring acceleration cap. */
		float DampingCompensation = 0.f;
		float Stiffness = 0.f;
		float Damping = 0.f;
		float MaxAcceleration = 0.f;
		float StepResistance = 0.f;
		float BrakeRate = 0.f;
		/** Distance over which the spring eases off near the target, or zero for a constant stiffness. */
		float EaseCm = 0.f;

		/** Bounded anchor acceleration in cm/s^2, excluding gravity support and damping compensation. */
		FVector Acceleration(const FVector& ErrorCm, const FVector& PointVelocity) const;

		/** TK10 separates lift from torque. Leverage bounds the rotational acceleration at the anchor. */
		FGripForces ResolveForces(const FVector& ErrorCm, const FVector& PointVelocity, const FVector& CenterVelocity,
			const FVector& Lift, float MassShare, double Leverage, float ForceLimit) const;
	};

	/** Use the held mass and actual mesh damping after checking the carrying quorum. */
	LOMCHARACTERSYSTEM_API FPullResponse MakePullResponse(float MassKg, int32 ActiveGrips, float LinearDamping,
		float DeltaSeconds, float StiffnessPerKg, float DampingPerKg, EPullModel Model = EPullModel::TK09);
}
