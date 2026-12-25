#pragma once

#include "CoreMinimal.h"
#include "AI/LomAICharacter.h"
#include "LomPigCharacter.generated.h"

class USphereComponent;

UCLASS()
class LOMCHARACTERSYSTEM_API ALomPigCharacter : public ALomAICharacter
{
	GENERATED_BODY()
public:
	ALomPigCharacter();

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
	virtual void VoicePulse() override;
	virtual void Contact(UPrimitiveComponent* HitComponent, AActor* Other, UPrimitiveComponent* OtherComp, FVector Impulse, const FHitResult& Hit) override;
};
