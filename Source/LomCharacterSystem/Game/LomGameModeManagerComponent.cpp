// Fill out your copyright notice in the Description page of Project Settings.

#include "Game/LomGameModeManagerComponent.h"
#include "LomWorldSettings.h"
#include "LomGameMode.h"
#include "LomGameModeActionSet.h"
#include "LomGameModeDefinition.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFeatureAction.h"
#include "GameFeaturePluginOperationResult.h"
#include "GameFeaturesSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

namespace LomModeLoading
{
	// PIE worlds share the process-wide GameFeatures subsystem.
	struct FPluginUsers
	{
		int32 Count = 0;
		bool bAlreadyActive = false;
	};

	static TMap<FString, FPluginUsers> PluginUsers;
}

ULomGameModeManagerComponent::ULomGameModeManagerComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetIsReplicatedByDefault(true);
}

float ULomGameModeManagerComponent::GetLoadTimeout(UWorld& World)
{
	const UNetDriver* Driver = World.GetNetDriver();
	if (!Driver || Driver->InitialConnectTimeout <= 0.f)
	{
		Driver = GetDefault<UNetDriver>();
	}
	return Driver->InitialConnectTimeout;
}

bool ULomGameModeManagerComponent::IsClientConnectionFailure(UWorld* ExpectedWorld, UWorld* FailedWorld, UNetDriver* Driver)
{
	// A listen server losing one remote player must keep loading for everyone else.
	return ExpectedWorld && ExpectedWorld == FailedWorld && Driver &&
		ExpectedWorld->GetNetDriver() == Driver && ExpectedWorld->GetNetMode() == NM_Client;
}

void ULomGameModeManagerComponent::BeginPlay()
{
	Super::BeginPlay();
	EnsureLoadWatch();
}

void ULomGameModeManagerComponent::EnsureLoadWatch()
{
	if (LoadState != ELomGameModeLoadState::Idle && LoadState != ELomGameModeLoadState::LoadingPlugins)
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown)
	{
		EndGameMode();
		return;
	}
	if (GEngine && !NetworkFailureHandle.IsValid())
	{
		NetworkFailureHandle = GEngine->OnNetworkFailure().AddWeakLambda(this,
			[this](UWorld* FailedWorld, UNetDriver* Driver, ENetworkFailure::Type, const FString&)
			{
				if (IsClientConnectionFailure(GetWorld(), FailedWorld, Driver))
				{
					EndGameMode();
				}
			});
	}

	// Observers share this deadline. A late subscriber or repeated RepNotify cannot extend it.
	if (!World->GetTimerManager().TimerExists(LoadTimer))
	{
		const float Timeout = GetLoadTimeout(*World);
		if (Timeout <= 0.f)
		{
			FailLoad(TEXT("Invalid InitialConnectTimeout for game mode loading"));
			return;
		}
		World->GetTimerManager().SetTimer(LoadTimer, this, &ThisClass::HandleLoadTimeout, Timeout, false);
	}
}

void ULomGameModeManagerComponent::StopLoadWatch()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(LoadTimer);
	}
	if (GEngine && NetworkFailureHandle.IsValid())
	{
		GEngine->OnNetworkFailure().Remove(NetworkFailureHandle);
	}
	NetworkFailureHandle.Reset();
}

void ULomGameModeManagerComponent::Init()
{
	if (LoadState != ELomGameModeLoadState::Idle || !GetOwner() || !GetOwner()->HasAuthority())
	{
		return;
	}

	ALomGameMode* Mode = GetGameMode<ALomGameMode>();
	ALomWorldSettings* Settings = Mode ? Cast<ALomWorldSettings>(Mode->GetWorldSettings()) : nullptr;
	if (!Settings)
	{
		FailLoad(TEXT("Missing LomGameMode or LomWorldSettings"));
		return;
	}
	SetGameModeDefinition(Settings->GetDefaultGameModeDefinition());
}

