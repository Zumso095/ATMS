#include "AI/StateTree/LomStateTreeTask_Escape.h"

#include "AIController.h"
#include "GameFramework/Pawn.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "StateTreeExecutionContext.h"

void ULomEscapeLibrary::SetEscapeThreat(AAIController* Controller, FVector ThreatLocation)
{
	APawn* Pawn = IsValid(Controller) ? Controller->GetPawn() : nullptr;
	if (!IsValid(Pawn) || !Pawn->HasAuthority() || ThreatLocation.ContainsNaN()) return;
	auto* Source = Pawn->FindComponentByClass<ULomEscapeSourceComponent>();
	if (!Source)
	{
		Source = NewObject<ULomEscapeSourceComponent>(Pawn);
		Source->RegisterComponent();
	}
	Source->Threat = ThreatLocation;
}

double FLomEscapeInstanceData::ScoreRoute(TConstArrayView<FVector> Points, const FVector& Threat, const FVector& Blocked)
{
	if (Points.Num() < 2) return -DBL_MAX;
	const double Start = FVector::Dist2D(Points[0], Threat);
	const double Gain = FVector::Dist2D(Points.Last(), Threat) - Start;
	if (Gain <= 0. || FVector::Dist2D(Points.Last(), Points[0]) < 40.) return -DBL_MAX;
	double Length = 0.;
	double Closest = Start;
	for (int32 Index = 1; Index < Points.Num(); ++Index)
	{
		const FVector A(Points[Index - 1].X, Points[Index - 1].Y, 0.);
		const FVector B(Points[Index].X, Points[Index].Y, 0.);
		Length += FVector::Dist(A, B);
		Closest = FMath::Min(Closest, FMath::PointDistToSegment(FVector(Threat.X, Threat.Y, 0.), A, B));
	}
	if (Closest < FMath::Min(75., Start * 0.75)) return -DBL_MAX;
	const FVector First = (Points[1] - Points[0]).GetSafeNormal2D();
	if (FVector::DotProduct(First, Blocked) > 0.92) return -DBL_MAX;
	return Gain - (Start - Closest) * 3. - Length * 0.15;
}

namespace LomEscape
{
	static void Cancel(FLomEscapeInstanceData& Data)
	{
		if (Data.RequestId.IsValid() && IsValid(Data.AIController))
		{
			auto* Path = Data.AIController->GetPathFollowingComponent();
			if (Path && Path->GetCurrentRequestId() == Data.RequestId)
			{
				Path->AbortMove(*Data.AIController, FPathFollowingResultFlags::OwnerFinished, Data.RequestId);
			}
		}
		Data.RequestId = FAIRequestID::InvalidRequest;
	}

	static void Retry(FLomEscapeInstanceData& Data)
	{
		Cancel(Data);
		Data.Failures = Data.Failures >= 19 ? 6 : Data.Failures + 1;
		Data.RetryIn = FMath::Min(0.7f, Data.Failures * 0.12f) + FMath::FRandRange(0.f, 0.1f);
	}

	static bool ChooseRoute(FLomEscapeInstanceData& Data, const FVector& Threat)
	{
		AAIController* AI = Data.AIController;
		APawn* Pawn = Data.Pawn.Get();
		auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(AI->GetWorld());
		if (!Nav) return false;
		const FVector Start = Pawn->GetNavAgentLocation();
		FVector Away = (Start - Threat).GetSafeNormal2D();
		if (Away.IsNearlyZero()) Away = Pawn->GetActorForwardVector().GetSafeNormal2D();
		const auto& Agent = Pawn->GetNavAgentPropertiesRef();
		const float Side = FMath::RandBool() ? 1.f : -1.f;
		const float Distance = FMath::Max(100.f, Data.LegDistance);
		constexpr float Angles[] = {0.f, 45.f, -45.f, 85.f, -85.f, 125.f, -125.f};
		double Best = -DBL_MAX;
		int32 Budget = 3;
		// Alternate short and long probes and change the first angle after blocked attempts.
		for (int32 I = 0; I < UE_ARRAY_COUNT(Angles) && Budget > 0; ++I)
		{
			const int32 Index = (I + 3 * Data.Failures) % UE_ARRAY_COUNT(Angles);
			const float Radius = Distance * (Data.Failures % 2 ? 0.45f : 1.f);
			const FVector Candidate = Start + Away.RotateAngleAxis(Angles[Index] * Side, FVector::UpVector) * Radius;
			FNavLocation End;
			if (!Nav->ProjectPointToNavigation(Candidate, End, FVector(90., 90., 150.), &Agent)
				|| FVector::Dist2D(End.Location, Threat) <= FVector::Dist2D(Start, Threat)) continue;
			--Budget;
			const UNavigationPath* Route = UNavigationSystemV1::FindPathToLocationSynchronously(AI, Start, End.Location, AI);
			if (!Route || !Route->IsValid() || Route->IsPartial()) continue;
			const auto& Points = Route->PathPoints;
			const double Score = FLomEscapeInstanceData::ScoreRoute(Points, Threat, Data.BlockedDirection);
			if (Score <= Best) continue;
			Best = Score;
			Data.Goal = End.Location;
			Data.InitialDirection = (Points[1] - Points[0]).GetSafeNormal2D();
			if (Best >= Radius * 0.8) break;
		}
		return Best > -DBL_MAX;
	}
}

