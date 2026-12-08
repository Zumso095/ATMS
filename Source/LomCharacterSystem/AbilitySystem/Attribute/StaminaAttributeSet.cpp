// Fill out your copyright notice in the Description page of Project Settings.


#include "AbilitySystem/Attribute/StaminaAttributeSet.h"
#include "Net/UnrealNetwork.h"
#include "GameplayEffectExtension.h"
#include "AbilitySystemComponent.h"
#include "GameplayTagContainer.h"

namespace
{
	// Cheat for trailer recording: while the owner has this tag, stamina can't go down.
	bool HasInfiniteStamina(const UAttributeSet* Set)
	{
		static const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName("Jelly.Cheats.InfiniteStamina"), false);
		const UAbilitySystemComponent* ASC = Set ? Set->GetOwningAbilitySystemComponent() : nullptr;
		return Tag.IsValid() && ASC && ASC->HasMatchingGameplayTag(Tag);
	}
}

bool UStaminaAttributeSet::PreGameplayEffectExecute(FGameplayEffectModCallbackData& Data)
{
	// Drop instant/periodic stamina costs (sprint, crouch...).
	if (Data.EvaluatedData.Attribute == GetStaminaAttribute() && Data.EvaluatedData.Magnitude < 0.0f && HasInfiniteStamina(this))
	{
		return false;
	}
	return Super::PreGameplayEffectExecute(Data);
}

void UStaminaAttributeSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
	// Also block loss from duration/infinite modifiers.
	if (Attribute == GetStaminaAttribute() && NewValue < GetStamina() && HasInfiniteStamina(this))
	{
		NewValue = GetStamina();
	}
	Super::PreAttributeChange(Attribute, NewValue);
}


void UStaminaAttributeSet::OnRep_Stamina(FGameplayAttributeData& value)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UStaminaAttributeSet, Stamina, value);

}

void UStaminaAttributeSet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME_CONDITION_NOTIFY(UStaminaAttributeSet, Stamina, COND_None, REPNOTIFY_Always);



}

