// Fill out your copyright notice in the Description page of Project Settings.


#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "Net/UnrealNetwork.h"
#include "GameplayEffectExtension.h"
#include "AbilitySystemComponent.h"
#include "GameplayTagContainer.h"

class FLifetimeProperty;

namespace
{
	// Cheat for trailer recording: while the owner has this tag, health can't go down.
	bool IsImmortal(const UAttributeSet* Set)
	{
		static const FGameplayTag ImmortalTag = FGameplayTag::RequestGameplayTag(FName("Jelly.Cheats.Immortal"), false);
		const UAbilitySystemComponent* ASC = Set ? Set->GetOwningAbilitySystemComponent() : nullptr;
		return ImmortalTag.IsValid() && ASC && ASC->HasMatchingGameplayTag(ImmortalTag);
	}

	// Cheat for trailer recording: while the owner has this tag, mana can't go down.
	bool HasInfiniteMana(const UAttributeSet* Set)
	{
		static const FGameplayTag ManaTag = FGameplayTag::RequestGameplayTag(FName("Jelly.Cheats.InfiniteMana"), false);
		const UAbilitySystemComponent* ASC = Set ? Set->GetOwningAbilitySystemComponent() : nullptr;
		return ManaTag.IsValid() && ASC && ASC->HasMatchingGameplayTag(ManaTag);
	}

	// A mana cost effect with this asset tag may take mana below 0 (charged throw, see GA_J_ThrowItem.bAllowNegativeMana).
	bool AllowsNegativeMana(const FGameplayEffectSpec& Spec)
	{
		static const FGameplayTag AllowTag = FGameplayTag::RequestGameplayTag(FName("Jelly.Mana.AllowNegative"), false);
		if (!AllowTag.IsValid())
		{
			return false;
		}
		FGameplayTagContainer AssetTags;
		Spec.GetAllAssetTags(AssetTags);
		return AssetTags.HasTagExact(AllowTag);
	}
}

void UHealthAttributeSet::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data)
{
	Super::PostGameplayEffectExecute(Data);
	const FGameplayEffectContextHandle& effectContextHandle = Data.EffectSpec.GetEffectContext();
	//UE_LOG(LogTemp, Error, TEXT("damage instigator = %s"), *effectContextHandle.GetInstigator()->GetName());
	//UE_LOG(LogTemp, Error, TEXT("damage causer = %s"), *effectContextHandle.GetEffectCauser()->GetName());
	
	if (Data.EvaluatedData.Attribute == GetHealthAttribute())
	{
		// Snapshot before broadcasting: a death listener can apply another effect.
		const float OldHealth = healthBeforeChange;
		SetHealth(FMath::Clamp(GetHealth(), 0.0f, FMath::Max(0.0f, GetHealthMax())));
		const float NewHealth = GetHealth();
		if (OldHealth > 0.0f && NewHealth <= 0.0f)
		{
			OnDead.Broadcast(effectContextHandle.GetInstigator(), &Data.EffectSpec, Data.EvaluatedData.Magnitude, OldHealth, NewHealth);

		}
		OnHealthChanged.Broadcast(effectContextHandle.GetInstigator(), &Data.EffectSpec, Data.EvaluatedData.Magnitude, OldHealth, NewHealth);

	}
	else if (Data.EvaluatedData.Attribute == GetManaAttribute())
	{
		// Mana may be negative (down to -ManaMax) only after a cost tagged Jelly.Mana.AllowNegative.
		// Any other change can't push it below 0, nor deeper below 0 than it already was; regen still works from below 0.
		const float Floor = AllowsNegativeMana(Data.EffectSpec)
			? -FMath::Max(0.0f, GetManaMax())
			: FMath::Min(manaBeforeChange, 0.0f);
		SetMana(FMath::Clamp(GetMana(), Floor, FMath::Max(0.0f, GetManaMax())));
	}


}

