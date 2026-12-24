#include "Telekinesis/LomTKCollision.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"

FVector LomTKCollision::LimitTarget(UStaticMeshComponent* Mesh, const FVector& Anchor, const FVector& Desired)
{
	// Keep a small preload against the obstacle, so a movable door can still open.
	constexpr double PreloadCm = 10.;
	constexpr double SkinCm = 1.;
	const FVector Delta = Desired - Anchor;
	if (Delta.SizeSquared() <= FMath::Square(PreloadCm) || !IsValid(Mesh) || !Mesh->GetWorld())
	{
		return Desired;
	}

	// Sweep the whole oriented beam, including the ends outside the player's sight line.
	// Inset the box slightly so resting on the floor does not mask a jamb hit.
	FVector Min, Max;
	Mesh->GetLocalBounds(Min, Max);
	const FTransform& Pose = Mesh->GetComponentTransform();
	const FVector Center = Pose.TransformPosition((Min + Max) * 0.5);
	const FVector Extent = (Max - Min) * 0.5 * Pose.GetScale3D().GetAbs();
	const FCollisionShape Box = FCollisionShape::MakeBox((Extent - FVector(SkinCm)).ComponentMax(FVector(0.1)));
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(TK01LimitTarget), false, Mesh->GetOwner());
	const FCollisionResponseParams Response(Mesh->GetCollisionResponseToChannels());
	FVector Start = Center;
	FVector Remaining = Delta;
	FVector Result = Desired;
	FVector FirstNormal = FVector::ZeroVector;
	// A downward pull can hit the floor before the jamb. Sweep the remaining slide
	// from the physical contact, keeping the spring preload out of the query.
	for (int32 Pass = 0; Pass < 2 && Remaining.SizeSquared() > FMath::Square(PreloadCm); ++Pass)
	{
		FHitResult Hit;
		if (!Mesh->GetWorld()->SweepSingleByChannel(Hit, Start, Start + Remaining, Pose.GetRotation(),
			Mesh->GetCollisionObjectType(), Box, Query, Response)) break;

		const FVector Normal = Hit.ImpactNormal;
		const double Closing = -FVector::DotProduct(Remaining, Normal);
		if (Closing <= UE_SMALL_NUMBER) break;
		const double FreeTravel = FMath::Max(0., Closing * Hit.Time - SkinCm);
		const double Excess = FMath::Max(0., Closing - FreeTravel - PreloadCm);
		if (Pass == 1)
		{
			// Correct only within the first plane, even at an oblique corner.
			const FVector SlideNormal = FVector::VectorPlaneProject(Normal, FirstNormal);
			const double LengthSq = SlideNormal.SizeSquared();
			if (LengthSq > UE_SMALL_NUMBER) Result += SlideNormal * (Excess / LengthSq);
			break;
		}

		Result += Normal * Excess;
		FirstNormal = Normal;
		const FVector Advance = Remaining * (FreeTravel / Closing);
		Start += Advance;
		Remaining = FVector::VectorPlaneProject(Remaining - Advance, Normal);
	}
	return Result;
}
