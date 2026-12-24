// Fill out your copyright notice in the Description page of Project Settings.

#include "Game/AsyncAction_IsGameModeReady.h"
#include "LomGameModeManagerComponent.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "TimerManager.h"

namespace LomLocalPlayerWait
{
	static bool IsLeavingWorld(UWorld* World)
	{
		if (!IsValid(World) || World->bIsTearingDown || World->IsInSeamlessTravel() || !World->NextURL.IsEmpty())
		{
			return true;
		}
		const FWorldContext* Context = GEngine ? GEngine->GetWorldContextFromWorld(World) : nullptr;
		return Context && !Context->TravelURL.IsEmpty();
	}
}

UAsyncAction_IsGameModeReady* UAsyncAction_IsGameModeReady::IsGameModeReady(UObject* WorldContextObject)
{
	UAsyncAction_IsGameModeReady* Action = NewObject<UAsyncAction_IsGameModeReady>();
	Action->ContextObject = WorldContextObject;
	if (GEngine && IsValid(WorldContextObject))
	{
		UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull);
		if (IsValid(World))
		{
			Action->WaitingWorld = World;
			Action->RegisterWithGameInstance(World);
		}
	}
	return Action;
}

UAsyncAction_IsGameModeReady* UAsyncAction_IsGameModeReady::WaitForGameModeAndLocalPlayer(
	UObject* WorldContextObject, int32 MinPlayers, float TimeoutSeconds, APlayerController* Controller)
{
	UAsyncAction_IsGameModeReady* Action = IsGameModeReady(WorldContextObject);
	Action->RequiredPlayers = FMath::Max(1, MinPlayers);
	Action->LocalPlayerTimeout = TimeoutSeconds;
	Action->LocalController = Controller;
	return Action;
}

bool UAsyncAction_IsGameModeReady::IsLocalPlayerReady(const APlayerController* Controller, int32 MinPlayers)
{
	if (!IsValid(Controller) || !Controller->IsLocalController())
	{
		return false;
	}
	UWorld* World = Controller->GetWorld();
	if (LomLocalPlayerWait::IsLeavingWorld(World) || World->GetNetMode() == NM_DedicatedServer)
	{
		return false;
	}
	// A pending connection may still be completing in the destination world.
	const FWorldContext* Context = GEngine ? GEngine->GetWorldContextFromWorld(World) : nullptr;
	if (Context && Context->PendingNetGame != nullptr)
	{
		return false;
	}
	const AGameStateBase* State = World->GetGameState();
	const ULomGameModeManagerComponent* Mode = IsValid(State)
		? State->FindComponentByClass<ULomGameModeManagerComponent>() : nullptr;
	if (!IsValid(Mode) || Mode->GetLoadState() != ELomGameModeLoadState::Ready || !Mode->IsGameModeDefReady)
	{
		return false;
	}

	const APlayerState* Player = Controller->GetPlayerState<APlayerState>();
	const APawn* Pawn = Controller->GetPawn();
	if (!IsValid(Player) || !IsValid(Pawn) || Pawn->GetController() != Controller ||
		Pawn->GetWorld() != World || Pawn->GetPlayerState() != Player)
	{
		return false;
	}

	int32 Count = 0;
	bool bFoundLocalPlayer = false;
	for (const APlayerState* Entry : State->PlayerArray)
	{
		if (IsValid(Entry) && Entry->GetWorld() == World)
		{
			++Count;
			bFoundLocalPlayer |= Entry == Player;
		}
	}
	return bFoundLocalPlayer && Count >= FMath::Max(1, MinPlayers);
}

void UAsyncAction_IsGameModeReady::WatchNetworkFailure()
{
	if (GEngine && !NetworkFailureHandle.IsValid())
	{
		NetworkFailureHandle = GEngine->OnNetworkFailure().AddWeakLambda(this,
			[this](UWorld* FailedWorld, UNetDriver* Driver, ENetworkFailure::Type, const FString&)
			{
				if (ULomGameModeManagerComponent::IsClientConnectionFailure(WaitingWorld.Get(), FailedWorld, Driver))
				{
					Complete(ELomGameModeLoadState::Cancelled);
				}
			});
	}
}

