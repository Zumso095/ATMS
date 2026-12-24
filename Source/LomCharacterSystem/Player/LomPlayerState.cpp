// Fill out your copyright notice in the Description page of Project Settings.


#include "LomPlayerState.h"
#include "Components/GameFrameworkComponentManager.h"
#include <Net\UnrealNetwork.h>

float ALomPlayerState::GetNetPriority(const FVector& ViewPos, const FVector& ViewDir, AActor* Viewer,
	AActor* ViewTarget, UActorChannel* InChannel, float Time, bool bLowBandwidth)
{
	const float Priority = Super::GetNetPriority(ViewPos, ViewDir, Viewer, ViewTarget, InChannel, Time, bLowBandwidth);
	// Joining clients need the roster before the initial backlog of replicated level items.
	// Once this connection has a channel, ordinary PlayerState updates keep their usual priority.
	constexpr float InitialPriorityMultiplier = 16.f;
	return InChannel ? Priority : Priority * InitialPriorityMultiplier;
}

void ALomPlayerState::PreInitializeComponents()
{
	Super::PreInitializeComponents();
	UGameFrameworkComponentManager::AddGameFrameworkComponentReceiver(this);
	
}

void ALomPlayerState::BeginPlay()
{
	UGameFrameworkComponentManager::SendGameFrameworkComponentExtensionEvent(this, UGameFrameworkComponentManager::NAME_GameActorReady);
	Super::BeginPlay();
}

void ALomPlayerState::EndPlay(EEndPlayReason::Type EndPlayReason)
{
	UGameFrameworkComponentManager::RemoveGameFrameworkComponentReceiver(this);
	Super::EndPlay(EndPlayReason);
}

void ALomPlayerState::GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, TagStackContainer);
}



int32 ALomPlayerState::GetTagStackCount(FGameplayTag Tag)
{
	return TagStackContainer.GetTagStackCount(Tag);
}

void ALomPlayerState::AddTagStack(FGameplayTag Tag, int32 Count)
{
	TagStackContainer.AddTagStack(Tag, Count);
}

void ALomPlayerState::OverrideTagStack(FGameplayTag Tag, int32 Count)
{
	TagStackContainer.OverrideTagStack(Tag, Count);
}

bool ALomPlayerState::ContainsTagStack(FGameplayTag Tag)
{
	return TagStackContainer.ContainsTagStack(Tag);
}

void ALomPlayerState::RemoveTagStack(FGameplayTag Tag, int32 Count)
{
	TagStackContainer.RemoveTagStack(Tag, Count);
}
