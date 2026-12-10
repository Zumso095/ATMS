// Fill out your copyright notice in the Description page of Project Settings.


#include "Character/StuckRecoveryComponent.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "TimerManager.h"

// Sets default values for this component's properties
UStuckRecoveryComponent::UStuckRecoveryComponent()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = false;

	SetIsReplicatedByDefault(true);

	// ...
}

TArray<FTransform> UStuckRecoveryComponent::GetRecoveryCandidates() const
{
	TArray<FTransform> Candidates;

	if (!CachedPawn || !CachedPawn->HasAuthority())
	{
		return Candidates;
	}

	const FVector CurrentLocation = CachedPawn->GetActorLocation();
	const float MaxDistanceSquared = FMath::Square(MaxRecoveryDistance);

	Candidates.Reserve(TransformHistory.Num());

	for (const FTransform& Candidate : TransformHistory)
	{
		const float DistanceSquared = FVector::DistSquared(CurrentLocation,Candidate.GetLocation());

		if (DistanceSquared <= MaxDistanceSquared)
		{
			Candidates.Add(Candidate);
		}
	}

	return Candidates;
}

void UStuckRecoveryComponent::ResetRecoveryHistory()
{
	if (!CachedPawn || !CachedPawn->HasAuthority())
	{
		return;
	}

	TransformHistory.Reset();
	TransformHistory.Add(CachedPawn->GetActorTransform());
}

// Called when the game starts
void UStuckRecoveryComponent::BeginPlay()
{
	Super::BeginPlay();

	if (auto Pawn = Cast<APawn>(GetOwner()))
	{
		CachedPawn = Pawn;
	}
	if (CachedPawn)
	{
		if (CachedPawn->HasAuthority())
		{
			ResetRecoveryHistory();
		}
		PreviousLocation = CachedPawn->GetActorLocation();

		if (GetWorld())
		{
			LastEvaluationTime = GetWorld()->GetTimeSeconds();
			GetWorld()->GetTimerManager().SetTimer(DetectionTimerHandle, this, &UStuckRecoveryComponent::EvaluateMovement, CheckInterval, true);
		}
	}
}

void UStuckRecoveryComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(DetectionTimerHandle);
	}
	Super::EndPlay(EndPlayReason);
}

void UStuckRecoveryComponent::ClientRecoveryFinished_Implementation(bool bSuccess)
{
	bRecoveryRequestPending = false;

	if (bSuccess)
	{
		if (CachedPawn)
		{
			PreviousLocation = CachedPawn->GetActorLocation();
		}

		if (UWorld* World = GetWorld())
		{
			LastEvaluationTime = World->GetTimeSeconds();
		}

		SetStuckState(false);
	}
}

void UStuckRecoveryComponent::ServerRequestRecovery_Implementation()
{
	UWorld* World = GetWorld();

	if (!CachedPawn || !CachedPawn->HasAuthority() || !World)
	{
		ClientRecoveryFinished(false);
		return;
	}

	if (bServerRecoveryPending || World->GetTimeSeconds() < ServerNextRecoveryTime || !CanEvaluateStuck() || GetRecoveryCandidates().IsEmpty())
	{
		ClientRecoveryFinished(false);
		return;
	}

	bServerRecoveryPending = true;

	ServerNextRecoveryTime = World->GetTimeSeconds() + RecoveryRetryCooldown;

	RecoveryRequested();
}

void UStuckRecoveryComponent::RequestRecovery()
{
	if (!CachedPawn || !CachedPawn->IsLocallyControlled())
	{
		return;
	}

	if (!bIsStuck || bRecoveryRequestPending)
	{
		return;
	}

	bRecoveryRequestPending = true;
	ServerRequestRecovery();
}

void UStuckRecoveryComponent::CompleteRecovery(bool bSuccess)
{
	if (!bServerRecoveryPending)
	{
		return;
	}

	bServerRecoveryPending = false;

	if (bSuccess)
	{
		if (CachedPawn)
		{
			PreviousLocation = CachedPawn->GetActorLocation();
			ResetRecoveryHistory();
			//LastProgressTransform = CachedPawn->GetActorTransform();
		}

		SetStuckState(false);
	}

	ClientRecoveryFinished(bSuccess);
}


// Called every frame
void UStuckRecoveryComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...
}

