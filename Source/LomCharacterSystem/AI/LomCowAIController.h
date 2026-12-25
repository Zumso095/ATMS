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

	UFUNCTION(BlueprintImplementableEvent, Category="Cow")
	void InitializeSenses();

	/** Server-only direct stimulus. Sight, proximity and hearing never call this on their own. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Cow")
	void Disturb(AActor* Source, FVector Location);

	double LastImpact = -DBL_MAX;
	friend struct FLomStateTreeTask_CowAgitated;
};