void ULomGameModeManagerComponent::SetGameModeDefinition(ULomGameModeDefinition* GameModeDefinition)
{
	if (LoadState != ELomGameModeLoadState::Idle)
	{
		return;
	}
	CurrentGameModeDefinition = GameModeDefinition;
	StartGameMode();
}

void ULomGameModeManagerComponent::StartGameMode()
{
	if (LoadState != ELomGameModeLoadState::Idle)
	{
		return;
	}
	if (!GetOwner())
	{
		FailLoad(TEXT("Missing game state owner"));
		return;
	}
	if (!GetOwner()->HasAuthority() && ServerOutcome != ELomGameModeLoadState::Ready)
	{
		EnsureLoadWatch();
		return;
	}
	if (!IsValid(CurrentGameModeDefinition))
	{
		FailLoad(TEXT("Missing DefaultGameModeDefinition"));
		return;
	}

	EnsureLoadWatch();
	if (LoadState != ELomGameModeLoadState::Idle)
	{
		return;
	}
	LoadState = ELomGameModeLoadState::LoadingPlugins;
	const uint32 Attempt = ++LoadAttempt;
	UGameFeaturesSubsystem& Features = UGameFeaturesSubsystem::Get();
	TArray<FString> URLs;
	auto Collect = [&](const TArray<FString>& Names)
	{
		for (const FString& Name : Names)
		{
			FString URL;
			if (Name.IsEmpty() || !Features.GetPluginURLByName(Name, URL) || URL.IsEmpty())
			{
				FailLoad(FString::Printf(TEXT("Unknown required plugin '%s'"), *Name));
				return false;
			}
			if (!PendingPlugins.Contains(URL))
			{
				PendingPlugins.Add(URL, Name);
				URLs.Add(URL);
			}
		}
		return true;
	};

	if (!Collect(CurrentGameModeDefinition->PluginsToEnable))
	{
		return;
	}
	for (ULomGameModeActionSet* Set : CurrentGameModeDefinition->GameFeatureActionSets)
	{
		if (!IsValid(Set))
		{
			FailLoad(TEXT("Null entry in GameFeatureActionSets"));
			return;
		}
		if (!Collect(Set->PluginsToEnable))
		{
			return;
		}
	}

	if (URLs.IsEmpty())
	{
		GameModeLoadCompleted();
		return;
	}

	// The callback can run inline, including for a plugin that is already active.
	for (const FString& URL : URLs)
	{
		if (LoadState != ELomGameModeLoadState::LoadingPlugins || Attempt != LoadAttempt)
		{
			break;
		}
		auto& Users = LomModeLoading::PluginUsers.FindOrAdd(URL);
		if (Users.Count++ == 0)
		{
			Users.bAlreadyActive = Features.IsGameFeaturePluginActive(URL, true);
		}
		RequestedPlugins.Add(URL);
		Features.LoadAndActivateGameFeaturePlugin(URL,
			FGameFeaturePluginLoadComplete::CreateUObject(this, &ThisClass::HandlePluginResult, URL, Attempt));
	}
}

void ULomGameModeManagerComponent::HandlePluginResult(const UE::GameFeatures::FResult& Result, FString URL, uint32 Attempt)
{
	FString Name;
	if (LoadState != ELomGameModeLoadState::LoadingPlugins || Attempt != LoadAttempt ||
		!PendingPlugins.RemoveAndCopyValue(URL, Name))
	{
		return;
	}
	if (Result.HasError())
	{
		FailLoad(FString::Printf(TEXT("Activation failed for '%s' (%s): %s"), *Name, *URL, *Result.GetError()));
		return;
	}
	PluginLoadCompleted(Result);
}

