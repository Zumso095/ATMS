#pragma once

#include "CoreMinimal.h"
#include "AI/LomAIHabitat.h"
#include "Character/LomCharacter.h"
#include "AbilitySystem/LomAbilitySet.h"
#include "LomAICharacter.generated.h"

class ULomAIVoiceComponent;
class ULomIdleActivityComponent;

/** GAS and movement come from the project's character. Species own their reactions. */
UCLASS(Blueprintable)
class LOMCHARACTERSYSTEM_API ALomAICharacter : public ALomCharacter
{
	GENERATED_BODY()
public:
	ALomAICharacter();

	// Server-owned spawn data survives controller changes.
	FLomAIHabitatData HabitatData;
	virtual void PostInitializeComponents() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<ULomAIVoiceComponent> Voice;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<ULomIdleActivityComponent> Activities;

	UFUNCTION(BlueprintPure, Category="AI|Behavior")
	FGameplayTag GetBehaviorState() const { return BehaviorState; }

	uint32 EnterBehavior(FGameplayTag State);
	void ExitBehavior(uint32 Token);
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="AI|Abilities")
	TObjectPtr<ULomAbilitySet> AbilitySet;

	/** Opt in only for species that react to direct item impacts. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="AI|Impacts")
	bool bReactToThrownItems = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="AI|Impacts", meta=(EditCondition="bReactToThrownItems", ClampMin="0", Units="cm/s"))
	float MinimumImpactSpeed = 100.f;

protected:
	/** Native species preserve the serialized component names. BP species may supply their own templates. */
	void CreateAIComponents();
	virtual void VoicePulse() {}
	virtual void PlayerContact(APawn* Player) {}

	/** Confirmed server contact. The species decides how to report it to its controller. */
	UFUNCTION(BlueprintNativeEvent, BlueprintAuthorityOnly, Category="AI|Impacts")
	void OnThrownItemImpact(AActor* Item, FVector ImpactPoint);
	virtual void OnThrownItemImpact_Implementation(AActor* Item, FVector ImpactPoint) {}

private:
	// One light pickup can touch several bones on consecutive physics steps.
	TMap<TWeakObjectPtr<AActor>, double> RecentProbeHits;
	UFUNCTION()
	void HandleContact(UPrimitiveComponent* Body, AActor* Other, UPrimitiveComponent* Part, FVector Impulse, const FHitResult& Hit);

	UPROPERTY(Replicated)
	FGameplayTag BehaviorState;

	uint32 BehaviorGeneration = 0;
	FLomAbilitySetGrantedHandles GrantedAbilities;

	UFUNCTION()
	void HandleVoice();
};
