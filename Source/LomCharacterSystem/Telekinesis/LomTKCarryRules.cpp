#include "Telekinesis/LomTKCarryRules.h"
#include "HAL/IConsoleManager.h"
#include <limits>

namespace
{
	TAutoConsoleVariable<float> StrainKg(TEXT("Lom.TK.StrainKg"), 36.f,
		TEXT("Pull of one player on a body that needs more carriers, in kg of weight. 0: no pull at all. Read by the server."));
	/** Lag behind the aim at which the pull reaches its limit. */
	constexpr double StrainReachCm = 40.;
	constexpr double StrainDampingRatio = 0.6;

	/** Pull on an item of ComfortKgPerPlayer, in cm/s^2. A weaker one trails too far behind a walking player. */
	constexpr double ComfortAcceleration = 1000.;
	/** An overloaded player never moves the target faster than the pull can reach, and stop, in this time. */
	constexpr double OverloadSpeedSeconds = 1.2;
}

int32 LomTKCarryRules::RequiredGrabbers(float MassKg)
{
	if (!FMath::IsFinite(MassKg) || MassKg <= 0.f) return MAX_int32;
	// Chaos reports e.g. 80.0000076 kg after an 80 kg override. Ignore one
	// single-precision rounding step at a threshold, never a whole fraction of a kg.
	const double Players = static_cast<double>(MassKg) / CapacityKgPerPlayer;
	if (Players >= MAX_int32) return MAX_int32;
	constexpr double Epsilon = std::numeric_limits<float>::epsilon();
	return FMath::Max(1, static_cast<int32>(FMath::CeilToInt(Players - Players * Epsilon)));
}

float LomTKCarryRules::ResponseScale(float MassKg, int32 ActiveGrips)
{
	if (!FMath::IsFinite(MassKg) || MassKg <= 0.f || ActiveGrips <= 0) return 0.f;

	// Shape the 1-8 kg range (~100-79% speed) while retaining ~60% at 40 kg.
	// Take the root of the whole share to avoid a steep slope at the 1 kg floor.
	const double ShareKg = FMath::Max(1.0, static_cast<double>(MassKg) / ActiveGrips);
	return static_cast<float>(FMath::Sqrt(3.0 / (2.0 + FMath::Sqrt(ShareKg))));
}

FVector LomTKCarryRules::FPullResponse::Acceleration(const FVector& ErrorCm, const FVector& PointVelocity) const
{
	if (MaxAcceleration <= 0.f || ErrorCm.ContainsNaN() || PointVelocity.ContainsNaN()) return FVector::ZeroVector;
	const double Ease = EaseCm > 0.f ? FMath::Clamp(ErrorCm.Size() / EaseCm, 0.5, 1.) : 1.;
	const FVector Requested = ErrorCm * (Stiffness * Ease) - PointVelocity * Damping;
	if (BrakeRate <= 0.f || Requested.SizeSquared() <= FMath::Square(double(MaxAcceleration)))
	{
		return Requested.GetClampedToMaxSize(MaxAcceleration);
	}

	// A faster pull needs extra stopping distance. Allow up to 50% more braking, only
	// against existing motion and never more extra impulse than that motion warrants.
	const FVector Direction = Requested.GetSafeNormal();
	const double Closing = -FVector::DotProduct(Direction, PointVelocity);
	const double Extra = FMath::Clamp(Closing * BrakeRate, 0., 0.5 * MaxAcceleration);
	return Requested.GetClampedToMaxSize(MaxAcceleration + Extra);
}

