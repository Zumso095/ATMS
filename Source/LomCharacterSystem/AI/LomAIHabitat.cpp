#include "AI/LomAIHabitat.h"
#include "AI/LomAICharacter.h"

#include "AIController.h"
#include "Components/BoxComponent.h"
#include "Components/SplineComponent.h"
#include "GameFramework/Pawn.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

ALomAIHabitat::ALomAIHabitat()
{
	Bounds = CreateDefaultSubobject<UBoxComponent>(TEXT("HabitatBounds"));
	SetRootComponent(Bounds);
	Bounds->InitBoxExtent(FVector(650., 650., 250.));
	Bounds->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Bounds->SetGenerateOverlapEvents(false);
	Bounds->SetCanEverAffectNavigation(false);
	Bounds->ShapeColor = FColor(45, 215, 145);
	Bounds->SetHiddenInGame(true);
}

bool ALomAIHabitat::NextPatrolPoint(const FVector& Feet, FLomPatrolProgress& Progress, FVector& Goal) const
{
	auto* Path = IsValid(PatrolSpline) ? PatrolSpline->FindComponentByClass<USplineComponent>() : nullptr;
	if (!IsValid(Path) || Path->GetNumberOfSplinePoints() < 2) return false;
	const float Length = Path->GetSplineLength();
	if (!FMath::IsFinite(Length) || Length < 100.f) return false;
	if (Progress.Path.Get() != Path)
	{
		Progress.Path = Path;
		Progress.Distance = Path->GetDistanceAlongSplineAtSplineInputKey(Path->FindInputKeyClosestToWorldLocation(Feet));
		Progress.bForward = true;
	}
	else
	{
		const bool bLoop = Path->IsClosedLoop();
		const float Step = FMath::Min(FMath::Max(PatrolStep, 100.f), bLoop ? Length / 3.f : Length);
		if (bLoop)
		{
			Progress.Distance = FMath::Fmod(Progress.Distance + Step, Length);
		}
		else
		{
			if (Progress.Distance >= Length) Progress.bForward = false;
			else if (Progress.Distance <= 0.f) Progress.bForward = true;
			Progress.Distance = FMath::Clamp(Progress.Distance + (Progress.bForward ? Step : -Step), 0.f, Length);
		}
	}
	Goal = Path->GetLocationAtDistanceAlongSpline(Progress.Distance, ESplineCoordinateSpace::World);
	return !Goal.ContainsNaN();
}

FVector ALomAIHabitat::ToWorldPoint(const FVector& LocalPoint) const
{
	return Bounds->GetComponentTransform().TransformPosition(LocalPoint);
}

float ALomAIHabitat::ResolvePatrolRadius(float DefaultRadius) const
{
	return PatrolRadius > 0.f ? PatrolRadius : DefaultRadius;
}

bool ALomAIHabitat::Contains(const FVector& Point) const
{
	const FVector Local = Bounds->GetComponentTransform().InverseTransformPosition(Point);
	const FVector Extent = Bounds->GetUnscaledBoxExtent();
	return FMath::Abs(Local.X) <= Extent.X && FMath::Abs(Local.Y) <= Extent.Y && FMath::Abs(Local.Z) <= Extent.Z;
}

FVector ALomAIHabitat::Sample(int32 Attempt, int32 FirstAnchor) const
{
	const FTransform& Transform = Bounds->GetComponentTransform();
	if (Attempt < FMath::Min(IdlePoints.Num(), 3))
	{
		return Transform.TransformPosition(IdlePoints[(FirstAnchor + Attempt) % IdlePoints.Num()]);
	}
	const FVector Extent = Bounds->GetUnscaledBoxExtent();
	const FVector Local(FMath::FRandRange(-0.85, 0.85) * Extent.X, FMath::FRandRange(-0.85, 0.85) * Extent.Y, 0.);
	return Transform.TransformPosition(Local);
}

const FLomAIHabitatData* FLomAIHabitatData::Find(const APawn* Pawn)
{
	const auto* Animal = IsValid(Pawn) ? Cast<ALomAICharacter>(Pawn) : nullptr;
	return Animal && Animal->HabitatData.bConfigured ? &Animal->HabitatData : nullptr;
}

bool FLomAIHabitatData::Contains(const FVector& Point) const
{
	if (const ALomAIHabitat* Habitat = Zone.Get())
	{
		return Habitat->Contains(Point);
	}
	return FVector::DistSquared(Point, SpawnPoint) <= FMath::Square(double(SpawnRadius));
}

