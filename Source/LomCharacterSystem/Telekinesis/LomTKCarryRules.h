#pragma once

#include "CoreMinimal.h"

namespace LomTKCarryRules
{
	constexpr double CapacityKgPerPlayer = 40.0;

	/** Load per player up to which an item is pulled at full strength. Beyond it the strength of a
	 *  player is a fixed force, so carriers add up: twice the players pull twice as hard. */
	constexpr double ComfortKgPerPlayer = 20.0;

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

	/** Rigid body seen from a grip point that carries the weight, for one simulation step. */
	struct FHangingGrip
	{
		/** Upper bound of the rotational share of the acceleration at the point, m*r^2/I. */
		double Leverage = -1.;
		/** Part of the support that acts at the point. The rest stays at the centre of mass. */
		double Share = 0.;
	};

	/** ArmCm runs from the centre of mass to the grip along the principal axes. The share only drops
	 *  below one for small or thin bodies that would swing faster than the timestep can follow. */
	LOMCHARACTERSYSTEM_API FHangingGrip MakeHangingGrip(const FVector& ArmCm, const FVector& Inertia,
		double MassKg, double GravityCmPerSec2, float DeltaSeconds);

	/** Highest angular damping of a body hanging from its grips. The items' own 18 would hide the swing. */
	constexpr float HangingAngularDamping = 6.f;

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
		/** Highest target speed of an overloaded player in cm/s, or zero for no limit. */
		float SpeedLimit = 0.f;
		/** Time a client keeps predicting after the aim stops. A slower spring needs longer to arrive. */
		float SettleSeconds = 0.65f;

		/** Speed at which the target follows the aim, in cm/s. */
		float TargetSpeed(float BaseSpeed) const
		{
			const float Speed = BaseSpeed * SpeedScale;
			return SpeedLimit > 0.f ? FMath::Min(Speed, SpeedLimit) : Speed;
		}

		/** Bounded anchor acceleration in cm/s^2, excluding gravity support and damping compensation. */
		FVector Acceleration(const FVector& ErrorCm, const FVector& PointVelocity) const;

		/** TK10 separates lift from torque. Leverage bounds the rotational acceleration at the anchor.
		 *  HangShare moves that part of the support from the centre of mass to the anchor. */
		FGripForces ResolveForces(const FVector& ErrorCm, const FVector& PointVelocity, const FVector& CenterVelocity,
			const FVector& Lift, float MassShare, double Leverage, float ForceLimit, double HangShare = 0.) const;
	};

	/** Use the held mass and actual mesh damping after checking the carrying quorum.
	 *  WeightFeel 0..1 makes loads above 1 kg per player slower and enables the strength limit
	 *  above ComfortKgPerPlayer. Zero keeps the original response. TK10 and Soft only. */
	LOMCHARACTERSYSTEM_API FPullResponse MakePullResponse(float MassKg, int32 ActiveGrips, float LinearDamping,
		float DeltaSeconds, float StiffnessPerKg, float DampingPerKg, EPullModel Model = EPullModel::TK09,
		float WeightFeel = 0.f);
}