LomTKCarryRules::FHangingGrip LomTKCarryRules::MakeHangingGrip(const FVector& ArmCm, const FVector& Inertia,
	double MassKg, double GravityCmPerSec2, float DeltaSeconds)
{
	if (ArmCm.ContainsNaN() || Inertia.ContainsNaN() || Inertia.GetMin() <= UE_SMALL_NUMBER
		|| !FMath::IsFinite(MassKg) || MassKg <= 0. || !FMath::IsFinite(GravityCmPerSec2)
		|| !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.f) return {};
	double Leverage = 0., Swing = 0.;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const double LeverSquared = FMath::Max(0., ArmCm.SizeSquared() - FMath::Square(ArmCm[Axis]));
		Leverage += MassKg * LeverSquared / Inertia[Axis];
		Swing += MassKg * FMath::Abs(GravityCmPerSec2) * FMath::Sqrt(LeverSquared) / Inertia[Axis];
	}
	FHangingGrip Result;
	// Both are upper bounds. The sum over the axes is much closer for a long body held at its end.
	Result.Leverage = FMath::Min(Leverage, MassKg * ArmCm.SizeSquared() / Inertia.GetMin());
	// Swing is the squared pendulum frequency. Keep at least a dozen steps per period.
	Result.Share = FMath::Min(1., 0.25 / FMath::Max(UE_SMALL_NUMBER, Swing * FMath::Square(double(DeltaSeconds))));
	return Result;
}

LomTKCarryRules::FGripForces LomTKCarryRules::FPullResponse::ResolveForces(const FVector& ErrorCm,
	const FVector& PointVelocity, const FVector& CenterVelocity, const FVector& Lift, float MassShare,
	double Leverage, float ForceLimit, double HangShare) const
{
	if (MaxAcceleration <= 0.f || !FMath::IsFinite(MassShare) || MassShare <= 0.f ||
		!FMath::IsFinite(ForceLimit) || ForceLimit <= 0.f || CenterVelocity.ContainsNaN() || Lift.ContainsNaN()) return {};

	// Gravity acts through the centre of mass, regardless of where the player clicked.
	// The support follows it there, unless the body is meant to hang from the grip.
	// Reserve the support force before limiting the spring and drag compensation.
	const FVector Support = (Lift * MassShare).GetClampedToMaxSize(ForceLimit);
	const FVector Spring = Acceleration(ErrorCm, PointVelocity) * MassShare;
	const FVector Drag = CenterVelocity * (DampingCompensation * MassShare);
	const double Available = FMath::Max(0., ForceLimit - Support.Size());
	const double Limit = FMath::Min(1., Available / FMath::Max(1., Spring.Size() + Drag.Size()));

	// A force away from the centre accelerates the point by up to (1 + m*r²/I) times
	// the translational acceleration. Apply the implicit damping correction to the
	// rotational share only. The remaining force still translates the full mass.
	const double Fraction = FMath::IsFinite(Leverage) && Leverage >= 0.
		? 1. / (1. + Leverage * StepResistance) : 0.;
	const FVector Hanging = Support * (FMath::IsFinite(HangShare) ? FMath::Clamp(HangShare, 0., 1.) : 0.);
	return {Spring * (Limit * Fraction) + Hanging, Support - Hanging + (Drag + Spring * (1. - Fraction)) * Limit};
}

double LomTKCarryRules::StrainForceLimit(double GravityCmPerSec2)
{
	// A value at the capacity itself would let one player float a body just over the threshold.
	return FMath::Clamp(double(StrainKg.GetValueOnGameThread()), 0., 0.95 * CapacityKgPerPlayer)
		* FMath::Abs(GravityCmPerSec2);
}

FVector LomTKCarryRules::StrainForce(const FVector& ErrorCm, const FVector& PointVelocity,
	double EffectiveMassKg, float DeltaSeconds, double ForceLimit)
{
	if (ErrorCm.ContainsNaN() || PointVelocity.ContainsNaN() || !FMath::IsFinite(EffectiveMassKg)
		|| EffectiveMassKg <= 0. || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.f
		|| !FMath::IsFinite(ForceLimit) || ForceLimit <= 0.) return FVector::ZeroVector;
	// Soften only what the timestep cannot integrate. The static force must stay at the limit,
	// because the body usually rests on the floor and barely moves.
	const double Step = DeltaSeconds;
	const double Stiffness = FMath::Min(ForceLimit / StrainReachCm, 0.25 * EffectiveMassKg / FMath::Square(Step));
	const double Damping = 2. * StrainDampingRatio * FMath::Sqrt(Stiffness * EffectiveMassKg);
	const double StableDamping = Damping / (1. + Step * Damping / EffectiveMassKg);
	return ((ErrorCm * Stiffness).GetClampedToMaxSize(ForceLimit) - PointVelocity * StableDamping)
		.GetClampedToMaxSize(ForceLimit);
}

