#include "Telekinesis/LomGameplayAbility_Telekinesis.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "AbilitySystem/Attribute/SpeedAttributeSet.h"
#include "Equipment/LomEquipmentManagerComponent.h"
#include "GameplayEffect.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Telekinesis/LomJellyTKPilot.h"
#include "Telekinesis/LomTKPickupAdapter.h"
#include "Telekinesis/LomTelekinesisBody.h"

namespace LomTKHold
{
	static const FGameplayTagContainer& DeathTags()
	{
		static const FGameplayTagContainer Tags = []
		{
			FGameplayTagContainer Result;
			Result.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Character.Dead")));
			Result.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Death")));
			return Result;
		}();
		return Tags;
	}

	static ULomJellyTKPilot* FindPilot(const FGameplayAbilityActorInfo* Info, FGameplayAbilitySpecHandle Handle)
	{
		APawn* Pawn = Info ? Cast<APawn>(Info->AvatarActor.Get()) : nullptr;
		if (!IsValid(Pawn) || !Pawn->IsPlayerControlled() || !Info->AbilitySystemComponent.IsValid()) return nullptr;

		auto* Pilot = Pawn->FindComponentByClass<ULomJellyTKPilot>();
		return IsValid(Pilot) && Pilot->OwnsGrant(Handle) && Pilot->IsRegistered() && Pilot->HasTargetMode()
			? Pilot : nullptr;
	}
}

FGameplayAbilitySpec* ULomGameplayAbility_Telekinesis::FindUniqueGrant(UAbilitySystemComponent* ASC)
{
	if (!IsValid(ASC)) return nullptr;
	FGameplayAbilitySpec* Found = nullptr;
	for (FGameplayAbilitySpec& Spec : ASC->GetActivatableAbilities())
	{
		if (!Spec.Ability || !Spec.Ability->IsA<ULomGameplayAbility_Telekinesis>() || Spec.PendingRemove
			|| !Spec.Handle.IsValid() || Spec.GetDynamicSpecSourceTags().IsEmpty() || Spec.SourceObject.IsValid()) continue;
		// Do not guess which grant owns an in-flight grip during a loadout change.
		if (Found) return nullptr;
		Found = &Spec;
	}
	return Found;
}

ULomGameplayAbility_Telekinesis::ULomGameplayAbility_Telekinesis()
{
	ActivationPolicy = EAbilityActivationPolicy::OnPressed;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	bRetriggerInstancedAbility = false;
	bServerRespectsRemoteAbilityCancellation = true;
}

bool ULomGameplayAbility_Telekinesis::CanActivateAbility(const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags,
	const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const
{
	auto* Pilot = LomTKHold::FindPilot(ActorInfo, Handle);
	if (!Pilot) return false;
	const auto* Avatar = ActorInfo->AvatarActor.Get();
	auto* Equipment = Avatar->FindComponentByClass<ULomEquipmentManagerComponent>();
	if (Equipment && !Equipment->GetAllEquippedItems().IsEmpty()) return false;
	return !ActorInfo->AbilitySystemComponent->HasAnyMatchingGameplayTags(LomTKHold::DeathTags())
		&& Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags);
}

void ULomGameplayAbility_Telekinesis::ApplyCost(const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) const
{
	// The Jelly grant retains CheckCost. Its first payment is the periodic GE's
	// on-application tick, not a second instant debit on the predicted press.
	if (!bPeriodicCostOnly || !HoldEffect)
		Super::ApplyCost(Handle, ActorInfo, ActivationInfo);
}

void ULomGameplayAbility_Telekinesis::InputReleased(const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo)
{
	Super::InputReleased(Handle, ActorInfo, ActivationInfo);
	if (IsActive() && ActorInfo && ActorInfo->IsLocallyControlled())
	{
		UE_LOG(LogTemp, Display, TEXT("TK05 input released pawn=%s"), *GetNameSafe(ActorInfo->AvatarActor.Get()));
		EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
	}
}

