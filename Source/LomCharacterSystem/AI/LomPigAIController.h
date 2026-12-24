#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "LomPigAIController.generated.h"

class UStateTreeAIComponent;
class UStateTree;
class ALomPigCharacter;

UENUM(BlueprintType)
enum class ELomPigPhase : uint8 { Idle, Guard, Agitated, Escape };

struct FLomPigStimuli
{
	TArray<double> Sounds;
	double LastImpact = -100.;
	int32 Impacts = 0;
	bool Hear(double Now, float Window);
	bool Hit(double Now, float Window, int32 Limit);
};

UCLASS()
class LOMCHARACTERSYSTEM_API ALomPigAIController : public AAIController
{
	GENERATED_BODY()
public:
	ALomPigAIController();
	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Pig")
	TObjectPtr<UStateTree> BehaviorTreeAsset;

	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions", meta=(ClampMin="0.2"))
	float GuardSeconds = 4.f;
	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions", meta=(ClampMin="0.2"))
	float AgitatedSeconds = 2.5f;
	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions", meta=(ClampMin="0.2"))
	float EscapeSeconds = 5.f;
	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions", meta=(ClampMin="0"))
	float ReturnDelay = 2.f;
	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions", meta=(ClampMin="0.2"))
	float SoundWindow = 4.f;
	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions", meta=(ClampMin="2"))
	int32 ImpactsToFlee = 3;
	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions")
	float CloseDistance = 135.f;
	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions")
	TArray<FName> PredatorTags = {TEXT("Cat"), TEXT("Dog"), TEXT("Jelly.AI.Cat"), TEXT("Jelly.AI.Dog")};
	UPROPERTY(EditDefaultsOnly, Category="Pig|Reactions")
	TArray<FName> HostileTags = {TEXT("Hostile"), TEXT("Jelly.AI.Hostile")};
	UPROPERTY(BlueprintReadOnly, Category="Pig")
	ELomPigPhase Phase = ELomPigPhase::Idle;

	UFUNCTION(BlueprintCallable, Category="Pig")
	void DirectStimulus(AActor* Source, FVector Location);
	UFUNCTION(BlueprintCallable, Category="Pig")
	void NearbyStimulus(FVector Location);
	UFUNCTION(BlueprintCallable, Category="Pig")
	void FilteredNoise(AActor* Source, FVector Location);
	UFUNCTION(BlueprintCallable, Category="Pig")
	void FilteredSight(AActor* Source, bool bVisible);
	UFUNCTION(BlueprintCallable, Category="Pig")
	void AggroReached(AActor* Source, FVector Location);
	UFUNCTION(BlueprintImplementableEvent, Category="Pig")
	void InitializeSenses(ALomPigCharacter* Animal);
	UFUNCTION(BlueprintImplementableEvent, Category="Pig")
	void UpdatePigAggro(AActor* Target, float Elapsed);
	UFUNCTION(BlueprintImplementableEvent, Category="Pig")
	void ResetPigAggro();

	FVector Threat = FVector::ZeroVector;
	double ResumeAt = 0.;
	bool bRetreat = false;
	bool NeedsReturn() const;
	void FinishRetreat();

private:
	UPROPERTY(Transient)
	TObjectPtr<UStateTreeAIComponent> Tree;
	UPROPERTY(Transient)
	TObjectPtr<ALomPigCharacter> Pig;
	FTimerHandle CheckTimer;
	FLomPigStimuli Stimuli;
	TSet<TWeakObjectPtr<AActor>> Predators;
	TWeakObjectPtr<AActor> LastContact;
	double LastContactAt = -100.;
	double Until = 0.;
	double StepAt = 0.;
	double LastNoise = -100.;
	FVector LastSound = FVector::ZeroVector;
	TWeakObjectPtr<AActor> LastEmitter;
	bool bInsideClose = false;
	bool IsPredator(const AActor* Source) const;
	void Change(ELomPigPhase Next, FVector Location);
	void Signal(FName Tag);
	void CheckSurroundings();
};
