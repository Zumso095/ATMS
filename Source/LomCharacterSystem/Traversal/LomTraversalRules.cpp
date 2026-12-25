#include "Traversal/LomTraversalRules.h"

FVector FLomLadderRail::GetClosestPoint(const FVector& Location) const
{
	return Base + Up * FMath::Clamp(GetAlong(Location), MinAlong, MaxAlong);
}

namespace LomTraversal
{
	/** Distance at which the capsule counts as being on the path. */
	static constexpr double OnPathTolerance = 1.;

	int8 GetClimbInput(const FVector& InputVector, double BodyYaw)
	{
		constexpr double DeadZone = 0.3;
		const double Forward = FVector::DotProduct(InputVector, FRotator(0., BodyYaw, 0.).Vector());
		return Forward > DeadZone ? 1 : (Forward < -DeadZone ? -1 : 0);
	}

	double LimitByOthers(double Current, double Desired, TConstArrayView<double> Others, double MinGap)
	{
		for (const double Other : Others)
		{
			if (Desired > Current && Other > Current)
			{
				Desired = FMath::Min(Desired, FMath::Max(Current, Other - MinGap));
			}
			else if (Desired < Current && Other < Current)
			{
				Desired = FMath::Max(Desired, FMath::Min(Current, Other + MinGap));
			}
		}
		return Desired;
	}

	bool IsPlaceFree(double Along, TConstArrayView<double> Others, double MinGap)
	{
		for (const double Other : Others)
		{
			if (FMath::Abs(Other - Along) < MinGap)
			{
				return false;
			}
		}
		return true;
	}

	FLadderStep StepLadder(const FLomLadderRail& Rail, const FVector& Location, int8 Input,
		double ClimbSpeed, double AttachSpeed, TConstArrayView<double> Others, double MinGap, double DeltaTime)
	{
		FLadderStep Step;
		const double Along = Rail.GetAlong(Location);
		const double AttachStep = AttachSpeed * DeltaTime;

		double NewAlong;
		if (Along > Rail.MaxAlong)
		{
			NewAlong = FMath::Max(Rail.MaxAlong, Along - AttachStep);
		}
		else if (Along < Rail.MinAlong)
		{
			NewAlong = FMath::Min(Rail.MinAlong, Along + AttachStep);
		}
		else
		{
			NewAlong = FMath::Clamp(Along + Input * ClimbSpeed * DeltaTime, Rail.MinAlong, Rail.MaxAlong);
		}
		NewAlong = LimitByOthers(Along, NewAlong, Others, MinGap);

		// Feet are above the edge and the player still climbs: move over to the platform.
		const bool bLeavingTop = Input > 0 && Along >= Rail.MaxAlong - OnPathTolerance;
		const FVector PathPoint = Rail.Base + Rail.Up * Along + (bLeavingTop ? Rail.ExitOffset : FVector::ZeroVector);
		const FVector Side = PathPoint - Location;
		const FVector SideStep = Side.GetClampedToMaxSize(AttachStep);

		Step.Delta = Rail.Up * (NewAlong - Along) + SideStep;
		const bool bOnPath = (Side - SideStep).SizeSquared() <= FMath::Square(OnPathTolerance);
		Step.bReachedTop = bLeavingTop && bOnPath;
		Step.bReachedBottom = Input < 0 && bOnPath && Along <= Rail.MinAlong + OnPathTolerance;
		return Step;
	}

	FZiplineStep StepZipline(const FLomZiplineRail& Rail, const FVector& Location, const FVector& Velocity,
		double StartSpeed, double Acceleration, double MaxSpeed, double AttachSpeed,
		TConstArrayView<double> Others, double MinGap, double DeltaTime)
	{
		FZiplineStep Step;
		const double Along = Rail.GetAlong(Location);
		const double Speed = FMath::Clamp(FVector::DotProduct(Velocity, Rail.Direction), FMath::Min(StartSpeed, MaxSpeed), MaxSpeed);
		Step.Speed = FMath::Min(Speed + Acceleration * DeltaTime, MaxSpeed);

		double Free = FMath::Min(Along + Step.Speed * DeltaTime, FMath::Max(Along, Rail.Length));
		if (Along < 0.)
		{
			// Still behind A: come to it at the attach speed, however slow the ride is.
			Free = FMath::Max(Free, FMath::Min(0., Along + AttachSpeed * DeltaTime));
		}
		const double NewAlong = LimitByOthers(Along, Free, Others, MinGap);
		if (NewAlong < Free && DeltaTime > UE_SMALL_NUMBER)
		{
			// Held back by the player ahead.
			Step.Speed = (NewAlong - Along) / DeltaTime;
		}

		const FVector Side = Rail.Start + Rail.Direction * Along - Location;
		FVector SideStep = Side.GetClampedToMaxSize(AttachSpeed * DeltaTime);
		// Above a sloping path the way to it leads down and back. Only down: a slow rider must not be dragged
		// backwards, least of all along a floor that keeps the capsule above the path.
		const FVector Forward = Rail.Direction.GetSafeNormal2D();
		SideStep -= Forward * FMath::Min(0., FVector::DotProduct(SideStep, Forward));
		Step.Delta = Rail.Direction * (NewAlong - Along) + SideStep;
		Step.bAttached = Side.SizeSquared() <= FMath::Square(OnPathTolerance);
		Step.bReachedEnd = NewAlong >= Rail.Length - UE_KINDA_SMALL_NUMBER;
		return Step;
	}

	double LimitViewYaw(double Yaw, double CenterYaw, double Limit, double MaxStep)
	{
		if (Limit <= 0.)
		{
			return Yaw;
		}
		const double Offset = FRotator::NormalizeAxis(Yaw - CenterYaw);
		const double Excess = Offset - FMath::Clamp(Offset, -Limit, Limit);
		return Yaw - FMath::Clamp(Excess, -MaxStep, MaxStep);
	}

	double GetItemHitSpeed(const FVector& ItemVelocity, const FVector& NormalImpulse, double ItemMass, const FVector& CharacterVelocity)
	{
		double Speed = ItemVelocity.Size();
		const double Impulse = NormalImpulse.Size();
		if (ItemMass > UE_SMALL_NUMBER && Impulse > UE_SMALL_NUMBER)
		{
			const double OwnPart = FMath::Abs(FVector::DotProduct(CharacterVelocity, NormalImpulse / Impulse));
			Speed = FMath::Max(Speed, Impulse / ItemMass - OwnPart);
		}
		return Speed;
	}
}
