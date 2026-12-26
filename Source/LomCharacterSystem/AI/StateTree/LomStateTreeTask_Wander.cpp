#include "AI/StateTree/LomStateTreeTask_Wander.h"
#include "StateTreeExecutionContext.h"
#include "AIController.h"
#include "AI/LomAIHabitat.h"
#include "Navigation/PathFollowingComponent.h"

EStateTreeRunStatus FLomAnimalMoveRequest::Start(AAIController& AI, FVector Goal, float Acceptance, float Timeout,
	bool bStrafe, bool bPartial, bool bProjectGoal)
{
	Cancel(&AI);
	auto* Path = AI.GetPathFollowingComponent();
	if (!Path || Path->GetStatus() != EPathFollowingStatus::Idle) return EStateTreeRunStatus::Failed;
	FAIMoveRequest Request(Goal);
	Request.SetAcceptanceRadius(Acceptance);
	Request.SetReachTestIncludesAgentRadius(false);
	Request.SetAllowPartialPath(bPartial);
	Request.SetProjectGoalLocation(bProjectGoal);
	Request.SetCanStrafe(bStrafe);
	const auto Result = AI.MoveTo(Request);
	if (Result.Code == EPathFollowingRequestResult::AlreadyAtGoal) return EStateTreeRunStatus::Succeeded;
	if (Result.Code != EPathFollowingRequestResult::RequestSuccessful) return EStateTreeRunStatus::Failed;
	Track(*Path, Result.MoveId, Timeout);
	return EStateTreeRunStatus::Running;
}

void FLomAnimalMoveRequest::Track(UPathFollowingComponent& Path, FAIRequestID MoveId, float Timeout)
{
	Id = MoveId;
	Remaining = Timeout;
	Completion = MakeShared<TOptional<bool>>();
	FinishedHandle = Path.OnRequestFinished.AddLambda(
		[Expected = Id, Outcome = Completion](FAIRequestID RequestId, const FPathFollowingResult& OutcomeResult)
		{
			if (RequestId == Expected) *Outcome = OutcomeResult.IsSuccess();
		});
}

EStateTreeRunStatus FLomAnimalMoveRequest::Update(AAIController* AI, float DeltaTime)
{
	const auto* Path = IsValid(AI) ? AI->GetPathFollowingComponent() : nullptr;
	if (!Path || !Completion) return EStateTreeRunStatus::Failed;
	if (Completion->IsSet())
		return Completion->GetValue() ? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed;
	Remaining -= DeltaTime;
	if (Path->GetCurrentRequestId() != Id || Path->GetStatus() == EPathFollowingStatus::Idle)
		return EStateTreeRunStatus::Failed;
	return Remaining <= 0.f ? EStateTreeRunStatus::Failed : EStateTreeRunStatus::Running;
}

void FLomAnimalMoveRequest::Cancel(AAIController* AI)
{
	auto* Path = IsValid(AI) ? AI->GetPathFollowingComponent() : nullptr;
	if (Path && FinishedHandle.IsValid()) Path->OnRequestFinished.Remove(FinishedHandle);
	FinishedHandle.Reset();
	Completion.Reset();
	if (Id.IsValid() && Path && Path->GetCurrentRequestId() == Id)
		Path->AbortMove(*AI, FPathFollowingResultFlags::OwnerFinished, Id);
	Id = FAIRequestID::InvalidRequest;
}

EStateTreeRunStatus FLomStateTreeTask_Wander::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	auto* AI = Data.AIController.Get();
	FVector Goal;
	if (!IsValid(AI) || !AI->HasAuthority() || !AI->GetPawn() ||
		!ULomAIHabitatLibrary::FindHabitatWanderPoint(AI, Goal)) return EStateTreeRunStatus::Failed;
	return Data.Move.Start(*AI, Goal, Data.AcceptanceRadius, Data.Timeout, false);
}

EStateTreeRunStatus FLomStateTreeTask_Wander::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	return Data.Move.Update(Data.AIController, DeltaTime);
}

void FLomStateTreeTask_Wander::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	Data.Move.Cancel(Data.AIController);
}
