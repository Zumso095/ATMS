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

	/** Blend from the lunge to the sustained hold within the bite pose. */
	UPROPERTY(Transient, BlueprintReadOnly, Category="AI|Behavior")
	float MaulAlpha = 0.f;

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

	/** How much of the walk cycle to use while pivoting without translation. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Locomotion|Turning", meta=(ClampMin="0", ClampMax="1"))
	float TurnStepWeight = 0.7f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="Locomotion|Turning")
	float TurnLeftAlpha = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="Locomotion|Turning")
	float TurnRightAlpha = 0.f;

private:
	friend class FLomActivityTurnTest;
	friend class FLomActivityBitePoseTest;
	void UpdateBehavior(FGameplayTag State, float DeltaSeconds);
	void UpdateLocomotion(float Speed, float Yaw, float YawRateLimit, float DeltaSeconds);

	TOptional<float> PreviousYaw;
	float TurnWeight = 0.f;
};
