#pragma once
#include "CoreMinimal.h"
#include "AI/LomAIController.h"
#include "AI/LomAIHabitat.h"
#include "GameplayTagContainer.h"
#include "LomDogAIController.generated.h"

class ALomDogCharacter;
class ALomAIHabitat;
struct FLomDogBid;

UENUM(BlueprintType)
enum class ELomDogMode : uint8 { Calm, Patrol, Investigate, Sniff, Boundary, Pursue, Intercept, Track, Warn, Pounce, Maul, Retreat, Observe };

struct FLomDogContact
{
	double VisibleSince = 0.;
	double LastSeen = 0.;
	double IgnoreUntil = 0.;
	bool bVisible = false;
	bool bConfirmed = false;
	FVector LastPoint = FVector::ZeroVector;
	TArray<FVector> Trail;
};

UCLASS()
class LOMCHARACTERSYSTEM_API ALomDogAIController : public ALomAIController
{
	GENERATED_BODY()
public:
	ALomDogAIController();
	virtual void PrepareBehavior_Implementation(APawn* InPawn) override;
	virtual void OnUnPossess() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	UPROPERTY(BlueprintReadOnly, Category="Dog")
	TObjectPtr<ALomDogCharacter> Dog;
	UPROPERTY(BlueprintReadOnly, Category="Dog")
	ELomDogMode Mode = ELomDogMode::Calm;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float QuietSeconds = 120.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float Confirmation = 1.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s", ClampMin="0"))
	float CrouchedConfirmation = 2.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Senses", meta=(ClampMin="0", Units="cm"))
	float SleepHearingRadius = 550.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Senses", meta=(ClampMin="1"))
	float SleepHearingGain = 2.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Senses", meta=(ClampMin="0", ClampMax="90", Units="deg"))
	float SniffHalfAngle = 32.f;

	/** Applied by SensoryFilter inside the current hearing radius, before its audibility threshold. */
	UFUNCTION(BlueprintPure, Category="Dog|Senses")
	float HearingGain() const { return bSleeping ? FMath::Max(1.f, SleepHearingGain) : 1.f; }

	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float SearchSeconds = 9.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float NoDamageSeconds = 14.f;
	/** Advantage in aggro points for the current lead while its contact remains valid. */
	UPROPERTY(EditDefaultsOnly, Category="Dog|Aggro", meta=(ClampMin="0"))
	float TargetSwitchMargin = 20.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float BoundarySeconds = 6.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float RetreatSeconds = 3.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float SoundWindow = 6.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float ReturnDelay = 3.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float WarningSeconds = 0.65f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Timers", meta=(Units="s"))
	float LungeSeconds = 0.55f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Attack", meta=(Units="cm"))
	float AttackRange = 165.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Attack", meta=(Units="cm"))
	float GrabRange = 115.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Attack")
	bool bResumeChaseAfterRetreat = true;

	UFUNCTION(BlueprintImplementableEvent, Category="Dog")
	void InitializeSenses();
	UFUNCTION(BlueprintImplementableEvent, Category="Dog")
	void ApplyDogSenses(float Sight, float Hearing, float HalfAngle, bool bBlind);
	UFUNCTION(BlueprintImplementableEvent, Category="Dog")
	float AggroScore(AActor* Subject) const;
	UFUNCTION(BlueprintCallable, Category="Dog")
	void SeePlayer(AActor* Subject, bool bSeen);
	UFUNCTION(BlueprintCallable, Category="Dog")
	void HearNoise(AActor* Source, FVector Location, double Audibility = 0.);
	UFUNCTION(BlueprintImplementableEvent, Category="Dog")
	void ReportPlayerNoise(AActor* Source, double Audibility);
	UFUNCTION(BlueprintCallable, Category="Dog")
	void Provoke(AActor* Source, FVector Location, bool bThrown);

	void RefreshSenses(FGameplayTag Activity);
	void CollectBids(int32 Index, TArray<APawn*>& Players, TArray<FLomDogBid>& Bids) const;
	bool CanHold(const AActor* Subject) const;
	void RecordDamage();
	static FName ResolvePack(const ALomDogCharacter& Animal);
	FName GetPackId() const { return PackId; }
	float PatrolRadius() const;
	FVector PatrolCenter() const;
	bool Outdoors(const AActor* Subject) const;
	bool AtPostAlone() const;
	bool Committed() const;
	bool IsHolding() const;
	bool IsInGrabRange() const;
	void CancelBite();
	void UpdateContacts(double Now);
	void Signal(FName Fact) { NotifyBehavior(Fact); }
	void RecordSearch(const FVector& Location, bool bTrack);
	void RecordBoundary(const FVector& Location);
	void ClearTarget();
	void AssignTarget(APawn* Selected, int32 Rank, bool bLead);
	bool DamageWindowExpired(const APawn* Selected, double Now) const;
	static constexpr int32 MaxConsecutiveChoices = 3;
	static bool RotateTarget(int32 Choices, int32 Candidates) { return Choices >= MaxConsecutiveChoices && Candidates > 1; }

	// Facts that outlive a single branch. Routes and movement requests belong to tasks.
	TWeakObjectPtr<ALomAIHabitat> Territory;
	TMap<TWeakObjectPtr<APawn>, FLomDogContact> Contacts;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Dog|Aggro")
	TWeakObjectPtr<APawn> Target;
	TArray<TPair<double, FVector>> RecentNoises;
	TArray<FVector> LostTrail;
	TArray<TWeakObjectPtr<AActor>> Cover;
	FVector SearchOrigin = FVector::ZeroVector;
	FVector InterceptOrigin = FVector::ZeroVector;
	FVector InterceptDirection = FVector::ForwardVector;
	uint32 SearchRevision = 0;
	double QuietAt = 0., DamageDeadline = 0.;
	int32 Position = 0;
	TWeakObjectPtr<const class UHealthAttributeSet> ObservedHealth;
	FDelegateHandle HealthChanged;

private:
	virtual void OnControlChanged(bool bNowBlocked) override;
	void Shutdown();
	void GatherCover();
	FName PackId = NAME_None;
	TWeakObjectPtr<APawn> PreviousChoice;
	TWeakObjectPtr<APawn> RotatedOut;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Dog|Aggro")
	int32 Consecutive = 0;
	TArray<double> Sounds;
	double LastSoundAt = -1000.;
	FVector Anchor = FVector::ZeroVector, SoundPoint = FVector::ZeroVector;
	bool bSleeping = false;
};
