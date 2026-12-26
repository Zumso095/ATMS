#include "AI/StateTree/LomStateTreeTask_ReturnToHabitat.h"

#include "AI/LomAIHabitat.h"
#include "AI/LomAIController.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "StateTreeExecutionContext.h"

FVector FLomReturnToHabitatInstanceData::PointAlongRoute(TConstArrayView<FVector> Points, float Distance)
{
	if (Points.IsEmpty()) return FVector::ZeroVector;
	if (Distance <= 0.f) return Points.Last();
	double Remaining = Distance;
	for (int32 Index = 1; Index < Points.Num(); ++Index)
	{
		const FVector Segment = Points[Index] - Points[Index - 1];
		const double Length = Segment.Size();
		if (Length > UE_SMALL_NUMBER && Remaining < Length)
		{
			return Points[Index - 1] + Segment * (Remaining / Length);
		}
		Remaining -= Length;
	}
	return Points.Last();
}

namespace LomHabitat
{
	using FData = FLomReturnToHabitatInstanceData;

	static void CancelOwnMove(FData& Data)
	{
		if (Data.RequestId.IsValid() && IsValid(Data.AIController))
		{
			UPathFollowingComponent* Path = Data.AIController->GetPathFollowingComponent();
			if (Path && Path->GetCurrentRequestId() == Data.RequestId)
			{
				Path->AbortMove(*Data.AIController, FPathFollowingResultFlags::OwnerFinished, Data.RequestId);
			}
		}
		Data.RequestId = FAIRequestID::InvalidRequest;
	}

	static EStateTreeRunStatus Retry(FData& Data, const FLomAIHabitatData& Home, const TCHAR* Reason)
	{
		CancelOwnMove(Data);
		Data.bHasDestination = false;
		++Data.Failures;
		if (Data.Exhausted())
		{
			// Exit to Rest; the next attempt is interruptible by the normal threat transitions.
			if (auto* AI = Cast<ALomAIController>(Data.AIController))
			{
				const double Resume = AI->GetWorld()->GetTimeSeconds() + FMath::Max(1.f, Data.RetryPause);
				AI->ResumeAt = FMath::Max<double>(AI->ResumeAt, Resume);
			}
			if (Home.bTrace) UE_LOG(LogTemp, Display, TEXT("[HabitatAI] %s waiting after %s"), *GetNameSafe(Data.Pawn.Get()), Reason);
			return EStateTreeRunStatus::Failed;
		}
		Data.RetryIn = FMath::FRandRange(0.25f, 0.6f);
		if (Home.bTrace)
		{
			UE_LOG(LogTemp, Display, TEXT("[HabitatAI] %s | %s, retry %.2fs"), *GetNameSafe(Data.Pawn.Get()), Reason, Data.RetryIn);
		}
		return EStateTreeRunStatus::Running;
	}
}

EStateTreeRunStatus FLomStateTreeTask_ReturnToHabitat::EnterState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	AAIController* AI = Data.AIController;
	APawn* Pawn = IsValid(AI) ? AI->GetPawn() : nullptr;
	const auto* Home = FLomAIHabitatData::Find(Pawn);
	if (!Home || !Pawn->HasAuthority() || !AI->GetPathFollowingComponent())
	{
		return EStateTreeRunStatus::Failed;
	}
	Data.Pawn = Pawn;
	Data.bHasDestination = false;
	Data.bIntermediate = false;
	Data.RequestId = FAIRequestID::InvalidRequest;
	Data.Failures = 0;
	Data.Elapsed = 0.f;
	Data.RetryIn = 0.f;
	Data.StationaryTime = 0.f;
	if (ACharacter* Character = Cast<ACharacter>(Pawn); Character && Home->WalkSpeed > 0.f)
	{
		Character->GetCharacterMovement()->MaxWalkSpeed = Home->WalkSpeed;
	}
	if (Home->bTrace)
	{
		UE_LOG(LogTemp, Display, TEXT("[HabitatAI] %s | Enter ReturnHome, zone %s"), *Pawn->GetName(), *GetNameSafe(Home->Zone.Get()));
	}
	return Tick(Context, 0.f);
}