void ULomGameModeManagerComponent::PluginLoadCompleted(const UE::GameFeatures::FResult& Result)
{
	if (LoadState != ELomGameModeLoadState::LoadingPlugins)
	{
		return;
	}
	if (Result.HasError())
	{
		FailLoad(Result.GetError());
		return;
	}
	if (PendingPlugins.IsEmpty())
	{
		GameModeLoadCompleted();
	}
}

void ULomGameModeManagerComponent::GameModeLoadCompleted()
{
	if (LoadState != ELomGameModeLoadState::LoadingPlugins || !PendingPlugins.IsEmpty())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown)
	{
		EndGameMode();
		return;
	}
	World->GetTimerManager().ClearTimer(LoadTimer);
	const FWorldContext* WorldContext = GEngine ? GEngine->GetWorldContextFromWorld(World) : nullptr;
	if (!WorldContext || !IsValid(CurrentGameModeDefinition))
	{
		FailLoad(TEXT("Lost world context or mode definition during activation"));
		return;
	}

	LoadState = ELomGameModeLoadState::ApplyingActions;
	ActivationWorldHandle = WorldContext->ContextHandle;
	FGameFeatureActivatingContext Context;
	Context.SetRequiredWorldContextHandle(ActivationWorldHandle);
	ActivateActions(CurrentGameModeDefinition->GameFeatureActions, Context);
	if (LoadState != ELomGameModeLoadState::ApplyingActions)
	{
		return;
	}
	for (ULomGameModeActionSet* Set : CurrentGameModeDefinition->GameFeatureActionSets)
	{
		if (LoadState != ELomGameModeLoadState::ApplyingActions)
		{
			return;
		}
		if (!IsValid(Set))
		{
			FailLoad(TEXT("Lost action set during activation"));
			return;
		}
		ActivateActions(Set->GameFeatureActions, Context);
	}
	if (LoadState != ELomGameModeLoadState::ApplyingActions)
	{
		return;
	}
	StopLoadWatch();
	LoadState = ELomGameModeLoadState::Ready;
	IsGameModeDefReady = true;
	if (GetOwner()->HasAuthority())
	{
		ServerOutcome = LoadState;
	}
	OnLoadEnded.Broadcast(ELomGameModeLoadState::Ready);
	if (IsGameModeDefReady)
	{
		OnGameModeDefinitionReady.Broadcast();
	}
}

void ULomGameModeManagerComponent::HandleLoadTimeout()
{
	if (LoadState == ELomGameModeLoadState::LoadingPlugins)
	{
		FailLoad(TEXT("Timed out activating required game feature plugins"));
	}
	else if (LoadState == ELomGameModeLoadState::Idle)
	{
		if (ServerOutcome == ELomGameModeLoadState::Ready && !IsValid(CurrentGameModeDefinition))
		{
			FailLoad(TEXT("Server ready but replicated game mode definition did not resolve"));
		}
		else if (GetOwner() && !GetOwner()->HasAuthority())
		{
			FailLoad(TEXT("Timed out waiting for server game mode outcome"));
		}
		else
		{
			FailLoad(TEXT("Timed out waiting for game mode initialization"));
		}
	}
}

void ULomGameModeManagerComponent::FailLoad(const FString& Reason)
{
	if (LoadState == ELomGameModeLoadState::Failed || LoadState == ELomGameModeLoadState::Cancelled ||
		LoadState == ELomGameModeLoadState::Ready)
	{
		return;
	}
	LoadState = ELomGameModeLoadState::Failed;
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		ServerOutcome = LoadState;
	}
	UE_LOG(LogGameMode, Error, TEXT("Mode load failed in %s (%s): %s"),
		*GetNameSafe(GetWorld()), *GetNameSafe(CurrentGameModeDefinition), *Reason);
	ReleaseResources();
	OnLoadEnded.Broadcast(ELomGameModeLoadState::Failed);
}

void ULomGameModeManagerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	EndGameMode();
	Super::EndPlay(EndPlayReason);
}

void ULomGameModeManagerComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	// A request or RepNotify can start the watch before BeginPlay, when EndPlay isn't guaranteed.
	if (LoadTimer.IsValid() || NetworkFailureHandle.IsValid() || LoadState == ELomGameModeLoadState::Ready)
	{
		EndGameMode();
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void ULomGameModeManagerComponent::EndGameMode()
{
	if (LoadState == ELomGameModeLoadState::Cancelled || LoadState == ELomGameModeLoadState::Failed)
	{
		return;
	}
	const bool bWasPending = LoadState != ELomGameModeLoadState::Ready;
	LoadState = ELomGameModeLoadState::Cancelled;
	IsGameModeDefReady = false;
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		ServerOutcome = LoadState;
	}
	ReleaseResources();
	if (bWasPending)
	{
		OnLoadEnded.Broadcast(ELomGameModeLoadState::Cancelled);
	}
}

void ULomGameModeManagerComponent::ReleaseResources()
{
	++LoadAttempt;
	PendingPlugins.Reset();
	StopLoadWatch();
	if (!AppliedActions.IsEmpty())
	{
		FGameFeatureDeactivatingContext Context(TEXT(""), [](FStringView) {});
		Context.SetRequiredWorldContextHandle(ActivationWorldHandle);
		DeactivateActions(AppliedActions, Context);
		AppliedActions.Reset();
	}
	for (const FString& URL : RequestedPlugins)
	{
		auto& Users = LomModeLoading::PluginUsers.FindChecked(URL);
		if (--Users.Count == 0)
		{
			const bool bDeactivate = !Users.bAlreadyActive;
			LomModeLoading::PluginUsers.Remove(URL);
			if (bDeactivate)
			{
				UGameFeaturesSubsystem::Get().DeactivateGameFeaturePlugin(URL);
			}
		}
	}
	RequestedPlugins.Reset();
}

void ULomGameModeManagerComponent::ActivateActions(TArray<UGameFeatureAction*>& Actions, FGameFeatureActivatingContext& Context)
{
	for (UGameFeatureAction* Action : Actions)
	{
		if (LoadState != ELomGameModeLoadState::ApplyingActions)
		{
			return;
		}
		if (IsValid(Action))
		{
			Action->OnGameFeatureRegistering();
			if (LoadState == ELomGameModeLoadState::ApplyingActions)
			{
				Action->OnGameFeatureLoading();
			}
			if (LoadState != ELomGameModeLoadState::ApplyingActions)
			{
				Action->OnGameFeatureUnregistering();
				return;
			}
			AppliedActions.Add(Action);
			Action->OnGameFeatureActivating(Context);
		}
	}
}

void ULomGameModeManagerComponent::DeactivateActions(TArray<UGameFeatureAction*>& Actions, FGameFeatureDeactivatingContext& Context)
{
	for (UGameFeatureAction* Action : Actions)
	{
		if (IsValid(Action))
		{
			Action->OnGameFeatureDeactivating(Context);
			Action->OnGameFeatureUnregistering();
		}
	}
}

void ULomGameModeManagerComponent::OnRep_CurrentGameModeDefinition()
{
	OnRep_ServerOutcome();
}

void ULomGameModeManagerComponent::OnRep_ServerOutcome()
{
	if (ServerOutcome == ELomGameModeLoadState::Failed)
	{
		FailLoad(TEXT("Server rejected game mode initialization"));
	}
	else if (ServerOutcome == ELomGameModeLoadState::Cancelled)
	{
		EndGameMode();
	}
	else if (ServerOutcome == ELomGameModeLoadState::Ready && IsValid(CurrentGameModeDefinition))
	{
		StartGameMode();
	}
	else
	{
		// The outcome and the replicated object reference may arrive in either order.
		EnsureLoadWatch();
	}
}

void ULomGameModeManagerComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, CurrentGameModeDefinition);
	DOREPLIFETIME(ThisClass, ServerOutcome);
}
