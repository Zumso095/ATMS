#include "AI/LomAIIdentity.h"
#include "GameplayTagAssetInterface.h"
#include "GameFramework/Pawn.h"

namespace
{
	FGameplayTag IdentityUnder(const AActor* Subject, FGameplayTag Root)
	{
		if (!IsValid(Subject)) return {};
		// Read only registered tags. Other actor tags (e.g. ThermalVisible) remain untouched.
		for (const FName& Name : Subject->Tags)
		{
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(Name, false);
			if (Tag != Root && Tag.MatchesTag(Root)) return Tag;
		}
		if (const auto* Source = Cast<IGameplayTagAssetInterface>(Subject))
		{
			FGameplayTagContainer Owned;
			Source->GetOwnedGameplayTags(Owned);
			for (const auto& Tag : Owned)
				if (Tag != Root && Tag.MatchesTag(Root)) return Tag;
		}
		// A placed instance can have a serialized override of the entire Actor Tags array.
		if (!Subject->HasAnyFlags(RF_ClassDefaultObject))
			return IdentityUnder(Subject->GetClass()->GetDefaultObject<AActor>(), Root);
		return {};
	}
}

FGameplayTag ULomAIIdentity::Species(const AActor* Subject)
{
	static const auto Root = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Species"));
	const auto Found = IdentityUnder(Subject, Root);
	if (Found.IsValid() || !IsValid(Subject)) return Found;
	// Legacy level instances can override the inherited Actor Tags array.
	if (Subject->ActorHasTag(TEXT("Dog")) || Subject->ActorHasTag(TEXT("Jelly.AI.Dog")))
		return FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Species.Dog"));
	if (Subject->ActorHasTag(TEXT("Cat")) || Subject->ActorHasTag(TEXT("Jelly.AI.Cat")))
		return FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Species.Cat"));
	return {};
}

FGameplayTag ULomAIIdentity::Faction(const AActor* Subject)
{
	if (!IsValid(Subject)) return {};
	const auto* Pawn = Cast<APawn>(Subject);
	if (Pawn && Pawn->IsPlayerControlled()) return FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Faction.Player"));
	static const auto Root = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Faction"));
	const auto Found = IdentityUnder(Subject, Root);
	if (Found.IsValid()) return Found;
	if (Subject->ActorHasTag(TEXT("Hostile")) || Subject->ActorHasTag(TEXT("Jelly.AI.Hostile")))
		return FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Faction.Hostile"));
	return {};
}

bool ULomAIIdentity::IsPlayerTarget(const AActor* Subject)
{
	static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Faction.Player"));
	return Faction(Subject).MatchesTag(Tag);
}

bool ULomAIIdentity::IsDog(const AActor* Subject)
{
	static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Species.Dog"));
	return Species(Subject).MatchesTag(Tag);
}

bool ULomAIIdentity::IsChicken(const AActor* Subject)
{
	static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Species.Chicken"));
	return Species(Subject).MatchesTag(Tag);
}

bool ULomAIIdentity::IsFarmPredator(const AActor* Subject)
{
	static const auto Cat = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Species.Cat"));
	static const auto Dog = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Species.Dog"));
	const auto Kind = Species(Subject);
	return Kind.MatchesTag(Cat) || Kind.MatchesTag(Dog);
}

bool ULomAIIdentity::IsGuardThreat(const AActor* Subject)
{
	static const auto Hostile = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Faction.Hostile"));
	static const auto Player = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Faction.Player"));
	const auto Team = Faction(Subject);
	return Team.MatchesTag(Hostile) || Team.MatchesTag(Player);
}
