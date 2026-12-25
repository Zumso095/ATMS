#include "AI/LomActivityAnimInstance.h"

#include "AI/LomAICharacter.h"
#include "GameFramework/Actor.h"

void ULomActivityAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	WalkAlpha = RunAlpha = 0.f;
	GuardAlpha = EscapeAlpha = AgitatedAlpha = 0.f;
	BarkAlpha = BiteAlpha = SniffAlpha = 0.f;
	BehaviorState = FGameplayTag();
}

void ULomActivityAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	AActor* Owner = GetOwningActor();
	// Snapshot on the game thread. The AnimGraph only reads local values.
	const auto* Character = Cast<ALomAICharacter>(Owner);
	BehaviorState = Character ? Character->GetBehaviorState() : FGameplayTag();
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
	BiteAlpha = Blend(BiteAlpha, BehaviorState == Maul ? Maul : Bite);
	SniffAlpha = Blend(SniffAlpha, BehaviorState == Track ? Track : Sniff);
	const float Speed = Owner ? Owner->GetVelocity().Size2D() : 0.f;
	const float Walk = FMath::Clamp((Speed - 2.f) / FMath::Max(1.f, WalkSpeed * 0.5f), 0.f, 1.f);
	const float Run = FMath::Clamp((Speed - WalkSpeed) / FMath::Max(1.f, RunSpeed - WalkSpeed), 0.f, 1.f);
	WalkAlpha = FMath::FInterpConstantTo(WalkAlpha, Walk, DeltaSeconds, 8.f);
	RunAlpha = FMath::FInterpConstantTo(RunAlpha, Run, DeltaSeconds, 8.f);
}
