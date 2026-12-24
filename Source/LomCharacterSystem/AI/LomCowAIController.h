#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "LomCowAIController.generated.h"

class ALomCowCharacter;
class UStateTreeAIComponent;
class UStateTree;
class ULomAnimalMovementContext;

struct FLomCowReaction
{
	bool bAgitated = false;
	double CalmAt = 0.;

	bool Stimulate(double Now, float Duration);
	bool TryCalm(double Now, bool bTouching);
};

UCLASS()
class LOMCHARACTERSYSTEM_API ALomCowAIController : public AAIController
{
	GENERATED_BODY()
public:
	ALomCowAIController();
	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;
	virtual FPathFollowingRequestResult MoveTo(const FAIMoveRequest& Request, FNavPathSharedPtr* OutPath = nullptr) override;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Cow")
	TObjectPtr<UStateTree> CowTree;

	UPROPERTY(EditDefaultsOnly, Category="Cow", meta=(ClampMin="0.1", Units="s"))
	float CalmSeconds = 7.f;

	UPROPERTY(EditDefaultsOnly, Category="Cow", meta=(ClampMin="0", Units="s"))
	float ReturnDelay = 2.f;

	UFUNCTION(BlueprintImplementableEvent, Category="Cow")
	void InitializeSenses();

	/** Server-only direct stimulus. Sight, proximity and hearing never call this on their own. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Cow")
	void Disturb(AActor* Source, FVector Location);

private:
	UPROPERTY(Transient)
	TObjectPtr<UStateTreeAIComponent> Tree;

	UPROPERTY(VisibleAnywhere, Category="AI")
	TObjectPtr<ULomAnimalMovementContext> Motion;

	FTimerHandle CalmTimer;
	FLomCowReaction Reaction;
	void CheckCalm();
};
