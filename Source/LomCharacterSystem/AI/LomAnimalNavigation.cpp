#include "AI/LomAnimalNavigation.h"

ULomNavAreaIndoor::ULomNavAreaIndoor()
{
	DrawColor = FColor(164, 84, 216);
}

ULomOutdoorAnimalFilter::ULomOutdoorAnimalFilter()
{
	AddExcludedArea(ULomNavAreaIndoor::StaticClass());
}
