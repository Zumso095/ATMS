#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "LomCowCharacter.generated.h"

class ULomAIVoiceComponent;
class ULomIdleActivityComponent;
class ULomAIBehaviorStateComponent;

UCLASS()
class LOMCHARACTERSYSTEM_API ALomCowCharacter : public ACharacter
{
	GENERATED_BODY()
public:
	ALomCowCharacter();
	virtual void BeginPlay() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<ULomAIVoiceComponent> Voice;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<ULomIdleActivityComponent> Activities;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<ULomAIBehaviorStateComponent> Behavior;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Cow", meta=(ClampMin="1"))
	float WalkSpeed = 85.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Cow", meta=(ClampMin="1", Units="cm"))
	float HomeRadius = 1100.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Cow", meta=(ClampMin="1", Units="cm"))
	float MooRadius = 1500.f;

	UPROPERTY(EditDefaultsOnly, Category="Cow", meta=(ClampMin="0"))
	float MinimumImpactSpeed = 80.f;

	UFUNCTION(BlueprintImplementableEvent, Category="Cow")
	void EmitCowNoise(float Radius);

	bool HasPlayerContact() const;

private:
	UFUNCTION()
	void VoicePulse();

	UFUNCTION()
	void Contact(UPrimitiveComponent* Body, AActor* Other, UPrimitiveComponent* OtherBody, FVector Impulse, const FHitResult& Hit);
};