LomTKCarryRules::FPullResponse LomTKCarryRules::MakePullResponse(float MassKg, int32 ActiveGrips,
	float LinearDamping, float DeltaSeconds, float StiffnessPerKg, float DampingPerKg, EPullModel Model,
	float WeightFeel)
{
	const float Scale = ResponseScale(MassKg, ActiveGrips);
	if (Scale <= 0.f || !FMath::IsFinite(LinearDamping) || LinearDamping < 0.f
		|| !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.f
		|| !FMath::IsFinite(StiffnessPerKg) || StiffnessPerKg <= 0.f
		|| !FMath::IsFinite(DampingPerKg) || DampingPerKg < 0.f) return {};

	// Preserve the spring's damping ratio across loads. Most of the weight difference
	// comes from the acceleration limit, without a long delay when following a moving target.
	FPullResponse Result;
	Result.SpeedScale = FMath::Sqrt(Scale);
	const bool bResponsive = Model != EPullModel::TK09;
	const bool bSoft = Model == EPullModel::Soft;
	double K = StiffnessPerKg * Scale * (bSoft ? 1.2 : bResponsive ? 3. : 1.);
	double D = DampingPerKg * Result.SpeedScale * (bSoft ? 0.7 : bResponsive ? 1.75 : 1.);
	const double Weight = bResponsive && FMath::IsFinite(WeightFeel) ? FMath::Clamp(double(WeightFeel), 0., 1.) : 0.;
	const double Load = FMath::Max(1., double(MassKg) / ActiveGrips);
	const double Overload = FMath::Max(1., Load / ComfortKgPerPlayer);
	if (Weight > 0.)
	{
		// Damping follows the root of the stiffness, so a heavy item is slower but swings no more.
		const double Softening = FMath::Pow(Load, -0.5 * Weight) / FMath::Sqrt(Overload);
		K *= Softening;
		D *= FMath::Sqrt(Softening);
		Result.SettleSeconds = static_cast<float>(FMath::Min(1.5, 0.65 / FMath::Sqrt(Softening)));
	}
	const double Resistance = DeltaSeconds * (D + K * DeltaSeconds);
	const double Gain = 1. / (1. + Resistance);
	Result.Stiffness = static_cast<float>(K * Gain);
	// Evaluate the TK10 spring at the end of the step, including the current point velocity.
	Result.Damping = static_cast<float>((bResponsive ? D + K * DeltaSeconds : D) * Gain);
	Result.MaxAcceleration = (bResponsive ? 3900.f : 2600.f) * FMath::Square(Scale);
	if (Weight > 0.)
	{
		const double Base = Result.MaxAcceleration;
		Result.MaxAcceleration = static_cast<float>(FMath::Max(FMath::Min(Base, ComfortAcceleration),
			Base * FMath::Pow(Load, -0.55 * Weight)));
		// A fixed force per player: the acceleration falls in proportion to the share of the mass.
		if (Overload > 1.)
		{
			Result.MaxAcceleration = static_cast<float>(FMath::Min(Base, ComfortAcceleration / Overload));
			Result.SpeedLimit = static_cast<float>(Result.MaxAcceleration * OverloadSpeedSeconds);
		}
	}
	if (bResponsive)
	{
		Result.SpeedScale *= 1.25f;
		Result.StepResistance = static_cast<float>(Resistance);
		Result.BrakeRate = 1.f / DeltaSeconds;
		Result.EaseCm = bSoft ? 10.f : 0.f;
	}
	// The mesh already damps translation. Keep any excess damping and leave rotation alone.
	Result.DampingCompensation = FMath::Min(LinearDamping, Result.Damping);
	if (Weight > 0.)
	{
		// The softer spring damps less than the mesh. Compensate the mesh in full, or its drag
		// would replace the weight chosen here. Half a step keeps the explicit force stable.
		Result.DampingCompensation = FMath::Min(LinearDamping, 0.5f / DeltaSeconds);
	}
	return Result;
}
