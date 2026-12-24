// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/GameStateComponent.h"
#include "LomGameModeManagerComponent.generated.h"

namespace UE::GameFeatures { struct FResult; }

class ULomGameModeDefinition;
class UGameFeatureAction;
class UNetDriver;
struct FGameFeatureDeactivatingContext;
struct FGameFeatureActivatingContext;

DECLARE_MULTICAST_DELEGATE(FOnGameModeDefeinitionReadyDelegate);

UENUM()
enum class ELomGameModeLoadState : uint8
{
	Idle,
	LoadingPlugins,
	ApplyingActions,
	Ready,
	Failed,
	Cancelled
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnLomGameModeLoadEnded, ELomGameModeLoadState);

UCLASS()
class LOMCHARACTERSYSTEM_API ULomGameModeManagerComponent : public UGameStateComponent
{
	GENERATED_BODY()

public:
	FOnGameModeDefeinitionReadyDelegate OnGameModeDefinitionReady;
	FOnLomGameModeLoadEnded OnLoadEnded;
	ULomGameModeManagerComponent(const FObjectInitializer& ObjectInitializer);
	virtual void Init();
	virtual void StartGameMode();
	virtual void SetGameModeDefinition(ULomGameModeDefinition* GameModeDefinition);
	virtual void EndGameMode();
	void ActivateActions(TArray<UGameFeatureAction*>& Actions, FGameFeatureActivatingContext& Context);
	void DeactivateActions(TArray<UGameFeatureAction*>& Actions, FGameFeatureDeactivatingContext& Context);

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

	UPROPERTY(ReplicatedUsing = OnRep_CurrentGameModeDefinition)
	ULomGameModeDefinition* CurrentGameModeDefinition = nullptr;

	void PluginLoadCompleted(const UE::GameFeatures::FResult& Result);
	void GameModeLoadCompleted();
	bool IsGameModeDefReady = false;

	ELomGameModeLoadState GetLoadState() const { return LoadState; }
	static float GetLoadTimeout(UWorld& World);

private:
	friend class UAsyncAction_IsGameModeReady;

	void EnsureLoadWatch();
	void StopLoadWatch();
	static bool IsClientConnectionFailure(UWorld* ExpectedWorld, UWorld* FailedWorld, UNetDriver* Driver);

	UFUNCTION()
	void OnRep_CurrentGameModeDefinition();

	// Only the server's terminal outcome travels over the network. Local activation is independent.
	UPROPERTY(ReplicatedUsing = OnRep_ServerOutcome)
	ELomGameModeLoadState ServerOutcome = ELomGameModeLoadState::Idle;

	UFUNCTION()
	void OnRep_ServerOutcome();

	void HandlePluginResult(const UE::GameFeatures::FResult& Result, FString URL, uint32 Attempt);
	void FailLoad(const FString& Reason);
	void HandleLoadTimeout();
	void ReleaseResources();

	ELomGameModeLoadState LoadState = ELomGameModeLoadState::Idle;
	uint32 LoadAttempt = 0;
	FTimerHandle LoadTimer;
	FDelegateHandle NetworkFailureHandle;
	TMap<FString, FString> PendingPlugins;
	TArray<FString> RequestedPlugins;
	FName ActivationWorldHandle;

	UPROPERTY(Transient)
	TArray<UGameFeatureAction*> AppliedActions;
};