void UStuckRecoveryComponent::EvaluateMovement()
{
	if (CachedPawn)
	{
		UWorld* World = GetWorld();
		if (World)
		{
			if (CachedPawn->HasAuthority())
			{
				UpdateRecoveryHistory();
			}

			if (!CachedPawn->IsLocallyControlled())
			{
				if (bHadLocalControl)
				{
					bHadLocalControl = false;
					ResetDetectionState();
				}

				return;
			}

			if (!bHadLocalControl)
			{
				bHadLocalControl = true;

				PreviousLocation = CachedPawn->GetActorLocation();
				//LastProgressTransform = CachedPawn->GetActorTransform();
				LastEvaluationTime = World->GetTimeSeconds();

				return;
			}

			const float currentTime = World->GetTimeSeconds();
			const float deltaSeconds = currentTime - LastEvaluationTime;

			LastEvaluationTime = currentTime;

			const FVector CurrentLocation = CachedPawn->GetActorLocation();
			const FVector DeltaLocation = CurrentLocation - PreviousLocation;
			
			PreviousLocation = CurrentLocation;

			if (deltaSeconds <= KINDA_SMALL_NUMBER)
			{
				return;
			}

			if (!CanEvaluateStuck())
			{
				ResetDetectionState();
				return;
			}

			const FVector InputVector = CachedPawn->GetLastMovementInputVector();
			const float MinInputSquared = FMath::Square(MinInputMagnitude);

			if (InputVector.SizeSquared2D() < MinInputSquared)
			{
				StuckTime = 0.f;
				ProgressRecoveryTime = 0.f;

				if (bIsStuck)
				{
					TimeWithoutInput += deltaSeconds;
					
					if (TimeWithoutInput >= InputReleaseGraceDuration)
					{
						SetStuckState(false);
					}
				}
				return;
			}

			TimeWithoutInput = 0.f;

			const FVector InputDirection = InputVector.GetSafeNormal2D();

			const float ForwardProgress = FVector::DotProduct(DeltaLocation, InputDirection);
			const float RequiredProgress = MinForwardSpeed * deltaSeconds;

			const bool bHasProgress = ForwardProgress >= RequiredProgress;

			if (bHasProgress)
			{
				//LastProgressTransform = CachedPawn->GetActorTransform();
				StuckTime = 0.f;

				if (bIsStuck)
				{
					ProgressRecoveryTime += deltaSeconds;
					
					if (ProgressRecoveryTime >= ProgressConfirmationDuration)
					{
						ProgressRecoveryTime = 0.f;
						SetStuckState(false);
					}
				}
				return;
			}

			ProgressRecoveryTime = 0.f;

			if (!bIsStuck)
			{
				StuckTime += deltaSeconds;

				if (StuckTime >= StuckDuration)
				{
					StuckTime = 0.f;
					SetStuckState(true);
				}
			}
		}

		return;
	}

	return;
}

UAbilitySystemComponent* UStuckRecoveryComponent::RequestAbilitySystemComponent() const
{
	if (CachedPawn)
	{
		if (const IAbilitySystemInterface* ASI = Cast<IAbilitySystemInterface>(CachedPawn))
		{
			if (UAbilitySystemComponent* ASC = ASI->GetAbilitySystemComponent())
			{
				return ASC;
			}
		}

		auto ASC = CachedPawn->FindComponentByClass<UAbilitySystemComponent>();

		if (ASC) return ASC;
	}
	return nullptr;
}

bool UStuckRecoveryComponent::CanEvaluateStuck() const
{
	const UAbilitySystemComponent* ASC = RequestAbilitySystemComponent();
	if (ASC)
	{
		if (DetectionBlockedTags.IsEmpty())
		{
			return true;
		}

		return !ASC->HasAnyMatchingGameplayTags(DetectionBlockedTags);
	}

	return false;

}

void UStuckRecoveryComponent::SetStuckState(bool bNewIsStuck)
{
	if (bIsStuck != bNewIsStuck)
	{
		bIsStuck = bNewIsStuck;
		if (!bIsStuck)
		{
			bRecoveryRequestPending = false;
			StuckTime = 0.f;
			ProgressRecoveryTime = 0.f;
			TimeWithoutInput = 0.f;
		}

		StuckStateChanged(bIsStuck);
	}
}

void UStuckRecoveryComponent::ResetDetectionState()
{
	StuckTime, ProgressRecoveryTime, TimeWithoutInput = 0.f;
	bRecoveryRequestPending = false;
	SetStuckState(false);
}

void UStuckRecoveryComponent::UpdateRecoveryHistory()
{
	if (!CachedPawn || !CachedPawn->HasAuthority())
	{
		return;
	}

	const FTransform CurrentTransform = CachedPawn->GetActorTransform();
	const FVector CurrentLocation = CurrentTransform.GetLocation();

	if (TransformHistory.IsEmpty())
	{
		TransformHistory.Add(CurrentTransform);
		return;
	}

	const FVector LastLocation = TransformHistory[0].GetLocation();

	const float DistanceSquared = FVector::DistSquared(CurrentLocation, LastLocation);

	const float MinDistanceSquared = FMath::Square(MinRecoveryTransformDistance);

	const float MaxStepDistanceSquared = FMath::Square(MaxHistoryStepDistance);

	if (DistanceSquared < MinDistanceSquared)
	{
		return;
	}

	if (DistanceSquared > MaxStepDistanceSquared)
	{
		TransformHistory.Reset();
		TransformHistory.Add(CurrentTransform);
		return;
	}

	TransformHistory.Insert(CurrentTransform, 0);

	const int32 MaxCount = FMath::Max(1, MaxHistorySize);

	if (TransformHistory.Num() > MaxCount)
	{
			TransformHistory.RemoveAt(MaxCount, TransformHistory.Num() - MaxCount);
	}
}

