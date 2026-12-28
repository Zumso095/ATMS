#include "TaggedSpawnPoint.h"
#include "TaggedSpawn.h"
#include "TaggedSpawnZone.h"
#include "Components/SceneComponent.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "TaggedSpawnValidationSettings.h"
#endif

ATaggedSpawnPoint::ATaggedSpawnPoint()
{
	PrimaryActorTick.bCanEverTick = false;
	SetReplicates(false);
	SetActorEnableCollision(false);
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void ATaggedSpawnPoint::PostActorCreated()
{
	Super::PostActorCreated();
	if (!IsTemplate() && !PointID.IsValid())
	{
		PointID = FGuid::NewGuid();
	}
}

#if WITH_EDITOR
EDataValidationResult ATaggedSpawnPoint::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult Result = Super::IsDataValid(Context);
	if (IsTemplate() || !Settings.bEnabled) return Result;
	const FString Error = GetDefault<UTaggedSpawnValidationSettings>()->CheckPointTags(Settings);
	if (!Error.IsEmpty())
	{
		Context.AddError(FText::FromString(FString::Printf(TEXT("%s: %s"), *GetActorNameOrLabel(), *Error)));
		return EDataValidationResult::Invalid;
	}
	return Result;
}

void ATaggedSpawnPoint::PostEditImport()
{
	Super::PostEditImport();
	// Editor duplication and paste copy serialized properties, including the original ID.
	if (!IsTemplate())
	{
		PointID = FGuid::NewGuid();
	}
}
#endif

bool ATaggedSpawnPoint::GetSpawnPointData(const TArray<ATaggedSpawnZone*>& Zones, FTaggedSpawnPointData& OutPoint) const
{
	OutPoint = FTaggedSpawnPointData();
	if (!Settings.bEnabled)
	{
		return false;
	}

	const ATaggedSpawnZone* Selected = IsValid(ZoneOverride) ? ZoneOverride.Get() : nullptr;
	if (!Selected)
	{
		for (const ATaggedSpawnZone* Candidate : Zones)
		{
			if (IsValid(Candidate) && Candidate != Selected && Candidate->ContainsLocation(GetActorLocation()))
			{
				if (Selected)
				{
					UE_LOG(LogTaggedSpawn, Warning, TEXT("Skipping %s (%s): overlaps %s and %s. Set ZoneOverride."),
						*GetName(), *PointID.ToString(), *Selected->GetName(), *Candidate->GetName());
					return false;
				}
				Selected = Candidate;
			}
		}
	}
	if (!Selected || Selected->Zone.ZoneID.IsNone())
	{
		UE_LOG(LogTaggedSpawn, Warning, TEXT("Skipping %s (%s): no named zone"), *GetName(), *PointID.ToString());
		return false;
	}
	static_cast<FTaggedSpawnPointSettings&>(OutPoint) = Settings;
	OutPoint.PointID = PointID;
	OutPoint.DebugName = GetActorNameOrLabel();
	OutPoint.ZoneID = Selected->Zone.ZoneID;
	OutPoint.Transform = GetActorTransform();
	return true;
}
