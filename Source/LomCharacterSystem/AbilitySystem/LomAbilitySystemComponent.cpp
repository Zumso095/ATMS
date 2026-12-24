// Fill out your copyright notice in the Description page of Project Settings.


#include "AbilitySystem/LomAbilitySystemComponent.h"
#include "LomGlobalAbilitySubsystem.h"
#include "Telekinesis/LomGameplayAbility_Telekinesis.h"
#include "Telekinesis/LomJellyTKPilot.h"

void ULomAbilitySystemComponent::PressInputWithTag(FGameplayTag InputTag)
{
	ABILITYLIST_SCOPE_LOCK();

	// Both TK abilities may share the input tag on the current grant.
	// Resolve it once, before any legacy ability can change state or move the item.
	FGameplayAbilitySpec* Hold = ULomGameplayAbility_Telekinesis::FindUniqueGrant(this);
	const bool bHoldInput = Hold && Hold->GetDynamicSpecSourceTags().HasTagExact(InputTag);
	if (bHoldInput)
	{
		const AActor* Avatar = GetAvatarActor();
		const auto* Pilot = IsValid(Avatar) ? Avatar->FindComponentByClass<ULomJellyTKPilot>() : nullptr;
		if (Pilot && Pilot->OwnsGrant(Hold->Handle) && Pilot->TargetsPilot())
		{
			const bool bActive = Hold->IsActive() || TryActivateAbility(Hold->Handle);
			UE_LOG(LogTemp, Display, TEXT("TK05 press tag=%s route=pilot activated=%d pawn=%s"),
				*InputTag.ToString(), bActive, *GetNameSafe(Avatar));
			if (bActive && Hold->IsActive())
			{
				Hold->InputPressed = true;
				AbilitySpecInputPressed(*Hold);
			}
			return;
		}
		if (Pilot) UE_LOG(LogTemp, Display, TEXT("TK05 press tag=%s route=legacy pawn=%s"),
			*InputTag.ToString(), *GetNameSafe(Avatar));
	}

	for (FGameplayAbilitySpec& Spec : ActivatableAbilities.Items)
	{
		if (Spec.Ability && !Spec.Ability->IsA<ULomGameplayAbility_Telekinesis>()
			&& Spec.GetDynamicSpecSourceTags().HasTagExact(InputTag))
		{
			TryActivateAbility(Spec.Handle);
			Spec.InputPressed = true;
			AbilitySpecInputPressed(Spec);
		}
	}
}

void ULomAbilitySystemComponent::ReleaseInputWithTag(FGameplayTag InputTag)
{
	ABILITYLIST_SCOPE_LOCK();
	// Release the original recipient even if the crosshair has since moved.
	FGameplayAbilitySpec* Hold = ULomGameplayAbility_Telekinesis::FindUniqueGrant(this);
	const bool bHoldInput = Hold && Hold->GetDynamicSpecSourceTags().HasTagExact(InputTag);
	if (bHoldInput && Hold->InputPressed)
	{
		Hold->InputPressed = false;
		AbilitySpecInputReleased(*Hold);
		return;
	}
	for (FGameplayAbilitySpec& Spec : ActivatableAbilities.Items)
	{
		// An interrupted pilot has already cleared its flag. Don't forward the
		// eventual key-up to a sibling on this tag that never saw the press.
		if (bHoldInput && !Spec.InputPressed) continue;
		if (Spec.Ability && !Spec.Ability->IsA<ULomGameplayAbility_Telekinesis>()
			&& Spec.GetDynamicSpecSourceTags().HasTagExact(InputTag))
		{
			Spec.InputPressed = false;
			AbilitySpecInputReleased(Spec);
		}
	}
}

void ULomAbilitySystemComponent::ReleaseAllHeldInputs()
{
	ABILITYLIST_SCOPE_LOCK();
	for (FGameplayAbilitySpec& item : ActivatableAbilities.Items)
	{
		if (item.Ability && item.InputPressed)
		{
			item.InputPressed = false;
			AbilitySpecInputReleased(item);
		}
	}
}

void ULomAbilitySystemComponent::AbilitySpecInputPressed(FGameplayAbilitySpec& Spec)
{
	Super::AbilitySpecInputPressed(Spec);

	
	// We don't support UGameplayAbility::bReplicateInputDirectly.
	// Use replicated events instead so that the WaitInputRelease ability task works.
	if (Spec.IsActive())
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const UGameplayAbility* Instance = Spec.GetPrimaryInstance();
		FPredictionKey OriginalPredictionKey = Instance ? Instance->GetCurrentActivationInfo().GetActivationPredictionKey() : Spec.ActivationInfo.GetActivationPredictionKey();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

			// Invoke the InputReleased event. This is not replicated here. If someone is listening, they may replicate the InputReleased event to the server.
			InvokeReplicatedEvent(EAbilityGenericReplicatedEvent::InputPressed, Spec.Handle, OriginalPredictionKey);
	}
}

void ULomAbilitySystemComponent::AbilitySpecInputReleased(FGameplayAbilitySpec& Spec)
{
	Super::AbilitySpecInputReleased(Spec);

	// We don't support UGameplayAbility::bReplicateInputDirectly.
	// Use replicated events instead so that the WaitInputRelease ability task works.
	if (Spec.IsActive())
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
			const UGameplayAbility* Instance = Spec.GetPrimaryInstance();
		FPredictionKey OriginalPredictionKey = Instance ? Instance->GetCurrentActivationInfo().GetActivationPredictionKey() : Spec.ActivationInfo.GetActivationPredictionKey();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

			// Invoke the InputReleased event. This is not replicated here. If someone is listening, they may replicate the InputReleased event to the server.
			InvokeReplicatedEvent(EAbilityGenericReplicatedEvent::InputReleased, Spec.Handle, OriginalPredictionKey);
		/*UE_LOG(LogTemp, Warning, TEXT("ScopedKey=%s, ActivationKey=%s"),
			*ScopedPredictionKey.ToString(),
			*OriginalPredictionKey.ToString());*/
	}

		
	
}

void ULomAbilitySystemComponent::InitAbilityActorInfo(AActor* InOwnerActor, AActor* InAvatarActor)
{
	Super::InitAbilityActorInfo(InOwnerActor, InAvatarActor);
	ULomGlobalAbilitySubsystem* globalAbilitySubsystem = GetWorld()->GetSubsystem<ULomGlobalAbilitySubsystem>();
	if (globalAbilitySubsystem)
	{
		globalAbilitySubsystem->AddAbilitySystemComponent(this);
	}
}

void ULomAbilitySystemComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ULomGlobalAbilitySubsystem* globalAbilitySubsystem = GetWorld()->GetSubsystem<ULomGlobalAbilitySubsystem>();
	if (globalAbilitySubsystem)
	{
		globalAbilitySubsystem->RemoveAbilitySystemComponent(this);
	}
	Super::EndPlay(EndPlayReason);
}
