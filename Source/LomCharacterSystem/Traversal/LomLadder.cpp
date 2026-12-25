#include "Traversal/LomLadder.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Character.h"

ALomLadder::ALomLadder()
{
	LadderMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LadderMesh"));
	LadderMesh->SetupAttachment(RootComponent);
}

void ALomLadder::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	InteractionBox->SetBoxExtent(FVector(10., Width * 0.5, Height * 0.5));
	InteractionBox->SetRelativeLocation(FVector(0., 0., Height * 0.5));

	if (const UStaticMesh* Mesh = LadderMesh->GetStaticMesh())
	{
		const FBox Bounds = Mesh->GetBoundingBox();
		if (Bounds.GetSize().Z > UE_KINDA_SMALL_NUMBER)
		{
			const double Scale = Height / Bounds.GetSize().Z;
			const FVector Center = Bounds.GetCenter();
			LadderMesh->SetRelativeScale3D(FVector(1., 1., Scale));
			LadderMesh->SetRelativeLocation(FVector(-Center.X, -Center.Y, -Bounds.Min.Z * Scale));
		}
	}
}

FLomLadderRail ALomLadder::GetRail(const ACharacter& Character) const
{
	// A little above the edge, so the capsule does not catch on the platform.
	constexpr double EdgeClearance = 3.;
	const double HalfHeight = Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const FVector Away = GetActorForwardVector().GetSafeNormal2D();

	FLomLadderRail Rail;
	Rail.Base = GetActorLocation() + Away * StandOffset;
	Rail.ExitOffset = -Away * (StandOffset + TopExitDepth);
	Rail.MinAlong = HalfHeight + EdgeClearance;
	Rail.MaxAlong = FMath::Max<double>(Rail.MinAlong, Height + HalfHeight + EdgeClearance);
	return Rail;
}

bool ALomLadder::IsInReach(const ACharacter& Character) const
{
	// From the platform the player comes from behind the ladder, anywhere lower the back side is closed.
	constexpr double PlatformTolerance = 50.;
	const FVector Location = Character.GetActorLocation();
	const double Feet = Location.Z - Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - GetActorLocation().Z;
	const bool bBehind = FVector::DotProduct(Location - GetActorLocation(), GetActorForwardVector().GetSafeNormal2D()) < 0.;
	if (Feet < -MaxBottomHeight || (bBehind && Feet < Height - PlatformTolerance))
	{
		return false;
	}
	return FVector::DistSquared(Location, GetRail(Character).GetClosestPoint(Location)) <= FMath::Square(Reach);
}

double ALomLadder::GetAlong(const ACharacter& Character) const
{
	const FLomLadderRail Rail = GetRail(Character);
	return FMath::Clamp(Rail.GetAlong(Character.GetActorLocation()), Rail.MinAlong, Rail.MaxAlong);
}

double ALomLadder::GetMinGap(const ACharacter& Character) const
{
	return Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 2. + 5.;
}

FRotator ALomLadder::GetFacing() const
{
	return FRotator(0., GetActorRotation().Yaw + 180., 0.).GetNormalized();
}
