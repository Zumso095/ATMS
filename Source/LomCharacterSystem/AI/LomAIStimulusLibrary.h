#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LomAIStimulusLibrary.generated.h"

class UPrimitiveComponent;

UCLASS()
class LOMCHARACTERSYSTEM_API ULomAIStimulusLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintPure, Category="AI|Stimuli")
	static bool IsGadgetAction(FGameplayTag Channel);

	/** Also accepts the impulse of an object already slowed by the hit. */
	UFUNCTION(BlueprintPure, Category="AI|Stimuli")
	static bool IsThrownImpact(AActor* Other, UPrimitiveComponent* Part, FVector Impulse, float MinimumSpeed);

	static bool MeetsImpactSpeed(double Speed, double Impulse, double Mass, double Threshold);

	/** The manager owns visibility, history, decay and all tuning values. */
	UFUNCTION(BlueprintPure, Category="AI|Aggro")
	static double VisibleAggroRate(AActor* Observer, AActor* Target, double Radius,
		double DistanceWeight, double LookWeight, double SprintWeight, double TelekinesisWeight);

	UFUNCTION(BlueprintPure, Category="AI|Aggro")
	static bool CanTrackTarget(const AActor* Observer, const AActor* Target);
};
