// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "AsyncAction_IsGameModeReady.generated.h"

class AGameStateBase;
class APlayerController;
class UNetDriver;
class ULomGameModeManagerComponent;
enum class ELomGameModeLoadState : uint8;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FIsGameReadyDelegate);

UCLASS()
class LOMCHARACTERSYSTEM_API UAsyncAction_IsGameModeReady : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintAssignable)
	FIsGameReadyDelegate Ready;

	UPROPERTY(BlueprintAssignable)
	FIsGameReadyDelegate Failed;

	UPROPERTY(BlueprintAssignable)
	FIsGameReadyDelegate Cancelled;

	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject"))
	static UAsyncAction_IsGameModeReady* IsGameModeReady(UObject* WorldContextObject);

	/** Wait for a playable local pawn. Without a controller, use the world's first local controller.
	 * MinPlayers counts replicated PlayerStates, not local controllers. TimeoutSeconds is real time. */
	UFUNCTION(BlueprintCallable, Category = "Lom|Game", meta = (BlueprintInternalUseOnly = "true",
		WorldContext = "WorldContextObject", DisplayName = "Wait for Game Mode and Local Player",
		AdvancedDisplay = "Controller"))
	static UAsyncAction_IsGameModeReady* WaitForGameModeAndLocalPlayer(UObject* WorldContextObject,
		UPARAM(meta = (ClampMin = "1")) int32 MinPlayers = 1, float TimeoutSeconds = 30.0f,
		APlayerController* Controller = nullptr);

	static bool IsLocalPlayerReady(const APlayerController* Controller, int32 MinPlayers = 1);

#if WITH_DEV_AUTOMATION_TESTS
	// Observe the terminal result without adding a reflected receiver to runtime builds.
	TFunction<void(ELomGameModeLoadState)> OnCompletedForTests;
#endif

	void Activate() override;
	void Finish();

private:
	void WatchNetworkFailure();
	bool CheckLocalPlayer(float DeltaSeconds);
	void StartLocalPlayerWait(UWorld& World);
	void HandleGameState(AGameStateBase* GameState);
	void RetryManagerLookup();
	void StopDiscovery();
	void HandleWorldTearDown(UWorld* World);
	void HandleTimeout();
	void Complete(ELomGameModeLoadState Outcome);

	TWeakObjectPtr<UObject> ContextObject;
	TWeakObjectPtr<UWorld> WaitingWorld;
	TWeakObjectPtr<ULomGameModeManagerComponent> Manager;
	FTimerHandle WaitTimer;
	FTimerHandle LookupTimer;
	FDelegateHandle NetworkFailureHandle;
	TWeakObjectPtr<APlayerController> LocalController;
	TWeakObjectPtr<AGameStateBase> ObservedGameState;
	TWeakObjectPtr<UNetDriver> ClientDriver;
	FTSTicker::FDelegateHandle LocalPlayerTicker;
	double LocalPlayerDeadline = 0.0;
	float LocalPlayerTimeout = 0.f;
	// Zero selects the original mode-only action.
	int32 RequiredPlayers = 0;
	bool bActivated = false;
	bool bFinished = false;
};