void ULomGameplayAbility_Telekinesis::ActivateAbility(const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		UE_LOG(LogTemp, Display, TEXT("TK05 GAS commit rejected"));
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	// Commit can invoke external listeners, including cancellation or pilot removal.
	if (!IsActive()) return;
	ULomJellyTKPilot* Pilot = LomTKHold::FindPilot(ActorInfo, Handle);
	if (!Pilot || ActorInfo->AbilitySystemComponent->HasAnyMatchingGameplayTags(LomTKHold::DeathTags()))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}
	ActivePilot = Pilot;
	if (ActorInfo->IsNetAuthority() && Pilot->UsesWorldTargets())
		Pilot->OnServerGripStarted.AddUObject(this, &ThisClass::StartHoldEffects);
	UE_LOG(LogTemp, Display, TEXT("TK05 GAS active pawn=%s local=%d authority=%d"),
		*GetNameSafe(Pilot->GetOwner()), ActorInfo->IsLocallyControlled(), Pilot->GetOwner()->HasAuthority());
	for (const FGameplayTag& Tag : LomTKHold::DeathTags())
	{
		ActorInfo->AbilitySystemComponent->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::HandleDeathTag);
	}

	// The remote server instance waits for the owning client's component RPC.
	if (ActorInfo->IsLocallyControlled())
	{
		GripEndedHandle = Pilot->OnLocalGripEnded.AddUObject(this, &ThisClass::HandleGripEnded);
		// On a listen server rejection can synchronously end this activation inside BeginGrip.
		if (!Pilot->BeginGrip() && GripEndedHandle.IsValid())
		{
			EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		}
	}
	else if (Pilot->GetOwner()->HasAuthority())
	{
		// GAS activation and the grip RPC are separate. Bound the wait if the latter never arrives.
		ServerGripEndedHandle = Pilot->OnServerGripEnded.AddUObject(this, &ThisClass::HandleGripEnded);
		Pilot->GetWorld()->GetTimerManager().SetTimer(ServerGripDeadline, this,
			&ThisClass::CheckServerGripStarted, 2.f, false);
	}
}

