// Fill out your copyright notice in the Description page of Project Settings.

#include "LomGameInstance.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/DelayedAutoRegister.h"
#include "UI/LomGameUIManagerSubsystem.h"

// Log once per process, independently of the active map or GameInstance Blueprint.
static FDelayedAutoRegisterHelper GLomBuildLog(EDelayedRegisterRunPhase::EndOfEngineInit, []()
{
	FString ProjectVersion;
	if (!GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), ProjectVersion, GGameIni)
		|| ProjectVersion.IsEmpty())
	{
		ProjectVersion = TEXT("unknown");
	}
	UE_LOG(LogTemp, Display, TEXT("[JBuild] v%s-%s"), *ProjectVersion, TEXT(LOM_BUILD_STAMP));
});

int32 ULomGameInstance::AddLocalPlayer(ULocalPlayer* NewPlayer, FPlatformUserId UserId)
{
	int32 result = Super::AddLocalPlayer(NewPlayer, UserId);
	//const ULomGameUIManagerSubsystem* ms = GetSubsystem<ULomGameUIManagerSubsystem>();
	//GetWorld()->GetSubsystem<ULomGameUIManagerSubsystem>()->ShowMenu(NewPlayer);
	return result;
}

ULomGameInstance::ULomGameInstance(const FObjectInitializer& ObjectInitializer)
	:Super(ObjectInitializer)
{
	bAutoJoinSessionOnAcceptedUserInviteReceived = true;
	bAutoTravelOnAcceptedUserInviteReceived = true;
}
