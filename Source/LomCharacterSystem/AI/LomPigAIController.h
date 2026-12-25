#pragma once

#include "CoreMinimal.h"
#include "AI/LomAIController.h"
#include "LomPigAIController.generated.h"

class ALomPigCharacter;

UENUM(BlueprintType)
enum class ELomPigPhase : uint8 { Idle, Guard, Agitated, Escape };

struct FLomPigStimuli
{
	TArray<double> Sounds;
	double LastImpact = -100.;
	int32 Impacts = 0;
	bool Hear(double Now, float Window);
	bool ReactToNoise(double Now, float Window, ELomPigPhase Listener, bool bIgnoreSnort, bool bNearbyThreat);
	bool Hit(double Now, float Window, int32 Limit);
};

UCLASS()
class LOMCHARACTERSYSTEM_API ALomPigAIController : public ALomAIController
{
	GENERATED_BODY()
public:
	ALomPigAIController();
	virtual void PrepareBehavior_Implementation(APawn* InPawn) override;
	virtual void OnUnPossess() override;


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
	void InitializeSenses();
	UFUNCTION(BlueprintImplementableEvent, Category="Pig")
	void UpdatePigAggro(AActor* Target);
	UFUNCTION(BlueprintImplementableEvent, Category="Pig")
	void ResetPigAggro();

	virtual float GetGuardRadius() const override;
	AActor* ObserveThreat();
	friend struct FLomStateTreeTask_PigPhase;
	friend struct FLomStateTreeTask_PigIdle;
	friend struct FLomStateTreeTask_PigGuard;
	friend struct FLomStateTreeTask_PigAgitated;
	friend struct FLomStateTreeTask_PigEscape;
	bool HasSevereThreat() const { return bSevereThreat; }

private:
	virtual void OnControlChanged(bool bNowBlocked) override;
	UPROPERTY(Transient)
	TObjectPtr<ALomPigCharacter> Pig;
	FLomPigStimuli Stimuli;
	TSet<TWeakObjectPtr<AActor>> Predators;
	TWeakObjectPtr<AActor> LastContact;
	double LastContactAt = -100.;
	double LastProximity = -100.;
	double LastDanger = -100.;
	double LastNoise = -100.;
	FVector LastSound = FVector::ZeroVector;
	TWeakObjectPtr<AActor> LastEmitter;
	TWeakObjectPtr<AActor> NearbyThreat;
	bool IsPredator(const AActor* Source) const;
	bool bSevereThreat = false;
	void RecordDanger(FVector Location);
	void RecordProximity(FVector Location);
};