bool FLomAIHabitatData::FindGoal(AAIController& AI, bool bWandering, FVector& OutGoal, bool bPreferAnchors) const
{
	const APawn* Pawn = AI.GetPawn();
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(AI.GetWorld());
	if (!Pawn || !Nav || Find(Pawn) != this)
	{
		return false;
	}
	const ALomAIHabitat* Habitat = Zone.Get();
	const int32 First = Habitat && !Habitat->IdlePoints.IsEmpty() ? FMath::RandHelper(Habitat->IdlePoints.Num()) : 0;
	const FVector Offset = Pawn->GetActorLocation() - Pawn->GetNavAgentLocation();
	const FVector Center = Habitat ? Habitat->Bounds->GetComponentLocation() : SpawnPoint;
	const double Height = Habitat ? Habitat->Bounds->GetScaledBoxExtent().Z : SpawnRadius;
	const FVector Extent(90., 90., FMath::Max(150., Height + FMath::Abs(Offset.Z)));
	const FNavAgentProperties& Agent = Pawn->GetNavAgentPropertiesRef();
	constexpr int32 MaxSamples = 8;
	int32 RouteBudget = 2;
	for (int32 Attempt = 0; Attempt < MaxSamples; ++Attempt)
	{
		FVector Sample = Center;
		if (Attempt != MaxSamples - 1)
		{
			if (Habitat)
			{
				// Always try free space after a rejected anchor, even with several disconnected anchors.
				const bool bUseAnchor = bPreferAnchors && (!bWandering || Attempt == 0);
				Sample = Habitat->Sample(bUseAnchor ? Attempt : Attempt + 3, First);
			}
			else
			{
				const FVector2D XY = FMath::RandPointInCircle(SpawnRadius * 0.8f);
				Sample += FVector(XY, 0.);
			}
		}
		FNavLocation Projected;
		if (!Contains(Sample) || !Nav->ProjectPointToNavigation(Sample, Projected, Extent, &Agent)
			|| !Contains(Projected.Location + Offset))
		{
			continue;
		}
		if (bWandering)
		{
			if (FVector::DistSquared2D(Pawn->GetNavAgentLocation(), Projected.Location) < FMath::Square(45.))
			{
				continue;
			}
			// Both shapes are convex. Reject an idle route that would detour outside the zone.
			UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
				&AI, Pawn->GetNavAgentLocation(), Projected.Location, &AI);
			if (!Path || !Path->IsValid() || Path->IsPartial() || Path->PathPoints.ContainsByPredicate(
				[this, Offset](const FVector& P) { return !Contains(P + Offset); }))
			{
				if (--RouteBudget == 0)
				{
					break;
				}
				continue;
			}
		}
		OutGoal = Projected.Location;
		return true;
	}
	return false;
}

void ULomAIHabitatLibrary::ConfigureHabitat(APawn* Pawn, ALomAIHabitat* Habitat, float HomeRadius, float WalkSpeed, bool bDebug)
{
	if (!IsValid(Pawn) || !Pawn->HasAuthority())
	{
		return;
	}
	auto* Animal = Cast<ALomAICharacter>(Pawn);
	if (!Animal) return;
	auto* Data = &Animal->HabitatData;
	if (!Data->bConfigured)
	{
		Data->SpawnPoint = Pawn->GetActorLocation();
		Data->bConfigured = true;
	}
	// Deferred spawning can assign the zone before possession. A pawn without an
	// explicit override still supplies its own walk speed, fallback radius and debug flag.
	if (IsValid(Habitat) || !Data->Zone.IsValid())
	{
		Data->Zone = Habitat;
	}
	Data->SpawnRadius = FMath::Max(1.f, HomeRadius);
	Data->WalkSpeed = FMath::Max(0.f, WalkSpeed);
	Data->bTrace = bDebug;
}

bool ULomAIHabitatLibrary::IsInHabitat(const APawn* Pawn)
{
	const auto* Data = FLomAIHabitatData::Find(Pawn);
	return Data && Data->Contains(Pawn->GetActorLocation());
}

bool ULomAIHabitatLibrary::FindHabitatWanderPoint(AAIController* Controller, FVector& Point)
{
	Point = FVector::ZeroVector;
	const APawn* Pawn = IsValid(Controller) ? Controller->GetPawn() : nullptr;
	const auto* Data = FLomAIHabitatData::Find(Pawn);
	return Data && Pawn->HasAuthority() && Data->FindGoal(*Controller, true, Point);
}
