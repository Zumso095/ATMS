// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "StuckRecoveryComponent.generated.h"

class APawn;
class UAbilitySystemComponent;

UCLASS(Blueprintable, BlueprintType, ClassGroup=(Custom), meta=(BlueprintSpawnableComponent) )
class LOMCHARACTERSYSTEM_API UStuckRecoveryComponent : public UActorComponent
{
	GENERATED_BODY()

public:	
	// Sets default values for this component's properties
	UStuckRecoveryComponent();

	UFUNCTION(BlueprintCallable)
	void RequestRecovery();

	UFUNCTION(BlueprintCallable)
	void CompleteRecovery(bool bSuccess);

	UFUNCTION(BlueprintPure)
	bool IsStuck() const { return bIsStuck; }

	//UFUNCTION(BlueprintPure)
	//FTransform GetLastProgressTransform() const { return LastProgressTransform; }

	UFUNCTION(BlueprintPure)
	TArray<FTransform> GetRecoveryCandidates() const;

	UFUNCTION(BlueprintCallable)
	void ResetRecoveryHistory();

protected:
	// Called when the game starts
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION(BlueprintImplementableEvent)
	void StuckStateChanged(bool bNewIsStuck);

	UFUNCTION(BlueprintImplementableEvent)
	void RecoveryRequested();

	UFUNCTION(BlueprintImplementableEvent)
	void RecoveryFinished(bool bSuccess);

	UFUNCTION(Server, Reliable)
	void ServerRequestRecovery();

	UFUNCTION(Client, Reliable)
	void ClientRecoveryFinished(bool bSuccess);

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	FGameplayTagContainer DetectionBlockedTags;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	int MaxHistorySize = 5;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	float MinRecoveryTransformDistance = 50.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	float MaxHistoryStepDistance = 400.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	float MaxRecoveryDistance = 300.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.02"))
	float CheckInterval = 0.1f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MinInputMagnitude = 0.15f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.1"))
	float MinForwardSpeed = 10.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.1"))
	float StuckDuration = 1.75f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	float ProgressConfirmationDuration = 0.25f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	float InputReleaseGraceDuration = 5.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	float RecoveryRetryCooldown = 1.0f;


public:	
	// Called every frame
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private: 

	void EvaluateMovement();

	UAbilitySystemComponent* RequestAbilitySystemComponent() const;

	bool CanEvaluateStuck() const;

	void SetStuckState(bool bNewIsStuck);

	void ResetDetectionState();

	void UpdateRecoveryHistory();

	FTimerHandle DetectionTimerHandle;

	UPROPERTY()
	APawn* CachedPawn;

	FVector PreviousLocation = FVector::ZeroVector;
	
	UPROPERTY(Transient)
	TArray<FTransform> TransformHistory;

	float LastEvaluationTime = 0.0f;

	float StuckTime = 0.0f;
	float ProgressRecoveryTime = 0.0f;
	float TimeWithoutInput = 0.0f;

	float NextRecoveryRequestTime = 0.0f;

	bool bIsStuck = false;
	bool bRecoveryRequestPending = false;

	float ServerNextRecoveryTime = 0.0f;
	bool bServerRecoveryPending = false;

	bool bHadLocalControl = false;

		
};
