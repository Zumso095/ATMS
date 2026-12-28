#include "TaggedSpawnZone.h"
#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "TaggedSpawnValidationSettings.h"
#endif

ATaggedSpawnZone::ATaggedSpawnZone()
{
	PrimaryActorTick.bCanEverTick = false;
	SetReplicates(false);
	SetActorEnableCollision(false);
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	BoundsBox = CreateDefaultSubobject<UBoxComponent>(TEXT("BoundsBox"));
	BoundsBox->SetupAttachment(GetRootComponent());
	BoundsBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BoundsBox->SetGenerateOverlapEvents(false);
	BoundsBox->SetCanEverAffectNavigation(false);
}

#if WITH_EDITOR
EDataValidationResult ATaggedSpawnZone::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult Result = Super::IsDataValid(Context);
	if (IsTemplate()) return Result;
	const FString Error = GetDefault<UTaggedSpawnValidationSettings>()->CheckZoneTags(Zone);
	if (!Error.IsEmpty())
	{
		Context.AddError(FText::FromString(FString::Printf(TEXT("%s (%s): %s"),
			*GetActorNameOrLabel(), *Zone.ZoneID.ToString(), *Error)));
		return EDataValidationResult::Invalid;
	}
	return Result;
}
#endif

bool ATaggedSpawnZone::ContainsLocation(FVector Location) const
{
	TInlineComponentArray<UBoxComponent*> Boxes(this);
	for (const UBoxComponent* Box : Boxes)
	{
		const FTransform& Transform = Box->GetComponentTransform();
		if (Transform.GetScale3D().GetAbsMin() <= UE_SMALL_NUMBER)
		{
			continue;
		}
		const FVector Local = Transform.InverseTransformPosition(Location).GetAbs();
		const FVector Extent = Box->GetUnscaledBoxExtent();
		if (Local.X <= Extent.X && Local.Y <= Extent.Y && Local.Z <= Extent.Z)
		{
			return true;
		}
	}
	return false;
}
