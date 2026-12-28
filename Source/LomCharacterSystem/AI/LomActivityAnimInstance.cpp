#include "AI/LomActivityAnimInstance.h"

#include "AI/LomAICharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

void ULomActivityAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	WalkAlpha = RunAlpha = 0.f;
	PreviousYaw.Reset();
	TurnWeight = TurnLeftAlpha = TurnRightAlpha = 0.f;
	GuardAlpha = EscapeAlpha = AgitatedAlpha = 0.f;
	BarkAlpha = BiteAlpha = MaulAlpha = SniffAlpha = 0.f;
	BehaviorState = FGameplayTag();
}

void ULomActivityAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	AActor* Owner = GetOwningActor();
	// Snapshot on the game thread. The AnimGraph only reads local values.
	const auto* Character = Cast<ALomAICharacter>(Owner);
	UpdateBehavior(Character ? Character->GetBehaviorState() : FGameplayTag(), DeltaSeconds);
	const USkeletalMeshComponent* Mesh = GetSkelMeshComponent();
	const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	// Sample the visible mesh, including network smoothing, without requiring a replicated controller.
	if (!Owner || !Mesh)
	{
		PreviousYaw.Reset();
	}
	UpdateLocomotion(Owner ? Owner->GetVelocity().Size2D() : 0.f,
		Mesh ? Mesh->GetComponentRotation().Yaw : 0.f, Movement ? Movement->RotationRate.Yaw : 0.f, DeltaSeconds);
}

void ULomActivityAnimInstance::UpdateBehavior(FGameplayTag State, float DeltaSeconds)
{
	BehaviorState = State;
	static const auto Guard = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Guard"));
	static const auto Escape = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Escape"));
	const auto Blend = [this, DeltaSeconds](float Weight, FGameplayTag Tag)
	{
		const float Target = BehaviorState.MatchesTag(Tag) ? 1.f : 0.f;
		return BehaviorBlendTime > 0.f
			? FMath::FInterpConstantTo(Weight, Target, DeltaSeconds, 1.f / BehaviorBlendTime) : Target;
	};
	GuardAlpha = Blend(GuardAlpha, Guard);
	EscapeAlpha = Blend(EscapeAlpha, Escape);
	static const auto Agitated = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Agitated"));
	AgitatedAlpha = Blend(AgitatedAlpha, Agitated);
	static const auto Bark = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Guard.Bark"));
	static const auto Warn = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Attacking.Warn"));
	static const auto Bite = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Attacking.Pounce"));
	static const auto Maul = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Attacking.Maul"));
	static const auto Sniff = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Guard.Sniff"));
	static const auto Track = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Chasing.Track"));
	BarkAlpha = Blend(BarkAlpha, BehaviorState == Warn ? Warn : Bark);
	const bool bEnteringHoldDirectly = BehaviorState == Maul && BiteAlpha == 0.f;
	BiteAlpha = Blend(BiteAlpha, BehaviorState == Maul ? Maul : Bite);
	// Keep the outgoing hold pose on release. Blending back through the lunge would show a second bite.
	if (bEnteringHoldDirectly)
		MaulAlpha = 1.f;
	else if (BehaviorState == Maul || BehaviorState == Bite)
		MaulAlpha = Blend(MaulAlpha, Maul);
	else if (BiteAlpha == 0.f)
		MaulAlpha = 0.f;
	SniffAlpha = Blend(SniffAlpha, BehaviorState == Track ? Track : Sniff);
}

void ULomActivityAnimInstance::UpdateLocomotion(float Speed, float Yaw, float YawRateLimit, float DeltaSeconds)
{
	// Discard discontinuities on spawn, teleport or resuming a culled animation.
	const float DeltaYaw = FMath::FindDeltaAngleDegrees(PreviousYaw.Get(Yaw), Yaw);
	if (!PreviousYaw.IsSet() || DeltaSeconds > 0.25f || FMath::Abs(DeltaYaw) > 90.f)
	{
		TurnWeight = 0.f;
	}
	else if (DeltaSeconds > UE_SMALL_NUMBER)
	{
		const float Rate = DeltaYaw / DeltaSeconds;
		const float FullTurn = YawRateLimit > 0.f ? FMath::Max(30.f, YawRateLimit * 0.85f) : 300.f;
		const float Weight = FMath::GetMappedRangeValueClamped(FVector2f(12.f, FullTurn), FVector2f(0.f, 1.f), FMath::Abs(Rate));
		// Smooth signed input so a reversal goes through the forward pose.
		TurnWeight = FMath::Lerp(TurnWeight, FMath::Sign(Rate) * Weight, 1.f - FMath::Exp(-14.f * DeltaSeconds));
	}
	PreviousYaw = Yaw;
	TurnLeftAlpha = FMath::Max(-TurnWeight, 0.f);
	TurnRightAlpha = FMath::Max(TurnWeight, 0.f);

	const float Walk = FMath::Clamp((Speed - 2.f) / FMath::Max(1.f, WalkSpeed * 0.5f), 0.f, 1.f);
	const float Run = FMath::Clamp((Speed - WalkSpeed) / FMath::Max(1.f, RunSpeed - WalkSpeed), 0.f, 1.f);
	const float Step = FMath::Max(Walk, FMath::Abs(TurnWeight) * TurnStepWeight);
	WalkAlpha = FMath::FInterpConstantTo(WalkAlpha, Step, DeltaSeconds, 8.f);
	RunAlpha = FMath::FInterpConstantTo(RunAlpha, Run, DeltaSeconds, 8.f);
}
