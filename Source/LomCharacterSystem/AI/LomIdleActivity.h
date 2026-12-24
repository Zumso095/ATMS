#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "SmartObjectDefinition.h"
#include "LomIdleActivity.generated.h"

class UAnimSequence;
class USkeleton;
class UAnimMontage;
class UAnimInstance;
class UMotionWarpingComponent;

UENUM(BlueprintType)
enum class ELomActivityEnd : uint8
{
	Duration,
	MontageCompleted,
	ExternalEvent
};

enum class ELomActivityResult : uint8 { Running, Succeeded, Failed };

/** One entry per participant skeleton. The owning activity controls its lifetime. */
USTRUCT(BlueprintType)
struct LOMCHARACTERSYSTEM_API FLomActivityClip
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Animation")
	TObjectPtr<UAnimSequence> Sequence = nullptr;

	/** Authored montage takes precedence. Sequences play as dynamic montages in DefaultSlot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Animation")
	TObjectPtr<UAnimMontage> Montage = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Animation", meta=(ClampMin="0.01"))
	float PlayRate = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Animation")
	bool bLoop = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Animation", meta=(ClampMin="0", Units="s"))
	float BlendIn = 0.15f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Animation", meta=(ClampMin="0", Units="s"))
	float BlendOut = 0.15f;

	static const FLomActivityClip* FindForSkeleton(TConstArrayView<FLomActivityClip> Clips, const USkeleton* Skeleton);
	float Position(double Elapsed) const;
	float Length() const;
};

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomActivityPlayback
{
	GENERATED_BODY()

	UPROPERTY()
	FLomActivityClip Clip;

	UPROPERTY()
	double StartTime = 0.;

	UPROPERTY()
	uint32 Generation = 0;

	UPROPERTY()
	FName WarpName;

	UPROPERTY()
	FTransform WarpTransform = FTransform::Identity;
};

/** Load legacy definitions during migration. New slots use GameplayInteractions. */
UCLASS(HideDropdown, BlueprintType, EditInlineNew, DefaultToInstanced, meta=(DisplayName="Legacy Idle Activity"))
class LOMCHARACTERSYSTEM_API ULomIdleBehaviorDefinition : public USmartObjectBehaviorDefinition
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Idle", meta=(Categories="Jelly.AI.Idle"))
	FGameplayTag Activity;
};

USTRUCT(BlueprintType)
struct LOMCHARACTERSYSTEM_API FLomIdleOption
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Idle", meta=(Categories="Jelly.AI.Idle"))
	FGameplayTag Activity;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Idle", meta=(TitleProperty="Sequence"))
	TArray<FLomActivityClip> Animations;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Idle")
	ELomActivityEnd Completion = ELomActivityEnd::Duration;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Idle", meta=(ClampMin="0.1", Units="s", EditCondition="Completion != ELomActivityEnd::Duration"))
	float Timeout = 15.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Idle", meta=(ClampMin="0"))
	float Weight = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Idle", meta=(ClampMin="0.1", Units="s"))
	float MinSeconds = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Idle", meta=(ClampMin="0.1", Units="s"))
	float MaxSeconds = 3.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Idle", meta=(ClampMin="0", Units="s"))
	float Cooldown = 6.f;

	UPROPERTY()
	bool bUseSmartObject_DEPRECATED = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FLomIdleActivityChanged, FGameplayTag, Previous, FGameplayTag, Current);

/** Only the visible action and matched clip replicate. Reservations and cooldowns stay on the server. */
UCLASS(ClassGroup=(AI), meta=(BlueprintSpawnableComponent))
class LOMCHARACTERSYSTEM_API ULomIdleActivityComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	ULomIdleActivityComponent();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(BlueprintAssignable, Category="AI|Idle")
	FLomIdleActivityChanged OnActivityChanged;

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing=OnRep_Activity, Category="AI|Idle")
	FGameplayTag CurrentActivity;

	UFUNCTION(BlueprintPure, Category="AI|Idle")
	static FGameplayTag GetIdleActivity(const AActor* Actor);

	bool CanUse(const FLomIdleOption& Option, double Now) const;
	void DelayActivity(FGameplayTag Activity, double Until);
	uint32 BeginActivity(const FLomIdleOption& Option, double Now);
	uint32 ShowActivity(FGameplayTag Activity, TConstArrayView<FLomActivityClip> Animations = {},
		ELomActivityEnd Completion = ELomActivityEnd::Duration, FName WarpName = NAME_None);
	ELomActivityResult Poll(uint32 Token, float Remaining) const;
	TOptional<FTransform> InteractionTarget;
	float ExitBlend = 0.f;

	UFUNCTION(BlueprintPure, Category="AI|Idle")
	int64 GetActivityToken() const { return CurrentActivity.IsValid() ? Generation : 0; }

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Idle")
	bool CompleteActivity(int64 Token, bool bSuccess = true);

	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	const FLomActivityPlayback& GetPlayback() const { return Playback; }
	static double AnimationTime(const UWorld* World);
	double NextInteractionTime = 0.;
	FGameplayTag LastChoice;
	void StopActivity(uint32 Token);
#if WITH_GAMEPLAY_DEBUGGER
	FSmartObjectSlotHandle DebugSlot;
	float DebugRemaining = -1.f;
	bool bDebugApproaching = false;
#endif

private:
	UPROPERTY(ReplicatedUsing=OnRep_Playback)
	FLomActivityPlayback Playback;

	UFUNCTION()
	void OnRep_Playback();

	void StopPlayback();
	void MontageEnded(UAnimMontage* Montage, bool bInterrupted, uint32 Token);
	TWeakObjectPtr<UAnimInstance> PlayingInstance;
	TWeakObjectPtr<UAnimMontage> PlayingMontage;
	TWeakObjectPtr<UMotionWarpingComponent> WarpComponent;
	FName ActiveWarp;
	float StopBlend = 0.f;
	ELomActivityEnd EndMode = ELomActivityEnd::Duration;
	ELomActivityResult Result = ELomActivityResult::Running;

	UFUNCTION()
	void OnRep_Activity(FGameplayTag Previous);

	TMap<FGameplayTag, double> ReadyAt;
	uint32 Generation = 0;
};
