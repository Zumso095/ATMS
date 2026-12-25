#include "AI/StateTree/LomStateTreeTask_InteractionActivity.h"

#include "AI/LomIdleActivity.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Controller.h"
#include "StateTreeExecutionContext.h"

EStateTreeRunStatus FLomStateTreeTask_InteractionActivity::EnterState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	AActor* User = Cast<AActor>(Context.GetOwner());
	Data.Token = 0;
	if (!IsValid(User) || !User->HasAuthority() || (Data.Phase == ELomInteractionPhase::Perform && !Data.Activity.IsValid()))
	{
		return EStateTreeRunStatus::Failed;
	}
	auto* Component = User->FindComponentByClass<ULomIdleActivityComponent>();
	if (!Component) return EStateTreeRunStatus::Failed;
	Data.Component = Component;
	if (Data.Phase != ELomInteractionPhase::Perform)
	{
		Data.Remaining = Data.Phase == ELomInteractionPhase::Prepare ? Data.Timeout : Component->ExitBlend;
		return EStateTreeRunStatus::Running;
	}
	const float Minimum = FMath::Max(0.1f, Data.MinSeconds);
	Data.Remaining = Data.Completion == ELomActivityEnd::Duration
		? FMath::FRandRange(Minimum, FMath::Max(Minimum, Data.MaxSeconds)) : FMath::Max(0.1f, Data.Timeout);
	Data.Token = Component->ShowActivity(Data.Activity, Data.Animations, Data.Completion, Data.WarpTargetName);
#if WITH_GAMEPLAY_DEBUGGER
	Component->DebugRemaining = Data.Remaining;
#endif
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FLomStateTreeTask_InteractionActivity::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	if (!Data.Component.IsValid())
	{
		return EStateTreeRunStatus::Failed;
	}
	Data.Remaining -= DeltaTime;
	if (Data.Phase == ELomInteractionPhase::Prepare)
	{
		const auto& Target = Data.Component->InteractionTarget;
		AActor* User = Data.Component->GetOwner();
		if (!Target.IsSet() || !IsValid(User)) return EStateTreeRunStatus::Failed;
		const float Yaw = Target->Rotator().Yaw;
		const float Current = User->GetActorRotation().Yaw;
		const ACharacter* Character = Cast<ACharacter>(User);
		const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
		float Turn = 360.f * DeltaTime;
		if (Movement && Movement->RotationRate.Yaw > 0.)
		{
			// Only characters with a turn rate ease into alignment. Other slot users keep their fixed step.
			const float Error = FMath::Abs(FMath::FindDeltaAngleDegrees(Current, Yaw));
			Turn = FMath::Min(float(Movement->RotationRate.Yaw) * DeltaTime, Error * (1.f - FMath::Exp(-14.f * DeltaTime)));
		}
		const FRotator Facing(0., FMath::FixedTurn(Current, Yaw, Turn), 0.);
		if (const APawn* Pawn = Cast<APawn>(User); Pawn && Pawn->GetController())
		{
			Pawn->GetController()->SetControlRotation(Facing);
		}
		User->SetActorRotation(Facing);
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(float(User->GetActorRotation().Yaw), Yaw)) < 2.f)
		{
			return EStateTreeRunStatus::Succeeded;
		}
		return Data.Remaining > 0.f ? EStateTreeRunStatus::Running : EStateTreeRunStatus::Failed;
	}
	if (Data.Phase == ELomInteractionPhase::Finish)
	{
		return Data.Remaining > 0.f ? EStateTreeRunStatus::Running : EStateTreeRunStatus::Succeeded;
	}
#if WITH_GAMEPLAY_DEBUGGER
	Data.Component->DebugRemaining = Data.Remaining;
#endif
	const auto Result = Data.Component->Poll(Data.Token, Data.Remaining);
	if (Result == ELomActivityResult::Running) return EStateTreeRunStatus::Running;
	return Result == ELomActivityResult::Succeeded ? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed;
}

void FLomStateTreeTask_InteractionActivity::ExitState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	if (auto* Component = Data.Component.Get(); Component && Data.Token != 0)
	{
		Component->StopActivity(Data.Token);
	}
	Data.Component.Reset();
}
