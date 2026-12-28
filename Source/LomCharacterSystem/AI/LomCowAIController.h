#pragma once

#include "CoreMinimal.h"
#include "AI/LomAIController.h"
#include "LomCowAIController.generated.h"


UCLASS()
class LOMCHARACTERSYSTEM_API ALomCowAIController : public ALomAIController
{
	GENERATED_BODY()
public:
	ALomCowAIController();
	virtual void PrepareBehavior_Implementation(APawn* InPawn) override;

	UPROPERTY(EditDefaultsOnly, Category="Cow", meta=(ClampMin="0.1", Units="s"))
	float CalmSeconds = 7.f;

	UPROPERTY(EditDefaultsOnly, Category="Cow", meta=(ClampMin="0", Units="s"))
	float ReturnDelay = 2.f;

	UPROPERTY(EditDefaultsOnly, Category="Cow", meta=(ClampMin="1", Units="cm"))
	float ConcernRadius = 400.f;

	virtual float GetGuardRadius() const override { return ConcernRadius; }

	UFUNCTION(BlueprintImplementableEvent, Category="Cow")
	void InitializeSenses();

	/** Direct impacts and the shared concern threshold both enter the same StateTree reaction. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Cow")
	void Disturb(AActor* Source, FVector Location);

	double LastImpact = -DBL_MAX;
	/** Time of the most recent visible occupant in the concern zone, supplied by the manager. */
	UPROPERTY(Transient, BlueprintReadWrite, Category="Cow")
	double LastOccupiedAt = -DBL_MAX;
	friend struct FLomStateTreeTask_CowAgitated;
};
