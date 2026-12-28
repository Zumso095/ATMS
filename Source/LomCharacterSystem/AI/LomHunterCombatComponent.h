#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GameFramework/GameplayMessageSubsystem.h"
#include "LomHunterCombatComponent.generated.h"

class UFMODEvent;
class UFMODAudioComponent;
class UNiagaraSystem;
class UNiagaraComponent;
class UGameplayAbility;
class AAIController;

// Published on actual impulse, never on charge, vote, release without a throw or physics wake.
USTRUCT(BlueprintType)
struct LOMCHARACTERSYSTEM_API FLomPlayerThrow
{
	GENERATED_BODY()
	UPROPERTY() TObjectPtr<AActor> Item = nullptr;
	UPROPERTY() TObjectPtr<AActor> Source = nullptr;
	FVector Direction = FVector::ZeroVector;
};

UCLASS()
class LOMCHARACTERSYSTEM_API ULomThrowSignals : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Telekinesis")
	static void ReportPlayerThrow(AActor* Source, AActor* Item, FVector Direction);
};

enum class ELomHitZone : uint8 { Lower, Body, Head, Weapon };

// Server data, independent of the animation frame rate and the number of pellets.
struct LOMCHARACTERSYSTEM_API FLomHunterStagger
{
	float Value = 0;
	int32 Rages = 0;
	double LastRage = -DBL_MAX;
	double DecayFrom = 0;
	double NextImpact = 0;
	double NextDeflect = 0;
	double LockoutUntil = 0;
	TArray<double> Recent;

	static float Gain(float Kg, ELomHitZone Zone, int32 Hits, int32 Count, float Difficulty);
	static float Deflection(float Kg);
	void Advance(double Now);
	bool Accept(double Now, float Kg, ELomHitZone Zone, float Difficulty, bool bProtected);
	void EndRage(double Now);
};

UCLASS(ClassGroup=AI, meta=(BlueprintSpawnableComponent))
class LOMCHARACTERSYSTEM_API ULomHunterCombatComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	ULomHunterCombatComponent();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTick) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

	UPROPERTY(EditDefaultsOnly, Category="Hunter") TSubclassOf<UGameplayAbility> ShotAbility;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") TObjectPtr<UFMODEvent> Hurt;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") TObjectPtr<UFMODEvent> Growl;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") TObjectPtr<UFMODEvent> ChaseMusic;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") TObjectPtr<UNiagaraSystem> Anger;
	UPROPERTY(EditDefaultsOnly, Category="Hunter", meta=(ClampMin="0")) float GlobalMult = 1;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") float GroupRadius = 220;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") float EnragedInterval = .7f;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") float Windup = .6f;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") float GuardSeconds = 120;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") float WorkZoneRadius = 4000;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") float TrapInterval = 25;
	UPROPERTY(EditDefaultsOnly, Category="Hunter") float NoDamageSeconds = 15;

	UFUNCTION(BlueprintCallable, Category="Hunter")
	static void ReportSight(AController* Observer, AActor* Player, bool bSeen);
	UFUNCTION(BlueprintPure, Category="Hunter")
	static FVector ShotPoint(AActor* Shooter, AActor* Target);
	UFUNCTION(BlueprintCallable, Category="Hunter")
	static void FireStarted(AActor* Shooter);
	UFUNCTION(BlueprintCallable, Category="Hunter")
	static void DamageDealt(AActor* Shooter, AActor* Victim);
	UFUNCTION(BlueprintPure, Category="Hunter")
	static FRotator PoseOffset(APawn* Pawn, int32 Joint);
	UFUNCTION(BlueprintPure, Category="Hunter")
	static bool HasHunterCombat(AActor* Actor);
	UFUNCTION(BlueprintCallable, Category="Hunter")
	static void Heard(AController* Observer, FVector Point, float Priority);

	void Signal(FName Event) const;
	TArray<AActor*> Visible() const;
	void BeginAim(AActor* Target, double Now, float Duration);
	void ClearAim();
	void Equip(bool bArmed);
	void SetCover(bool bOn);
	void SetRage(bool bOn);
	void SetSenses(float AngleScale, float HearingScale, bool bInstant = false);
	AActor* LookTarget() const;
	void SetLookTarget(AActor* Target);
	void ReplayNoise();
	bool PlayerInZone() const;
	bool IsArmed() const;
	bool IsRaging() const { return bRaging; }
	bool IsShielding() const { return bCover; }
	bool Ready() const { return Meter.Value >= 100; }
	double LastAlert = 0;
	double LastDamage = 0;
	double LastNoise = -DBL_MAX;
	double NextTrap = 0;
	double NoiseScore = -1;
	int32 Noises = 0;
	FVector NoisePoint = FVector::ZeroVector;
	FVector LastSource = FVector::ZeroVector;
	FVector Home = FVector::ZeroVector;
	bool bPlacing = false;
	bool bFastNext = false;
	bool bFighting = false;
	bool bWorking = false;
	bool bFromCalm = false;
	TWeakObjectPtr<AActor> LockedTarget;
	TWeakObjectPtr<AActor> FailedTarget;
	double LockedUntil = 0;

private:
	struct FFlight
	{
		FVector Start, Source, Direction, Previous;
		double At = 0;
		float Speed = 0;
	};
	struct FImpact
	{
		float Kg = 0;
		ELomHitZone Zone = ELomHitZone::Lower;
		FVector Direction, Source;
		double At = 0;
	};
	TMap<TWeakObjectPtr<AActor>, FFlight> Flights;
	TArray<TWeakObjectPtr<AActor>> Seen;
	FLomHunterStagger Meter;
	FGameplayMessageListenerHandle ThrowHandle;
	FImpact Pending;
	FTimerHandle FlushTimer;
	void Thrown(FGameplayTag Channel, const FLomPlayerThrow& Message);
	UFUNCTION() void Contact(UPrimitiveComponent* Body, AActor* Item, UPrimitiveComponent* Part,
		FVector Impulse, const FHitResult& Hit);
	void ResolveImpact();
	void UpdateEffects();
	void Voice(UFMODEvent* Event, float Volume, float Pitch);
	UFUNCTION(NetMulticast, Unreliable) void React(FVector_NetQuantizeNormal Direction, float Strength, bool bMiss);
	UPROPERTY(Replicated) bool bCover = false;
	UPROPERTY(Replicated) bool bRaging = false;
	UPROPERTY(Replicated) uint8 Intensity = 0;
	UPROPERTY(Replicated) TArray<TObjectPtr<APawn>> Listeners;
	UPROPERTY(Transient) TObjectPtr<UFMODAudioComponent> Music;
	UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> Steam;
	TWeakObjectPtr<UPrimitiveComponent> Shotgun;
	TWeakObjectPtr<AController> SensorOwner;
	double BaseAngle = 0, BaseHearing = 0, BaseGain = 0;
	double NextVoice = 0, NextSight = 0, ReactAt = -10;
	double DeflectStart = 0, DeflectEnd = 0;
	float Offset = 0, CoverAlpha = 0, DrawAlpha = 0;
	FVector Kick = FVector::ZeroVector;
	bool bLastArmed = false;
};