EStateTreeRunStatus FLomStateTreeTask_ReturnToHabitat::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	AAIController* AI = Data.AIController;
	APawn* Pawn = Data.Pawn.Get();
	if (!Pawn || !IsValid(AI) || AI->GetPawn() != Pawn)
	{
		return EStateTreeRunStatus::Failed;
	}
	const auto* Home = FLomAIHabitatData::Find(Pawn);
	UPathFollowingComponent* Path = AI->GetPathFollowingComponent();
	if (!Home || !Path)
	{
		return EStateTreeRunStatus::Failed;
	}
	const FVector Here = Pawn->GetActorLocation();
	if (Home->Contains(Here))
	{
		LomHabitat::CancelOwnMove(Data);
		if (Home->bTrace)
		{
			UE_LOG(LogTemp, Display, TEXT("[HabitatAI] %s | ReturnHome completed"), *Pawn->GetName());
		}
		return EStateTreeRunStatus::Succeeded;
	}
	Data.Elapsed += DeltaTime;
	if (Data.Exhausted()) return LomHabitat::Retry(Data, *Home, TEXT("Return timed out"));
	if (Data.RequestId.IsValid())
	{
		if (Path->GetCurrentRequestId() != Data.RequestId || Path->GetStatus() == EPathFollowingStatus::Idle)
		{
			const FVector Delta = Pawn->GetNavAgentLocation() - Data.Waypoint;
			if (Data.bIntermediate && Delta.Size2D() <= 20. && FMath::Abs(Delta.Z) <= 60.)
			{
				Data.RequestId = FAIRequestID::InvalidRequest;
				Data.Failures = 0;
				const float Min = FMath::Max(0.f, Data.PauseMin);
				Data.RetryIn = FMath::FRandRange(Min, FMath::Max(Min, Data.PauseMax));
				return EStateTreeRunStatus::Running;
			}
			return LomHabitat::Retry(Data, *Home, TEXT("Movement ended outside habitat"));
		}
		Data.StationaryTime += DeltaTime;
		if (FVector::DistSquared(Here, Data.LastLocation) >= FMath::Square(double(Data.ProgressDistance)))
		{
			Data.LastLocation = Here;
			Data.StationaryTime = 0.f;
		}
		if (Data.StationaryTime >= Data.StuckSeconds)
		{
			return LomHabitat::Retry(Data, *Home, TEXT("No progress"));
		}
		return EStateTreeRunStatus::Running;
	}
	Data.RetryIn -= DeltaTime;
	if (Data.RetryIn > 0.f || Path->GetStatus() != EPathFollowingStatus::Idle)
	{
		return EStateTreeRunStatus::Running;
	}
	const FVector Feet = Pawn->GetNavAgentLocation();
	if (!Data.bHasDestination || !Home->Contains(Data.Destination + (Here - Feet)))
	{
		if (!Home->FindGoal(*AI, false, Data.Destination, Data.Failures == 0))
		{
			return LomHabitat::Retry(Data, *Home, TEXT("No goal on NavMesh"));
		}
		Data.bHasDestination = true;
	}
	FVector Goal = Data.Destination;
	Data.bIntermediate = false;
	if (Data.StepDistance > 0.f)
	{
		const UNavigationPath* Route = UNavigationSystemV1::FindPathToLocationSynchronously(AI, Feet, Goal, AI);
		if (!Route || !Route->IsValid() || Route->IsPartial() || Route->PathPoints.Num() < 2)
		{
			return LomHabitat::Retry(Data, *Home, TEXT("Unreachable destination"));
		}
		const float Variation = FMath::Clamp(Data.StepVariation, 0.f, Data.StepDistance * 0.5f);
		const float Step = Data.StepDistance + (Variation > 0.f ? FMath::FRandRange(-Variation, Variation) : 0.f);
		Goal = FInstanceDataType::PointAlongRoute(Route->PathPoints, FMath::Max(50.f, Step));
		Data.bIntermediate = FVector::Dist(Goal, Data.Destination) > 20.;
		if (!Data.bIntermediate) Goal = Data.Destination;
	}
	Data.Waypoint = Goal;
	FAIMoveRequest Request(Goal);
	Request.SetUsePathfinding(true);
	Request.SetAllowPartialPath(false);
	Request.SetProjectGoalLocation(false);
	Request.SetAcceptanceRadius(5.f);
	Request.SetReachTestIncludesAgentRadius(false);
	const FPathFollowingRequestResult Result = AI->MoveTo(Request);
	if (Result.Code != EPathFollowingRequestResult::RequestSuccessful)
	{
		return LomHabitat::Retry(Data, *Home, TEXT("No full route"));
	}
	Data.RequestId = Result.MoveId;
	Data.LastLocation = Here;
	Data.StationaryTime = 0.f;
	if (Home->bTrace)
	{
		UE_LOG(LogTemp, Display, TEXT("[HabitatAI] %s | Route accepted to %s"), *Pawn->GetName(), *Goal.ToCompactString());
	}
	return EStateTreeRunStatus::Running;
}

void FLomStateTreeTask_ReturnToHabitat::ExitState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	LomHabitat::CancelOwnMove(Context.GetInstanceData(*this));
}
