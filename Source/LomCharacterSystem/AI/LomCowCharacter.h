#pragma once

#include "CoreMinimal.h"
#include "AI/LomAICharacter.h"
#include "LomCowCharacter.generated.h"


UCLASS()
class LOMCHARACTERSYSTEM_API ALomCowCharacter : public ALomAICharacter
{
	GENERATED_BODY()
public:
	ALomCowCharacter();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Cow", meta=(ClampMin="1"))
	float WalkSpeed = 85.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Cow", meta=(ClampMin="1", Units="cm"))
	float HomeRadius = 1100.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Cow", meta=(ClampMin="1", Units="cm"))
	float MooRadius = 1500.f;

	UFUNCTION(BlueprintImplementableEvent, Category="Cow")
	void EmitCowNoise(float Radius);

	bool HasPlayerContact() const;

private:
	virtual void VoicePulse() override;
	virtual void PlayerContact(APawn* Player) override;
	virtual void OnThrownItemImpact_Implementation(AActor* Item, FVector ImpactPoint) override;
};
