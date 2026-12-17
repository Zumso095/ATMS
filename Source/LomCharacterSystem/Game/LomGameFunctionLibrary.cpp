// Fill out your copyright notice in the Description page of Project Settings.


#include "Game/LomGameFunctionLibrary.h"
#include "Game/LomGameMode.h"
#include "AbilitySystemComponent.h"
#include "GameplayAbilitySpec.h"
#include "Game/GameDifficultySystem/LomGameDifficultyComponent.h"
#include "HAL/PlatformApplicationMisc.h"

bool ULomGameFunctionLibrary::CopyRoomCodeToClipboard(const FText& RoomCode)
{
	if (RoomCode.IsEmptyOrWhitespace() || IsRunningDedicatedServer())
	{
		return false;
	}

	const FString Code = RoomCode.ToString();
	FPlatformApplicationMisc::ClipboardCopy(*Code);
	FString CopiedCode;
	FPlatformApplicationMisc::ClipboardPaste(CopiedCode);
	return CopiedCode.Equals(Code, ESearchCase::CaseSensitive);
}

float ULomGameFunctionLibrary::GetGameDifficultyCoefficient(const UObject* WorldContextObject, float Level)
{
	UWorld* world = GEngine->GetWorldFromContextObject(WorldContextObject,EGetWorldErrorMode::Assert);
	if (world)
	{
		ULomGameDifficultyComponent* gdc = world->GetGameState()->FindComponentByClass<ULomGameDifficultyComponent>();
		if (gdc)
		{
			return gdc->GetGameDifficultyCoefficient(Level);
		}
	}
	return 0.0f;
}

float ULomGameFunctionLibrary::GetDifficultyByTag(const UObject* WorldContextObject,const FGameplayTag Tag, float InTime)
{
	UWorld* world = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::Assert);
	if (world)
	{
		ULomGameDifficultyComponent* gdc = world->GetGameState()->FindComponentByClass<ULomGameDifficultyComponent>();
		if (gdc)
		{
			return gdc->GetDifficultyByTag(Tag,InTime);
		}
	}
	return 0.0f;
}

void ULomGameFunctionLibrary::SpawnActorFromPawnData(const UObject* WorldContextObject, ULomPawnData* PawnData, FTransform SpawnTransform)
{
	UWorld* world = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::Assert);
	if (world)
	{
		ALomGameMode* gameMode = Cast<ALomGameMode>(world->GetAuthGameMode());
		if (gameMode)
		{
			gameMode->SpawnActorFromPawnData(PawnData, SpawnTransform);
		}
	}
}

bool ULomGameFunctionLibrary::isInEditor()
{
#if WITH_EDITOR
	return true;
#else
	return false;
#endif

}

FGameplayTagContainer ULomGameFunctionLibrary::GetAbilityInputTag(UAbilitySystemComponent* AbilitySystemComponent, UObject* SourceObject, FGameplayTag InputTagRoot)
{
	FGameplayTagContainer Result;

	if (!IsValid(AbilitySystemComponent) || !InputTagRoot.IsValid()) return Result;

	FScopedAbilityListLock AbilityListLock(*AbilitySystemComponent);
	for (const FGameplayAbilitySpec& Spec : AbilitySystemComponent->GetActivatableAbilities())
	{
		if (Spec.PendingRemove) continue;

		if (!IsValid(Spec.SourceObject.Get())) continue;
		auto SObject = Spec.SourceObject.Get();

		if (SObject != SourceObject) continue;

		const FGameplayTagContainer& SpecTags = Spec.GetDynamicSpecSourceTags();

		for (const FGameplayTag& Tag : SpecTags)
		{
			if (Tag.MatchesTag(InputTagRoot))
			{
				Result.AddTag(Tag);
			}
		}
	}
	return Result;
}
