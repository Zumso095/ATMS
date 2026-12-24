#pragma once

#include "CoreMinimal.h"
#include "Engine/LatentActionManager.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LomJellyMissionLibrary.generated.h"

/** Mission startup waits for the GameFeature component in the current world, including late joins. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomJellyMissionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category="Jelly|Missions",
		meta=(Latent, LatentInfo="LatentInfo", DefaultToSelf="Starter"))
	static void WaitForJellyMission(AActor* Starter, bool bForHUD, FLatentActionInfo LatentInfo);
};
