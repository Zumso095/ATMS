#include "AI/StateTree/LomStateTreeTask_DogPatrol.h"
#include "AI/LomDogCharacter.h"
#include "StateTreeExecutionContext.h"
#include "AI/LomIdleActivity.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NavigationSystem.h"

namespace
{
	const FLomDogContact* ObservationContact(const ALomDogAIController& AI, double Now)
	{
		const FLomDogContact* Best = nullptr;
		for (const auto& Pair : AI.Contacts)
		{
			const auto& M = Pair.Value;
			if (!Pair.Key.IsValid() || !M.bVisible || M.IgnoreUntil > Now) continue;
			if (!Best || (M.bConfirmed && !Best->bConfirmed) ||
				(M.bConfirmed == Best->bConfirmed && M.VisibleSince < Best->VisibleSince)) Best = &M;
		}
		return Best;
	}
}

bool FLomDogBranchData::MoveNear(FVector Point, float Radius, bool bPartial)
{
	Destination = Point;
	MoveResult = Move.Start(*AIController, Point, Radius, 20.f, false, bPartial, true);
	return MoveResult == EStateTreeRunStatus::Running;
}

void FLomDogBranchData::RandomStep(FVector Center, float Radius)
{
	auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(AIController->GetWorld());
	FNavLocation Point;
	if (Nav && Nav->GetRandomReachablePointInRadius(Center, Radius, Point)) MoveNear(Point.Location, 45.f);
}

FLomDogBranch::FLomDogBranch(ELomDogMode InMode) : Mode(InMode)
{
	bShouldCallTick = Mode != ELomDogMode::Calm;
#if WITH_EDITORONLY_DATA
	bConsideredForCompletion = false;
#endif
}

EStateTreeRunStatus FLomDogBranch::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	auto* AI = Cast<ALomDogAIController>(Data.AIController);
	if (!IsValid(AI) || !IsValid(AI->Dog) || !AI->HasAuthority()) return EStateTreeRunStatus::Failed;
	if (AI->IsAIBlocked()) return EStateTreeRunStatus::Running;
	Data.UntilUpdate = 0.f;
	Data.NextMove = 0.;
	Data.Progress = {};
	Data.bOnSpline = false;
	Data.RouteIndex = 0;
	Data.MoveResult = EStateTreeRunStatus::Failed;
	AI->Mode = Mode;
	if (Mode == ELomDogMode::Calm) AI->QuietAt = 0.;
	auto& Dog = *AI->Dog;
	const bool bFast = Mode == ELomDogMode::Pursue || Mode == ELomDogMode::Intercept || Mode == ELomDogMode::Retreat;
	Dog.GetCharacterMovement()->MaxWalkSpeed = Mode == ELomDogMode::Calm ? Dog.CalmSpeed :
		Mode == ELomDogMode::Pounce ? Dog.ChaseSpeed * 1.7f : bFast ? Dog.ChaseSpeed : Dog.GuardSpeed;
	AI->RefreshSenses(Dog.Activities->CurrentActivity);
	Data.bTurningToContact = Mode == ELomDogMode::Observe || AI->Committed();
	if (Data.bTurningToContact)
	{
		auto* Movement = Dog.GetCharacterMovement();
		Data.bOrientToMovement = Movement->bOrientRotationToMovement;
		Data.bUseControllerRotation = Movement->bUseControllerDesiredRotation;
		Movement->bOrientRotationToMovement = false;
		Movement->bUseControllerDesiredRotation = true;
		if (const auto* Contact = AI->Contacts.Find(AI->Target))
			AI->SetFocalPoint(Contact->LastPoint);
	}
	Start(*AI, Data, AI->GetWorld()->GetTimeSeconds());
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FLomDogBranch::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	if (Data.MoveResult == EStateTreeRunStatus::Running)
	{
		Data.MoveResult = Data.Move.Update(Data.AIController, DeltaTime);
		if (Data.MoveResult != EStateTreeRunStatus::Running) Data.Move.Cancel(Data.AIController);
	}
	Data.UntilUpdate -= DeltaTime;
	if (Data.UntilUpdate > 0.f) return EStateTreeRunStatus::Running;
	Data.UntilUpdate = 0.15f;
	auto* AI = Cast<ALomDogAIController>(Data.AIController);
	if (!IsValid(AI) || !IsValid(AI->Dog)) return EStateTreeRunStatus::Failed;
	if (!AI->IsAIBlocked() && AI->Mode == Mode)
	{
		const double Now = AI->GetWorld()->GetTimeSeconds();
		AI->UpdateContacts(Now);
		Update(*AI, Data, Now);
	}
	return EStateTreeRunStatus::Running;
}

