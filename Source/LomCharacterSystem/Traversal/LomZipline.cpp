#include "Traversal/LomZipline.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"

ALomZipline::ALomZipline()
{
	ViewYawLimit = 0.f;
	bPutGadgetAway = true;
	RopeMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("RopeMesh"));
	RopeMesh->SetupAttachment(RootComponent);
	RopeMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	RopeMesh->SetCanEverAffectNavigation(false);
	InteractionBox->SetBoxExtent(FVector(40.));
}

void ALomZipline::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	const UStaticMesh* Mesh = RopeMesh->GetStaticMesh();
	const FVector Size = Mesh ? Mesh->GetBoundingBox().GetSize() : FVector::ZeroVector;
	if (Size.GetMin() > UE_KINDA_SMALL_NUMBER && !EndPoint.IsNearlyZero())
	{
		RopeMesh->SetRelativeTransform(FTransform(
			FRotationMatrix::MakeFromZ(EndPoint).ToQuat(),
			EndPoint * 0.5,
			FVector(RopeThickness / Size.X, RopeThickness / Size.Y, EndPoint.Size() / Size.Z)));
	}
}

FLomZiplineRail ALomZipline::GetRail() const
{
	const FVector Line = GetActorTransform().TransformPosition(EndPoint) - GetActorLocation();
	FLomZiplineRail Rail;
	Rail.Start = GetActorLocation() - FVector::UpVector * HangOffset;
	Rail.Direction = Line.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	Rail.Length = Line.Size();
	return Rail;
}

bool ALomZipline::IsUsable() const
{
	const FLomZiplineRail Rail = GetRail();
	return Rail.Length > 1. && Rail.Direction.Z < 0.;
}

bool ALomZipline::IsInReach(const ACharacter& Character) const
{
	return FVector::DistSquared(Character.GetActorLocation(), GetRail().Start) <= FMath::Square(Reach) || CanCatch(Character);
}

bool ALomZipline::CanCatch(const ACharacter& Character) const
{
	// Too close to B there is nothing left to ride.
	constexpr double MinRide = 100.;
	const FVector Location = Character.GetActorLocation();
	const FLomZiplineRail Rail = GetRail();
	const double Along = Rail.GetAlong(Location);
	if (RopeReach <= 0.f || !IsUsable() || !Character.GetCharacterMovement()->IsFalling() || Along < 0. || Along > Rail.Length - MinRide)
	{
		return false;
	}
	// The server sees a remote player a little earlier on its fall than the player did.
	const double Slack = Character.HasAuthority() && !Character.IsLocallyControlled() ? 60. : 0.;
	const FVector ToPath = Rail.Start + Rail.Direction * Along - Location;
	return ToPath.Size2D() <= RopeReach + Slack && ToPath.Z <= RopeReach + Slack && ToPath.Z >= -HangOffset - Slack;
}

double ALomZipline::GetAlong(const ACharacter& Character) const
{
	return GetRail().GetAlong(Character.GetActorLocation());
}

double ALomZipline::GetMinGap(const ACharacter& Character) const
{
	const UCapsuleComponent* Capsule = Character.GetCapsuleComponent();
	// On a steep rope riders hang one above another, so the capsule height matters as well.
	const FVector Direction = GetRail().Direction;
	return FMath::Lerp(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight(), FMath::Abs(Direction.Z)) * 2. + 10.;
}

FRotator ALomZipline::GetFacing() const
{
	return FRotator(0., GetRail().Direction.Rotation().Yaw, 0.);
}