bool UHealthAttributeSet::PreGameplayEffectExecute(FGameplayEffectModCallbackData& Data)
{
	healthBeforeChange = GetHealth();
	manaBeforeChange = GetMana();

	// Immortal cheat: drop any instant/periodic damage (shotgun, traps, falls...).
	if (Data.EvaluatedData.Attribute == GetHealthAttribute() && Data.EvaluatedData.Magnitude < 0.0f && IsImmortal(this))
	{
		return false;
	}

	// Infinite mana cheat: drop mana costs (telekinesis, invisibility, throw...).
	if (Data.EvaluatedData.Attribute == GetManaAttribute() && Data.EvaluatedData.Magnitude < 0.0f && HasInfiniteMana(this))
	{
		return false;
	}

	//const FGameplayEffectContextHandle& effectContextHandle = Data.EffectSpec.GetEffectContext();


	//if (Data.EvaluatedData.Attribute == GetHealthAttribute())
	//{
	//	
	//	if (Data.EvaluatedData.Magnitude > GetHealthMax())
	//	{
	//		//OnDead.Broadcast(effectContextHandle.GetInstigator(), &Data.EffectSpec, Data.EvaluatedData.Magnitude, healthBeforeChange, GetHealth());
	//		//FMath::Clamp(Data.EvaluatedData.Magnitude, 0, GetHealthMax());
	//	}

	//}
	return true;
}

void UHealthAttributeSet::OnRep_Health(FGameplayAttributeData& value)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UHealthAttributeSet, Health, value);
}

void UHealthAttributeSet::OnRep_HealthMax(FGameplayAttributeData& value)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UHealthAttributeSet, HealthMax, value);

}

void UHealthAttributeSet::OnRep_Mana(FGameplayAttributeData& value)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UHealthAttributeSet, Mana, value);
}

void UHealthAttributeSet::OnRep_ManaMax(FGameplayAttributeData& value)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UHealthAttributeSet, ManaMax, value);

}

void UHealthAttributeSet::PreAttributeChange(
	const FGameplayAttribute& Attribute,
	float& NewValue)
{
	

	if (Attribute == GetHealthAttribute())
	{
		NewValue = FMath::Clamp(NewValue, 0.0f, FMath::Max(0.0f, GetHealthMax()));
		// Immortal cheat: also block health loss from duration/infinite modifiers.
		if (NewValue < GetHealth() && IsImmortal(this))
		{
			NewValue = GetHealth();
		}
	}
	else if (Attribute == GetManaAttribute())
	{
		// Lower bound is -ManaMax, not 0: a negative base value (charged throw) must stay visible.
		// The 0 floor for ordinary costs is enforced in PostGameplayEffectExecute.
		NewValue = FMath::Clamp(
			NewValue,
			-FMath::Max(0.0f, GetManaMax()),
			FMath::Max(0.0f, GetManaMax())
		);
		// Infinite mana cheat: also block loss from duration/infinite modifiers.
		if (NewValue < GetMana() && HasInfiniteMana(this))
		{
			NewValue = FMath::Min(GetMana(), GetManaMax());
		}
	}
	Super::PreAttributeChange(Attribute, NewValue);
}

void UHealthAttributeSet::PostAttributeChange(const FGameplayAttribute& Attribute, float OldValue, float NewValue)
{
	Super::PostAttributeChange(Attribute, OldValue, NewValue);

	// Also covers health restored directly through the ASC, without an executed effect.
	if (Attribute == GetHealthAttribute() && OldValue <= 0.0f && NewValue > 0.0f)
	{
		OnReset.Broadcast();
	}
}

void UHealthAttributeSet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME_CONDITION_NOTIFY(UHealthAttributeSet, Health, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UHealthAttributeSet, HealthMax, COND_None, REPNOTIFY_Always);

	DOREPLIFETIME_CONDITION_NOTIFY(UHealthAttributeSet, Mana, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UHealthAttributeSet, ManaMax, COND_None, REPNOTIFY_Always);

	
}