void FLomDogBranch::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	Data.Move.Cancel(Data.AIController);
	if (auto* AI = Cast<ALomDogAIController>(Data.AIController))
	{
		if (Mode == ELomDogMode::Maul) AI->CancelBite();
		if (Data.bTurningToContact)
		{
			AI->ClearFocus(EAIFocusPriority::Gameplay);
			if (IsValid(AI->Dog))
			{
				auto* Movement = AI->Dog->GetCharacterMovement();
				Movement->bUseControllerDesiredRotation = Data.bUseControllerRotation;
				Movement->bOrientRotationToMovement = Data.bOrientToMovement;
			}
			Data.bTurningToContact = false;
		}
	}
}

void FLomStateTreeTask_DogObserve::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	AI.StopMovement();
	// Sight may already have been lost between the event and selection of this state.
	Data.Destination = AI.Dog->GetNavAgentLocation();
	double MostRecent = Now - 0.5;
	for (const auto& Pair : AI.Contacts)
	{
		if (Pair.Value.LastSeen >= MostRecent)
		{
			MostRecent = Pair.Value.LastSeen;
			Data.Destination = Pair.Value.LastPoint;
		}
	}
	if (const auto* Contact = ObservationContact(AI, Now)) Data.Destination = Contact->LastPoint;
	AI.SetFocalPoint(Data.Destination);
}

void FLomStateTreeTask_DogObserve::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	if (const auto* Contact = ObservationContact(AI, Now))
	{
		Data.Destination = Contact->LastPoint;
		AI.SetFocalPoint(Data.Destination);
		if (Contact->bConfirmed) RefreshAssignment(AI, Now);
	}
	else AI.RecordSearch(Data.Destination, true);
}

void FLomStateTreeTask_DogPatrol::Start(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	// In particular an unblock can return to Patrol with an existing sight contact.
	if (ObservationContact(AI, Now))
	{
		AI.Signal(TEXT("Jelly.AI.Dog.PlayerSighted"));
		return;
	}
	Data.NextMove = Now + 0.5;
	const auto* Zone = AI.Territory.Get();
	Data.bOnSpline = false;
	if (Zone && IsValid(Zone->PatrolSpline))
	{
		const FVector Feet = AI.Dog->GetNavAgentLocation();
		// Enter at the nearest point, then advance along the curve. Bound retries at blocked sections.
		for (int32 Try = 0; Try < 5; ++Try)
		{
			FVector Goal;
			if (!Zone->NextPatrolPoint(Feet, Data.Progress, Goal)) break;
			if (FVector::Dist2D(Feet, Goal) < 40.) continue;
			if (Data.MoveNear(Goal, 28.f))
			{
				Data.bOnSpline = true;
				Data.NextMove = Now + .1;
				return;
			}
		}
	}
	const bool bUseZone = Zone && !Zone->PatrolRoute.IsEmpty();
	const int32 Count = bUseZone ? Zone->PatrolRoute.Num() : AI.Dog->PatrolRoute.Num();
	// A blocked waypoint should not send the whole patrol off its route.
	for (int32 Attempt = 0; Attempt < Count; ++Attempt)
	{
		const int32 Index = Data.RouteIndex % Count;
		Data.RouteIndex = (Index + 1) % Count;
		if (!bUseZone && !IsValid(AI.Dog->PatrolRoute[Index])) continue;
		const FVector Point = bUseZone ? Zone->ToWorldPoint(Zone->PatrolRoute[Index]) :
			AI.Dog->PatrolRoute[Index]->GetActorLocation();
		if (Data.MoveNear(Point, 60.f)) return;
		if (Count == 1 && FVector::Dist2D(AI.Dog->GetActorLocation(), Point) <= 60.) return;
	}
	Data.RandomStep(AI.PatrolCenter(), AI.PatrolRadius());
}

bool FLomStateTreeTask_DogPatrol::PostQuiet(double Now, bool bAlone, float Seconds, double& Deadline)
{
	if (!bAlone) Deadline = Now + Seconds;
	return bAlone && Now >= Deadline;
}

void FLomStateTreeTask_DogPatrol::Update(ALomDogAIController& AI, FLomDogBranchData& Data, double Now) const
{
	if (!RefreshAssignment(AI, Now)) return;
	if (PostQuiet(Now, AI.AtPostAlone(), AI.QuietSeconds, AI.QuietAt))
	{
		AI.ResumeAt = Now + AI.ReturnDelay;
		AI.Signal(TEXT("Jelly.AI.Dog.PostQuiet"));
		return;
	}
	const bool bAdvance = Data.bOnSpline && FVector::Dist2D(AI.Dog->GetNavAgentLocation(), Data.Destination) < 45.;
	if (Now >= Data.NextMove && (bAdvance || Data.MoveResult != EStateTreeRunStatus::Running))
		Start(AI, Data, Now);
}
