#pragma once

#include "CoreMinimal.h"
#include "NavAreas/NavArea.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "LomAnimalNavigation.generated.h"

/** Assign to a NavModifierVolume covering an indoor space. Other agents can still traverse it. */
UCLASS(meta=(DisplayName="Lom Indoor"))
class LOMCHARACTERSYSTEM_API ULomNavAreaIndoor : public UNavArea
{
	GENERATED_BODY()
public:
	ULomNavAreaIndoor();
};

UCLASS()
class LOMCHARACTERSYSTEM_API ULomOutdoorAnimalFilter : public UNavigationQueryFilter
{
	GENERATED_BODY()
public:
	ULomOutdoorAnimalFilter();
};