void UAsyncAction_IsGameModeReady::StartLocalPlayerWait(UWorld& World)
{
	if (World.GetNetMode() == NM_DedicatedServer || !FMath::IsFinite(LocalPlayerTimeout) || LocalPlayerTimeout <= 0.f)
	{
		UE_LOG(LogGameMode, Warning, TEXT("Local player wait requires a non-dedicated world and a positive finite timeout"));
		Complete(ELomGameModeLoadState::Failed);
		return;
	}
	LocalPlayerDeadline = FPlatformTime::Seconds() + LocalPlayerTimeout;
	WatchNetworkFailure();
	// PlayerArray and the pawn's PlayerState can replicate independently of possession and mode readiness.
	// Use real time so even a paused world has a bounded wait.
	if (CheckLocalPlayer(0.f))
	{
		LocalPlayerTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &ThisClass::CheckLocalPlayer), FMath::Min(0.1f, LocalPlayerTimeout));
	}
}

bool UAsyncAction_IsGameModeReady::CheckLocalPlayer(float)
{
	if (bFinished)
	{
		return false;
	}
	UWorld* World = WaitingWorld.Get();
	if (LomLocalPlayerWait::IsLeavingWorld(World) || !ContextObject.IsValid() ||
		LocalController.IsStale() || (LocalController.IsValid() && LocalController->GetWorld() != World) ||
		ClientDriver.IsStale() || (ClientDriver.IsValid() && ClientDriver.Get() != World->GetNetDriver()))
	{
		Complete(ELomGameModeLoadState::Cancelled);
		return false;
	}
	if (World->GetNetMode() == NM_Client)
	{
		ClientDriver = World->GetNetDriver();
	}

	AGameStateBase* State = World->GetGameState();
	ULomGameModeManagerComponent* Mode = IsValid(State)
		? State->FindComponentByClass<ULomGameModeManagerComponent>() : nullptr;
	if (ObservedGameState.IsStale() || (ObservedGameState.IsValid() && ObservedGameState.Get() != State) ||
		Manager.IsStale() || (Manager.IsValid() && Manager.Get() != Mode))
	{
		Complete(ELomGameModeLoadState::Cancelled);
		return false;
	}
	ObservedGameState = State;
	Manager = Mode;
	if (IsValid(Mode))
	{
		const ELomGameModeLoadState Outcome = Mode->GetLoadState();
		if (Outcome == ELomGameModeLoadState::Failed || Outcome == ELomGameModeLoadState::Cancelled)
		{
			Complete(Outcome);
			return false;
		}
	}
	if (!LocalController.IsValid())
	{
		for (auto It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Candidate = It->Get();
			if (IsValid(Candidate) && Candidate->IsLocalController())
			{
				LocalController = Candidate;
				break;
			}
		}
	}
	if (FPlatformTime::Seconds() >= LocalPlayerDeadline)
	{
		UE_LOG(LogGameMode, Warning, TEXT("Timed out waiting for local player in %s (minimum players: %d)"),
			*GetNameSafe(World), RequiredPlayers);
		Complete(ELomGameModeLoadState::Failed);
		return false;
	}
	if (IsLocalPlayerReady(LocalController.Get(), RequiredPlayers))
	{
		Complete(ELomGameModeLoadState::Ready);
		return false;
	}
	return true;
}

void UAsyncAction_IsGameModeReady::Activate()
{
	if (bActivated || bFinished)
	{
		return;
	}
	bActivated = true;
	Super::Activate();

	UWorld* World = WaitingWorld.Get();
	if (!World)
	{
		UE_LOG(LogGameMode, Error, TEXT("IsGameModeReady requires a valid world"));
		Complete(ELomGameModeLoadState::Failed);
		return;
	}
	if (World->bIsTearingDown || !ContextObject.IsValid())
	{
		Complete(ELomGameModeLoadState::Cancelled);
		return;
	}

	FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &ThisClass::HandleWorldTearDown);
	if (RequiredPlayers > 0)
	{
		StartLocalPlayerWait(*World);
		return;
	}
	World->GameStateSetEvent.AddUObject(this, &ThisClass::HandleGameState);
	HandleGameState(World->GetGameState());
	if (!bFinished && !Manager.IsValid())
	{
		WatchNetworkFailure();
		const float Timeout = ULomGameModeManagerComponent::GetLoadTimeout(*World);
		if (Timeout <= 0.f)
		{
			UE_LOG(LogGameMode, Error, TEXT("Invalid InitialConnectTimeout for IsGameModeReady"));
			Complete(ELomGameModeLoadState::Failed);
			return;
		}
		World->GetTimerManager().SetTimer(WaitTimer, this, &ThisClass::HandleTimeout, Timeout, false);
	}
}

