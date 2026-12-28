#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LomAIStimulusLibrary.generated.h"

class UPrimitiveComponent;
class APawn;

/** Per-manager, shared by all players in the animal's radius. Combat scores stay per target. */
USTRUCT(BlueprintType)
struct LOMCHARACTERSYSTEM_API FLomAnimalConcern
{
	GENERATED_BODY()

	/** Zero uses the controller's guard radius. */
	UPROPERTY(EditAnywhere, Category="Concern", meta=(ClampMin="0", Units="cm"))
	float Radius = 0.f;

	/** Seconds of continuous movement by one player at the outer edge to reach full concern. */
	UPROPERTY(EditAnywhere, Category="Concern", meta=(ClampMin="0.1", Units="s"))
	float WalkSeconds = 12.f;

	UPROPERTY(EditAnywhere, Category="Concern", meta=(ClampMin="1"))
	float SprintMultiplier = 3.f;

	UPROPERTY(EditAnywhere, Category="Concern", meta=(ClampMin="0"))
	float CarryPerSecond = .1f;

	UPROPERTY(EditAnywhere, Category="Concern", meta=(ClampMin="0", ClampMax="1"))
	float RevealBoost = .5f;

	UPROPERTY(EditAnywhere, Category="Concern", meta=(ClampMin="0", ClampMax="1"))
	float ThrowBoost = .25f;

	UPROPERTY(EditAnywhere, Category="Concern", meta=(ClampMin="0.1", Units="s"))
	float CooldownSeconds = 6.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="Concern")
	float Level = 0.f;

	TWeakObjectPtr<APawn> Observer;
	TSet<TWeakObjectPtr<APawn>> HiddenInRange;
	TWeakObjectPtr<AActor> LastItem;
	FVector ItemLocation = FVector::ZeroVector;
	double LastItemAt = -DBL_MAX;
	float PendingThrows = 0.f;
	double LastSample = -1.;

	float Contribution(float Proximity, bool bMoving, bool bSprinting, bool bCarrying, bool bRevealed, float Seconds) const;
	bool Advance(float Gain, bool bOccupied, float Seconds);
	void Reset();
};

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

	/** Sight policy only. A hidden player can still be heard or make physical contact. */
	UFUNCTION(BlueprintPure, Category="AI|Stimuli")
	static bool IsInvisibleTo(AActor* Observer, AActor* Target);

	/** Called only by the neutral mode of the existing aggro manager. Returns the threshold edge. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Aggro")
	static bool UpdateAnimalConcern(AActor* Observer, UPARAM(ref) FLomAnimalConcern& Concern,
		AActor*& Source, FVector& Location, bool& bOccupied);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Aggro")
	static void ResetAnimalConcern(UPARAM(ref) FLomAnimalConcern& Concern);

	/** One impulse per nearby item impact accepted by SensoryFilter. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Aggro")
	static void ReportAnimalThrow(UPARAM(ref) FLomAnimalConcern& Concern, AActor* Item, FVector Location);

	/** The manager owns visibility, history, decay and all tuning values. */
	UFUNCTION(BlueprintPure, Category="AI|Aggro")
	static double VisibleAggroRate(AActor* Observer, AActor* Target, double Radius,
		double DistanceWeight, double LookWeight, double SprintWeight, double TelekinesisWeight);

	UFUNCTION(BlueprintPure, Category="AI|Aggro")
	static bool CanTrackTarget(const AActor* Observer, const AActor* Target);
};
