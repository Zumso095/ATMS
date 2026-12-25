#include "AbilitySystem/Effects/LomBiteEffects.h"
#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"

ULomBiteDamageEffect::ULomBiteDamageEffect()
{
	DurationPolicy = EGameplayEffectDurationType::Instant;
	auto& Modifier = Modifiers.AddDefaulted_GetRef();
	Modifier.Attribute = UHealthAttributeSet::GetHealthAttribute();
	Modifier.ModifierOp = EGameplayModOp::Additive;
	FSetByCallerFloat Magnitude;
	Magnitude.DataTag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.SetByCallerDamage"));
	Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(Magnitude);
}

ULomBiteCooldownEffect::ULomBiteCooldownEffect()
{
	DurationPolicy = EGameplayEffectDurationType::HasDuration;
	DurationMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(4.f));
	FInheritedTagContainer Tags;
	Tags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Cooldown.Bite")));
	auto* Granted = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("GrantedTags"));
	GEComponents.Add(Granted);
	Granted->SetAndApplyTargetTagChanges(Tags);
}

ULomBiteHoldEffect::ULomBiteHoldEffect()
{
	DurationPolicy = EGameplayEffectDurationType::Infinite;
	FInheritedTagContainer Tags;
	Tags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Input.Block.Movement")));
	Tags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.BiteHeld")));
	auto* Granted = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("GrantedTags"));
	GEComponents.Add(Granted);
	Granted->SetAndApplyTargetTagChanges(Tags);
}