void ULomGameplayAbility_Telekinesis::ApplyHoldEffect(UAbilitySystemComponent* ASC,
	TSubclassOf<UGameplayEffect> Effect, const float* Speed)
{
	if (!Effect || !IsActive() || !bStartedEffects) return;
	const auto Spec = MakeOutgoingGameplayEffectSpec(Effect, GetAbilityLevel());
	if (!Spec.IsValid()) return;
	if (Speed)
		Spec.Data->SetSetByCallerMagnitude(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.SetByCallerSpeed")), *Speed);
	const auto Applied = ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
	if (!Applied.IsValid()) return;
	// The first periodic debit may have ended the grip synchronously.
	if (IsActive() && bStartedEffects) AppliedEffects.Add(Applied);
	else ASC->RemoveActiveGameplayEffect(Applied, 1);
}

void ULomGameplayAbility_Telekinesis::StartHoldEffects()
{
	auto* Pilot = ActivePilot.Get();
	auto* ASC = GetAbilitySystemComponentFromActorInfo();
	auto* Body = Pilot ? Pilot->GetHeldBody() : nullptr;
	AActor* Item = Body ? Body->GetExternalPickup() : nullptr;
	if (!IsActive() || bStartedEffects || !IsValid(ASC) || !IsValid(Item) || !Body->HasAuthority()) return;
	HeldBody = Body;
	HeldItem = Item;
	bStartedEffects = true;
	ManaHandle = ASC->GetGameplayAttributeValueChangeDelegate(UHealthAttributeSet::GetManaAttribute())
		.AddUObject(this, &ThisClass::HandleManaChanged);

	float Heavy = 0.f;
	TSubclassOf<UGameplayEffect> ItemEffect;
	LomTKPickupAdapter::ReadHolderSettings(Item, Heavy, ItemEffect);
	if (MovementEffect && ASC->HasAttributeSetForAttribute(USpeedAttributeSet::GetSpeedAttribute()))
	{
		const float Speed = ASC->GetNumericAttribute(USpeedAttributeSet::GetSpeedAttribute()) * (1.f - Heavy / 100.f);
		ApplyHoldEffect(ASC, MovementEffect, &Speed);
	}
	ApplyHoldEffect(ASC, HoldEffect);
	ApplyHoldEffect(ASC, ItemEffect);
	if (IsActive() && bStartedEffects)
		HoldChanged(ASC->GetAvatarActor(), Item, true, Body->GetGripCount() == 1);
}

void ULomGameplayAbility_Telekinesis::HandleManaChanged(const FOnAttributeChangeData& Change)
{
	if (Change.NewValue <= 0.f && bStartedEffects && IsActive()) K2_CancelAbility();
}

void ULomGameplayAbility_Telekinesis::StopHoldEffects(UAbilitySystemComponent* ASC)
{
	if (!bStartedEffects) return;
	bStartedEffects = false;
	if (ASC)
	{
		ASC->GetGameplayAttributeValueChangeDelegate(UHealthAttributeSet::GetManaAttribute()).Remove(ManaHandle);
		// Remove only effects from this grip, including the item's optional effect.
		for (const auto& Effect : AppliedEffects) ASC->RemoveActiveGameplayEffect(Effect, 1);
		if (RestorationEffect && !ASC->GetWorld()->bIsTearingDown)
			ASC->ApplyGameplayEffectToSelf(RestorationEffect->GetDefaultObject<UGameplayEffect>(), 1.f, ASC->MakeEffectContext());
		if (!ASC->GetWorld()->bIsTearingDown)
			HoldChanged(ASC->GetAvatarActor(), HeldItem.Get(), false, !HeldBody.IsValid() || !HeldBody->GetGripCount());
	}
	ManaHandle.Reset();
	AppliedEffects.Reset();
	HeldItem.Reset();
	HeldBody.Reset();
}

void ULomGameplayAbility_Telekinesis::CheckServerGripStarted()
{
	ServerGripDeadline.Invalidate();
	const ULomJellyTKPilot* Pilot = ActivePilot.Get();
	if (IsActive() && ServerGripEndedHandle.IsValid() && (!Pilot || !Pilot->HasServerGrip()))
	{
		K2_CancelAbility();
	}
}

void ULomGameplayAbility_Telekinesis::HandleGripEnded()
{
	if (IsActive()) K2_EndAbility();
}

void ULomGameplayAbility_Telekinesis::HandleDeathTag(FGameplayTag Tag, int32 Count)
{
	if (Count > 0 && IsActive()) K2_CancelAbility();
}

void ULomGameplayAbility_Telekinesis::EndAbility(const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo,
	bool bReplicateEndAbility, bool bWasCancelled)
{
	if (ServerGripDeadline.IsValid())
	{
		if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(ServerGripDeadline);
		ServerGripDeadline.Invalidate();
	}
	if (ActorInfo && ActorInfo->AbilitySystemComponent.IsValid())
	{
		// A predicted activation sends the input state to authority. A remote
		// EndAbility or an interrupted hold need not deliver a local key-up there.
		if (FGameplayAbilitySpec* Spec = ActorInfo->AbilitySystemComponent->FindAbilitySpecFromHandle(Handle))
		{
			if (Spec->InputPressed)
				UE_LOG(LogTemp, Display, TEXT("TK05 clearing held input pawn=%s local=%d"),
					*GetNameSafe(ActorInfo->AvatarActor.Get()), ActorInfo->IsLocallyControlled());
			Spec->InputPressed = false;
		}
		for (const FGameplayTag& Tag : LomTKHold::DeathTags())
		{
			ActorInfo->AbilitySystemComponent->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved)
				.RemoveAll(this);
		}
	}
	ULomJellyTKPilot* Pilot = ActivePilot.Get();
	UE_LOG(LogTemp, Display, TEXT("TK05 GAS end cancelled=%d"), bWasCancelled);
	if (Pilot) Pilot->OnServerGripStarted.RemoveAll(this);
	ActivePilot.Reset();
	if (Pilot && ServerGripEndedHandle.IsValid())
	{
		Pilot->OnServerGripEnded.Remove(ServerGripEndedHandle);
	}
	ServerGripEndedHandle.Reset();
	const FDelegateHandle Subscription = GripEndedHandle;
	GripEndedHandle.Reset();
	if (Pilot && Subscription.IsValid())
	{
		Pilot->OnLocalGripEnded.Remove(Subscription);
		Pilot->EndGrip();
	}
	if (IsValid(Pilot) && Pilot->GetOwner() && Pilot->GetOwner()->HasAuthority())
	{
		Pilot->ReleaseServerGrip();
	}
	StopHoldEffects(ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr);
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
