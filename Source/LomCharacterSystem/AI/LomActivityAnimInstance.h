#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "GameplayTagContainer.h"
#include "LomActivityAnimInstance.generated.h"



/** Locomotion inputs. The activity component plays montages through the AnimGraph slot. */
UCLASS(Blueprintable, Transient)
class LOMCHARACTERSYSTEM_API ULomActivityAnimInstance : public UAnimInstance
{
	GENERATED_BODY()
public:
	virtual void NativeInitializeAnimation() override;
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

	UPROPERTY(Transient, BlueprintReadOnly, Category="AI|Behavior")
	FGameplayTag BehaviorState;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="AI|Behavior", meta=(ClampMin="0", Units="s"))
	float BehaviorBlendTime = 0.15f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="AI|Behavior")
	float GuardAlpha = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="AI|Behavior")
	float EscapeAlpha = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="AI|Behavior")
	float AgitatedAlpha = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="AI|Behavior")
	float BarkAlpha = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="AI|Behavior")
	float BiteAlpha = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="AI|Behavior")
	float SniffAlpha = 0.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Locomotion", meta=(ClampMin="1"))
	float WalkSpeed = 100.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Locomotion", meta=(ClampMin="1"))
	float RunSpeed = 300.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="Locomotion")
	float WalkAlpha = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="Locomotion")
	float RunAlpha = 0.f;
};
