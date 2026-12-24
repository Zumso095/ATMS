#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "LomPigCharacter.generated.h"

class ULomAIVoiceComponent;
class ULomIdleActivityComponent;
class ULomAIBehaviorStateComponent;
class USphereComponent;

UCLASS()
class LOMCHARACTERSYSTEM_API ALomPigCharacter : public ACharacter
{
	GENERATED_BODY()
public:
	ALomPigCharacter();
	virtual void BeginPlay() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<ULomAIVoiceComponent> Voice;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<ULomIdleActivityComponent> Activities;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<ULomAIBehaviorStateComponent> Behavior;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="AI")
	TObjectPtr<USphereComponent> GuardZone;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Pig")
	float WalkSpeed = 100.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Pig")
	float RunSpeed = 300.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Pig")
	float HomeRadius = 850.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Pig")
	float SnortRadius = 650.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Pig")
	float SquealRadius = 1400.f;

	UFUNCTION(BlueprintImplementableEvent, Category="Pig")
	void EmitPigNoise(float Radius);

private:
	UFUNCTION()
	void VoicePulse();

	UFUNCTION()
	void Contact(UPrimitiveComponent* HitComponent, AActor* Other, UPrimitiveComponent* OtherComp, FVector Impulse, const FHitResult& Hit);
};