void UAsyncAction_IsGameModeReady::HandleGameState(AGameStateBase* GameState)
{
	if (bFinished)
	{
		return;
	}
	if (ULomGameModeManagerComponent* Previous = Manager.Get())
	{
		if (Previous->GetOwner() != GameState)
		{
			Complete(ELomGameModeLoadState::Cancelled);
		}
		return;
	}
	if (!IsValid(GameState))
	{
		return;
	}

	ULomGameModeManagerComponent* ModeManager = GameState->FindComponentByClass<ULomGameModeManagerComponent>();
	if (!IsValid(ModeManager))
	{
		// GameStateSetEvent does not fire again when a component is added to the same actor.
		if (UWorld* World = WaitingWorld.Get())
		{
			if (!World->GetTimerManager().TimerExists(LookupTimer))
			{
				World->GetTimerManager().SetTimer(LookupTimer, this, &ThisClass::RetryManagerLookup, 0.1f, true);
			}
		}
		return;
	}
	StopDiscovery();
	Manager = ModeManager;
	ModeManager->OnLoadEnded.AddUObject(this, &ThisClass::Complete);
	ModeManager->EnsureLoadWatch();
	if (!bFinished)
	{
		Complete(ModeManager->GetLoadState());
	}
}

void UAsyncAction_IsGameModeReady::RetryManagerLookup()
{
	UWorld* World = WaitingWorld.Get();
	if (!World || World->bIsTearingDown || !ContextObject.IsValid())
	{
		Complete(ELomGameModeLoadState::Cancelled);
		return;
	}
	HandleGameState(World->GetGameState());
}

void UAsyncAction_IsGameModeReady::StopDiscovery()
{
	if (UWorld* World = WaitingWorld.Get())
	{
		World->GetTimerManager().ClearTimer(WaitTimer);
		World->GetTimerManager().ClearTimer(LookupTimer);
	}
	if (GEngine && NetworkFailureHandle.IsValid())
	{
		GEngine->OnNetworkFailure().Remove(NetworkFailureHandle);
	}
	NetworkFailureHandle.Reset();
}

void UAsyncAction_IsGameModeReady::HandleWorldTearDown(UWorld* World)
{
	if (World == WaitingWorld.Get())
	{
		Complete(ELomGameModeLoadState::Cancelled);
	}
}

void UAsyncAction_IsGameModeReady::HandleTimeout()
{
	// A component could have appeared since the last lookup, just before the deadline.
	RetryManagerLookup();
	if (bFinished || Manager.IsValid())
	{
		return;
	}
	UWorld* World = WaitingWorld.Get();
	UE_LOG(LogGameMode, Error, TEXT("Timed out waiting for %s in %s"),
		World && World->GetGameState() ? TEXT("game mode manager") : TEXT("GameState"), *GetNameSafe(World));
	Complete(ELomGameModeLoadState::Failed);
}

void UAsyncAction_IsGameModeReady::Finish()
{
	if (RequiredPlayers > 0)
	{
		if (bActivated)
		{
			CheckLocalPlayer(0.f);
		}
		return;
	}
	Complete(ELomGameModeLoadState::Ready);
}

void UAsyncAction_IsGameModeReady::Complete(ELomGameModeLoadState Outcome)
{
	if (bFinished || (Outcome != ELomGameModeLoadState::Ready && Outcome != ELomGameModeLoadState::Failed &&
		Outcome != ELomGameModeLoadState::Cancelled))
	{
		return;
	}

	bFinished = true;
	if (LocalPlayerTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(LocalPlayerTicker);
		LocalPlayerTicker.Reset();
	}
	StopDiscovery();
	FWorldDelegates::OnWorldBeginTearDown.RemoveAll(this);
	if (UWorld* World = WaitingWorld.Get())
	{
		World->GameStateSetEvent.RemoveAll(this);
		if (World->bIsTearingDown || !ContextObject.IsValid())
		{
			Outcome = ELomGameModeLoadState::Cancelled;
		}
	}
	else if (WaitingWorld.IsStale())
	{
		Outcome = ELomGameModeLoadState::Cancelled;
	}
	if (ULomGameModeManagerComponent* ModeManager = Manager.Get())
	{
		ModeManager->OnLoadEnded.RemoveAll(this);
	}

	if (Outcome == ELomGameModeLoadState::Ready)
	{
		Ready.Broadcast();
	}
	else if (Outcome == ELomGameModeLoadState::Failed)
	{
		Failed.Broadcast();
	}
	else
	{
		Cancelled.Broadcast();
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (OnCompletedForTests)
	{
		OnCompletedForTests(Outcome);
	}
#endif
	SetReadyToDestroy();
}
