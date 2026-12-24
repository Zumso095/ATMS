#pragma once

#include "CoreMinimal.h"
#include "GameplayAbilitySpec.h"
#include "Telekinesis/LomTelekinesisComponent.h"
#include "LomJellyTKPilot.generated.h"

class UAbilitySystemComponent;
class UInputComponent;
class ULomGameplayAbility_Telekinesis;

/** Uses the pawn's GMD grant for normal world pickups or a single diagnostic target. */
UCLASS(Transient, NotBlueprintable)
class LOMCHARACTERSYSTEM_API ULomJellyTKPilot : public ULomTelekinesisComponent
{
	GENERATED_BODY()

public:
	static bool IsPilotAllowed(const UWorld* World);
	static bool IsWorldEnabled(const UWorld* World);
	AActor* ResolveThrowTarget(AActor* LegacyItem, bool bStart);
	bool ForwardLegacyRotation(FVector2D Axis);
	bool SubmitChargedThrow(AActor* Target, double Impulse, FSimpleDelegate OnThrown);
	void EndThrowCharge() { ChargeGripId = 0; ChargeItem.Reset(); }
	bool Install(ALomTelekinesisBody* Body);
	bool SetTestTarget(ALomTelekinesisBody* Body);
	bool IsWorldInput() const { return bWorldInput; }
	virtual bool UsesWorldTargets() const override { return bWorldInput && !GetPilotBody(); }
	bool HasTargetMode() const;
	void Uninstall();
	virtual ALomTelekinesisBody* GetPilotBody() const override;
	bool OwnsGrant(FGameplayAbilitySpecHandle Handle) const;
	bool TargetsPilot() const;
	bool HasPilotAbility() const;
	ALomTelekinesisBody* GetHeldBody() const { return GetGripBody(); }
	FSimpleMulticastDelegate OnServerGripStarted;
	bool IsPilotAbilityActive() const;
	virtual bool CanGripBody(const ALomTelekinesisBody* Body) const override;
	virtual bool GetWorldAimSettings(float& Range, float& MinDot, float& ExtraRange) const override;
	virtual float GetBreakDistance() const override;
	virtual void OnGripOutOfRange() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	AActor* LegacyPickup() const;

	UFUNCTION(Server, Unreliable)
	void ServerRotateLegacy(AActor* ExpectedItem, FVector2D Axis);

	UAbilitySystemComponent* GetPilotASC() const;
	const FGameplayAbilitySpec* GetPilotSpec() const;
	const ULomGameplayAbility_Telekinesis* GetSettings() const;

	UFUNCTION()
	void RefreshPilotInput();

	UFUNCTION()
	void OnPilotControllerChanged(APawn* Pawn, AController* OldController, AController* NewController);

	void RemovePilotInput();
	void ReleaseGrip();
	void OnThrowPressed();

	uint32 ChargeGripId = 0;
	uint32 LastStartedGrip = 0;
	TWeakObjectPtr<AActor> ChargeItem;

	UPROPERTY(ReplicatedUsing=RefreshPilotInput)
	TObjectPtr<ALomTelekinesisBody> PilotBody;

	UPROPERTY(ReplicatedUsing=RefreshPilotInput)
	bool bWorldInput = false;

	UPROPERTY(Replicated)
	FGameplayAbilitySpecHandle PilotHandle;

	UPROPERTY(Transient)
	TObjectPtr<UInputComponent> PilotInput;

	TWeakObjectPtr<APlayerController> InputController;
};