FLomStateTreeTask_Escape::FLomStateTreeTask_Escape()
{
	bConsideredForCompletion = false;
}

EStateTreeRunStatus FLomStateTreeTask_Escape::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	Data.Pawn = IsValid(Data.AIController) ? Data.AIController->GetPawn() : nullptr;
	Data.RequestId = FAIRequestID::InvalidRequest;
	Data.BlockedDirection = FVector::ZeroVector;
	Data.RetryIn = 0.f;
	Data.Failures = 0;
	return Tick(Context, 0.f);
}

EStateTreeRunStatus FLomStateTreeTask_Escape::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	AAIController* AI = Data.AIController;
	APawn* Pawn = Data.Pawn.Get();
	if (!Pawn || !Pawn->HasAuthority() || !IsValid(AI) || AI->GetPawn() != Pawn || !AI->GetPathFollowingComponent())
	{
		return EStateTreeRunStatus::Failed;
	}
	FVector Threat = Data.ThreatLocation;
	if (!Data.bUseBoundLocation)
	{
		const auto* Source = Pawn->FindComponentByClass<ULomEscapeSourceComponent>();
		if (!Source || !Source->Threat.IsSet()) return EStateTreeRunStatus::Running;
		Threat = Source->Threat.GetValue();
	}
	UPathFollowingComponent* Path = AI->GetPathFollowingComponent();
	const FVector Here = Pawn->GetNavAgentLocation();
	Data.RetryIn -= DeltaTime;
	if (Data.RequestId.IsValid())
	{
		if (Path->GetCurrentRequestId() != Data.RequestId || Path->GetStatus() == EPathFollowingStatus::Idle)
		{
			Data.RequestId = FAIRequestID::InvalidRequest;
			if (FVector::Dist2D(Here, Data.Goal) > 45.)
			{
				Data.BlockedDirection = Data.InitialDirection;
				LomEscape::Retry(Data);
				return EStateTreeRunStatus::Running;
			}
			Data.RetryIn = 0.f;
		}
		else
		{
			Data.StationaryTime += DeltaTime;
			if (FVector::Dist2D(Here, Data.LastLocation) >= Data.ProgressDistance)
			{
				Data.LastLocation = Here;
				Data.StationaryTime = 0.f;
				Data.Failures = 0;
				Data.BlockedDirection = FVector::ZeroVector;
			}
			if (Data.StationaryTime >= Data.StuckSeconds)
			{
				Data.BlockedDirection = (Path->GetCurrentTargetLocation() - Here).GetSafeNormal2D();
				LomEscape::Retry(Data);
				return EStateTreeRunStatus::Running;
			}
			if (Data.RetryIn > 0.f || FVector::Dist2D(Data.Goal, Threat) > FVector::Dist2D(Here, Threat))
				return EStateTreeRunStatus::Running;
			LomEscape::Cancel(Data);
		}
	}
	if (Data.RetryIn > 0.f || Path->GetStatus() != EPathFollowingStatus::Idle) return EStateTreeRunStatus::Running;
	if (!LomEscape::ChooseRoute(Data, Threat))
	{
		Data.BlockedDirection = FVector::ZeroVector;
		LomEscape::Retry(Data);
		return EStateTreeRunStatus::Running;
	}
	FAIMoveRequest Move(Data.Goal);
	Move.SetUsePathfinding(true);
	Move.SetAllowPartialPath(false);
	Move.SetProjectGoalLocation(false);
	Move.SetAcceptanceRadius(15.f);
	Move.SetReachTestIncludesAgentRadius(false);
	const auto Result = AI->MoveTo(Move);
	if (Result.Code != EPathFollowingRequestResult::RequestSuccessful)
	{
		Data.BlockedDirection = Data.InitialDirection;
		LomEscape::Retry(Data);
		return EStateTreeRunStatus::Running;
	}
	Data.RequestId = Result.MoveId;
	Data.LastLocation = Here;
	Data.StationaryTime = 0.f;
	Data.RetryIn = Data.ReplanInterval;
	return EStateTreeRunStatus::Running;
}

void FLomStateTreeTask_Escape::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	LomEscape::Cancel(Data);
	if (!Data.bUseBoundLocation && Data.Pawn.IsValid())
	{
		if (auto* Source = Data.Pawn->FindComponentByClass<ULomEscapeSourceComponent>()) Source->Threat.Reset();
	}
	Data.Pawn.Reset();
}
