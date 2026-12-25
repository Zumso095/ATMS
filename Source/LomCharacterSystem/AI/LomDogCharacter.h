#pragma once

#include "CoreMinimal.h"
#include "AI/LomAICharacter.h"
#include "GameplayTagContainer.h"
#include "LomDogCharacter.generated.h"


UCLASS()
class LOMCHARACTERSYSTEM_API ALomDogCharacter : public ALomAICharacter
{
	GENERATED_BODY()
public:
	ALomDogCharacter();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	/** Default for placed dogs and spawners without Group ID. */
	UPROPERTY(EditAnywhere, Category="Dog|Territory", meta=(DisplayName="Default Pack"))
	FName Pack = TEXT("Farm");
	UPROPERTY(EditAnywhere, Category="Dog|Territory", meta=(Units="cm"))
	float HomeRadius = 1100.f;
	/** Used when the assigned habitat has no patrol radius override. */
	UPROPERTY(EditAnywhere, Category="Dog|Territory", meta=(Units="cm"))
	float TerritoryRadius = 3200.f;
	UPROPERTY(EditAnywhere, Category="Dog|Territory")
	TArray<TObjectPtr<AActor>> PatrolRoute;
	UPROPERTY(EditAnywhere, Category="Dog|Territory")
	TArray<TObjectPtr<AActor>> HidingPlaces;
	UPROPERTY(EditAnywhere, Category="Dog|Territory")
	TArray<TObjectPtr<AActor>> InterceptPoints;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Movement")
	float CalmSpeed = 105.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Movement")
	float GuardSpeed = 215.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Movement")
	float ChaseSpeed = 375.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Voice", meta=(Units="cm"))
	float BarkRadius = 2200.f;
	UPROPERTY(EditDefaultsOnly, Category="Dog|Attack")
	float MinThrowSpeed = 100.f;

	UFUNCTION(BlueprintImplementableEvent, Category="Dog|Voice")
	void EmitBark(float Radius);

private:
	virtual void VoicePulse() override;
	virtual void Contact(UPrimitiveComponent* Body, AActor* Other, UPrimitiveComponent* Part, FVector Impulse, const FHitResult& Hit) override;
	UFUNCTION()
	void ActivityChanged(FGameplayTag Previous, FGameplayTag Current);
};
