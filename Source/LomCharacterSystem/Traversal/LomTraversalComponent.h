#pragma once

#include "CoreMinimal.h"
#include "ActiveGameplayEffectHandle.h"
#include "Components/ActorComponent.h"
#include "LomTraversalComponent.generated.h"

class ACharacter;
class ALomTraversalTarget;
class ALomZipline;
class UAnimMontage;
class UAnimSequenceBase;
class UFMODAudioComponent;
class UFMODEvent;
class UAbilitySystemComponent;
class UGameplayEffect;
class UHealthAttributeSet;
class UInputAction;
class ULomCharacterMovementComponent;
struct FGameplayEffectSpec;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnTraversalChangedDelegate, ALomTraversalTarget*, NewTarget, ALomTraversalTarget*, OldTarget);

/**
 * Which ladder or zipline the character is on. The server starts and stops it, the movement itself is
 * predicted by ULomCharacterMovementComponent. Handles bans, damage, thrown items and the release key.
 */
UCLASS(Blueprintable, ClassGroup = (Lom), meta = (BlueprintSpawnableComponent))
class LOMCHARACTERSYSTEM_API ULomTraversalComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ULomTraversalComponent();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Any machine: the character itself is able to attach to something now. */
	bool CanStart() const;

	/** Server. */
	bool TryStart(ALomTraversalTarget* NewTarget);

	/** Server: damage, a thrown item or a collision. The character can't attach again until it lands. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Traversal")
	void KnockOff();

	/** Owning player: let go. Goes with the character's moves, so client and server do it at the same point. */
	UFUNCTION(BlueprintCallable, Category = "Traversal")
	void RequestRelease();

	UFUNCTION(BlueprintPure, Category = "Traversal")
	ALomTraversalTarget* GetTarget() const { return Target; }

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** For animation, valid on every machine. */
	UFUNCTION(BlueprintPure, Category = "Traversal")
	bool IsOnLadder() const;

	UFUNCTION(BlueprintPure, Category = "Traversal")
	bool IsOnZipline() const;

	/** Called by the movement component after every mode change. */
	void HandleMovementModeChanged();

	/** Every machine: for sound, animation and HUD. */
	UPROPERTY(BlueprintAssignable, Category = "Traversal")
	FOnTraversalChangedDelegate OnTraversalChanged;

	/** Active while attached: must cancel and block telekinesis, abilities, gadgets and interaction. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal")
	TSubclassOf<UGameplayEffect> TraversalEffect;

	/** Interact action (E). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal")
	TObjectPtr<UInputAction> ReleaseAction;

	/** Ignores the key press that attached the character. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "s"))
	float ReleaseInputDelay = 0.25f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "s"))
	float ReattachDelay = 0.4f;

	/** A physics item arriving at least this fast knocks the character off. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "cm/s"))
	float KnockOffItemSpeed = 400.f;

	/** Looped on the whole body. On a ladder the play rate follows the climb speed, down plays backwards. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal|Animation")
	TObjectPtr<UAnimSequenceBase> LadderAnimation;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal|Animation")
	TObjectPtr<UAnimSequenceBase> ZiplineAnimation;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal|Sound")
	TObjectPtr<UFMODEvent> AttachSound;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal|Sound")
	TObjectPtr<UFMODEvent> ReleaseSound;

	/** Every ClimbSoundStep of the way along a ladder. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal|Sound")
	TObjectPtr<UFMODEvent> ClimbSound;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal|Sound", meta = (ClampMin = "1", Units = "cm"))
	float ClimbSoundStep = 45.f;

	/** During the whole ride. An event that is not a loop is started again when it ends. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Traversal|Sound")
	TObjectPtr<UFMODEvent> SlideSound;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	UFUNCTION()
	void OnRep_Target(ALomTraversalTarget* OldTarget);

	UFUNCTION()
	void OnCapsuleHit(UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent,
		FVector NormalImpulse, const FHitResult& Hit);

	void OnHealthChanged(AActor* Instigator, const FGameplayEffectSpec* Spec, float Magnitude, float OldValue, float NewValue);
	void OnReleaseInput();

	UFUNCTION(Server, Reliable)
	void ServerCatch(ALomZipline* Zipline);

	/** Owning player in the air: the nearest rope to catch, no need to look at it. */
	void UpdateCatchTarget();
	void SetCatchTarget(ALomZipline* NewTarget);

	/** Server: death switches movement off, so a body that died in the air has to be brought down here. */
	void UpdateDeadBody(float DeltaTime);

	void StartCosmetics();
	void UpdateCosmetics(float DeltaTime);
	void StopCosmetics();
	void PlaySound(UFMODEvent* Event) const;
	/** Server: is a fast item about to pass through the character. */
	bool IsHitByItem(float DeltaTime) const;

	void SetTarget(ALomTraversalTarget* NewTarget);
	/** Every machine. */
	void TargetChanged(ALomTraversalTarget* OldTarget);
	void BeginServerState();
	void EndServerState();
	void UpdateInputBinding();
	void UnbindReleaseInput();

	ACharacter* GetCharacter() const;
	ULomCharacterMovementComponent* GetMovement() const;
	UAbilitySystemComponent* GetAbilitySystem() const;

	UPROPERTY(ReplicatedUsing = OnRep_Target)
	TObjectPtr<ALomTraversalTarget> Target;

	FActiveGameplayEffectHandle EffectHandle;
	TWeakObjectPtr<const UHealthAttributeSet> BoundHealth;
	FDelegateHandle HealthHandle;
	TWeakObjectPtr<class UEnhancedInputComponent> BoundInput;
	uint32 InputHandle = 0;
	double StartTime = 0.;
	double EndTime = -1.e6;
	/** Replicated only for the hint of the owning player. */
	UPROPERTY(Replicated)
	bool bKnockedOff = false;
	TWeakObjectPtr<ALomZipline> CatchTarget;
	TWeakObjectPtr<UAnimMontage> ActiveMontage;
	UPROPERTY(Transient)
	TObjectPtr<UFMODAudioComponent> SlideAudio;
	double LastClimbSoundZ = 0.;
	double BodyFallSpeed = 0.;
	bool bBodyLanded = false;
	float SlideCheckTime = 0.f;
	bool bHadHitEvents = false;
	bool bServerStateActive = false;
};
