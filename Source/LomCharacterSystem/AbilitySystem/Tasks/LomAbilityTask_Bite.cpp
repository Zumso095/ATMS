#include "AbilitySystem/Tasks/LomAbilityTask_Bite.h"

#include "AbilitySystem/Effects/LomBiteEffects.h"
#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "TimerManager.h"

namespace
{
	bool IsBiteParticipantAlive(const UAbilitySystemComponent* ASC)
	{
		return IsValid(ASC) && !ASC->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Character.Dead"))) &&
			(!ASC->HasAttributeSetForAttribute(UHealthAttributeSet::GetHealthAttribute()) ||
			ASC->GetNumericAttribute(UHealthAttributeSet::GetHealthAttribute()) > 0.f);
	}
}

ULomAbilityTask_Bite* ULomAbilityTask_Bite::Bite(UGameplayAbility* OwningAbility, FGameplayEventData EventData,
	TSubclassOf<UGameplayEffect> DamageEffect, float Damage, float HoldSeconds, float DamageInterval, float MaxDistance)
{
	auto* Task = NewAbilityTask<ULomAbilityTask_Bite>(OwningAbility);
	Task->Victim = Cast<ACharacter>(const_cast<AActor*>(EventData.Target.Get()));
	Task->DamageClass = DamageEffect;
	Task->Duration = FMath::Clamp(HoldSeconds, 0.f, 5.f);
	Task->Interval = FMath::Max(0.1f, DamageInterval);
	Task->DamagePerHit = FMath::Max(0.f, Damage);
	Task->Range = FMath::Max(0.f, MaxDistance);
	return Task;
}

bool ULomAbilityTask_Bite::ValidTarget() const
{
	const auto* Avatar = Ability ? Ability->GetAvatarActorFromActorInfo() : nullptr;
	return IsValid(Avatar) && Avatar->HasAuthority() && Victim.IsValid() && Avatar != Victim.Get() &&
		IsBiteParticipantAlive(AbilitySystemComponent.Get()) && IsBiteParticipantAlive(VictimASC.Get()) &&
		!AbilitySystemComponent->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Knock"))) &&
		Avatar->GetDistanceTo(Victim.Get()) <= Range;
}

void ULomAbilityTask_Bite::Activate()
{
	if (Victim.IsValid()) VictimASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Victim.Get());
	if (!DamageClass || !ValidTarget() || VictimASC->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.BiteHeld"))) ||
		AbilitySystemComponent->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Cooldown.Bite"))))
	{
		Finish();
		return;
	}

	if (Duration <= 0.f)
	{
		bCommitted = true;
		DealDamage();
		Finish();
		return;
	}

	auto* Move = Victim->GetCharacterMovement();
	if (!Move || Move->MovementMode == MOVE_None) { Finish(); return; }
	const auto Spec = Ability->MakeOutgoingGameplayEffectSpec(ULomBiteHoldEffect::StaticClass());
	if (!Spec.IsValid()) { Finish(); return; }
	Hold = AbilitySystemComponent->ApplyGameplayEffectSpecToTarget(*Spec.Data.Get(), VictimASC.Get());
	if (!Hold.IsValid() || bFinished || !ValidTarget())
	{
		if (Hold.IsValid() && VictimASC.IsValid()) VictimASC->RemoveActiveGameplayEffect(Hold);
		Finish();
		return;
	}
	bCommitted = true;
	PreviousMode = Move->MovementMode;
	PreviousCustom = Move->CustomMovementMode;
	const auto Dead = FGameplayTag::RequestGameplayTag(TEXT("Character.Dead"));
	const auto Knock = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Knock"));
	VictimDeath = VictimASC->RegisterGameplayTagEvent(Dead).AddUObject(this, &ThisClass::OnBlocked);
	OwnerDeath = AbilitySystemComponent->RegisterGameplayTagEvent(Dead).AddUObject(this, &ThisClass::OnBlocked);
	KnockChanged = AbilitySystemComponent->RegisterGameplayTagEvent(Knock).AddUObject(this, &ThisClass::OnBlocked);
	bLocked = true;
	Move->StopMovementImmediately();
	Move->DisableMovement();
	if (bFinished) return;
	Victim->ForceNetUpdate();
	Deadline = GetWorld()->GetTimeSeconds() + Duration;
	auto& Timers = GetWorld()->GetTimerManager();
	Timers.SetTimer(ReleaseTimer, this, &ThisClass::Finish, Duration, false);
	Timers.SetTimer(DamageTimer, this, &ThisClass::DealDamage, Interval, true);
	DealDamage();
}

void ULomAbilityTask_Bite::DealDamage()
{
	if (bFinished) return;
	if (!ValidTarget() || (Duration > 0.f && (GetWorld()->GetTimeSeconds() >= Deadline ||
		!VictimASC->GetActiveGameplayEffect(Hold)))) { Finish(); return; }
	const auto Spec = Ability->MakeOutgoingGameplayEffectSpec(DamageClass);
	if (!Spec.IsValid()) { Finish(); return; }
	Spec.Data->SetSetByCallerMagnitude(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.SetByCallerDamage")), -DamagePerHit);
	AbilitySystemComponent->ApplyGameplayEffectSpecToTarget(*Spec.Data.Get(), VictimASC.Get());
	if (!IsBiteParticipantAlive(VictimASC.Get())) Finish();
}

void ULomAbilityTask_Bite::OnBlocked(const FGameplayTag, int32 Count)
{
	if (Count > 0) Finish();
}

void ULomAbilityTask_Bite::Finish()
{
	if (bFinished) return;
	Release();
	if (ShouldBroadcastAbilityTaskDelegates()) Finished.Broadcast();
	EndTask();
}

void ULomAbilityTask_Bite::Release()
{
	if (bFinished) return;
	bFinished = true;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DamageTimer);
		World->GetTimerManager().ClearTimer(ReleaseTimer);
	}
	const auto Dead = FGameplayTag::RequestGameplayTag(TEXT("Character.Dead"));
	if (VictimASC.IsValid() && VictimDeath.IsValid())
		VictimASC->RegisterGameplayTagEvent(Dead).Remove(VictimDeath);
	if (AbilitySystemComponent.IsValid() && OwnerDeath.IsValid())
	{
		AbilitySystemComponent->RegisterGameplayTagEvent(Dead).Remove(OwnerDeath);
		AbilitySystemComponent->RegisterGameplayTagEvent(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Knock"))).Remove(KnockChanged);
	}
	if (Hold.IsValid() && VictimASC.IsValid()) VictimASC->RemoveActiveGameplayEffect(Hold);
	if (bLocked && Victim.IsValid() && IsBiteParticipantAlive(VictimASC.Get()))
	{
		auto* Move = Victim->GetCharacterMovement();
		if (Move && Move->MovementMode == MOVE_None)
			Move->SetMovementMode(EMovementMode(PreviousMode), PreviousCustom);
		Victim->ForceNetUpdate();
	}
	// The cooldown starts at release, including cancellation by a throw or stun.
	if (bCommitted && Ability && AbilitySystemComponent.IsValid() && AbilitySystemComponent->GetWorld())
	{
		if (auto* Cooldown = Ability->GetCooldownGameplayEffect())
			AbilitySystemComponent->ApplyGameplayEffectToSelf(Cooldown, 1.f, AbilitySystemComponent->MakeEffectContext());
	}
}

void ULomAbilityTask_Bite::OnDestroy(bool bAbilityEnded)
{
	Release();
	Super::OnDestroy(bAbilityEnded);
}
