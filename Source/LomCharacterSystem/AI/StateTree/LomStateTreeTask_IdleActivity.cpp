#include "AI/StateTree/LomStateTreeTask_IdleActivity.h"

#include "AI/LomAIHabitat.h"
#include "AIController.h"
#include "AI/LomIdleProfile.h"
#include "SmartObjectRuntime.h"
#include "GameplayInteractionSmartObjectBehaviorDefinition.h"
#include "SmartObjectComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "SmartObjectRequestTypes.h"
#include "StateTreeExecutionContext.h"

namespace LomIdle
{
	using FData = FLomIdleActivityInstanceData;

	static void Release(FData& Data, USmartObjectSubsystem* Objects)
	{
		const FSmartObjectClaimHandle Claim = Data.Claim;
		Data.Claim = FSmartObjectClaimHandle();
		if (Objects && Claim.IsValid() && Objects->IsClaimedSmartObjectValid(Claim))
		{
			Objects->MarkSlotAsFree(Claim);
		}
	}

	static void CancelMove(FData& Data)
	{
		if (Data.MoveID.IsValid() && IsValid(Data.AIController))
		{
			UPathFollowingComponent* Path = Data.AIController->GetPathFollowingComponent();
			if (Path && Path->GetCurrentRequestId() == Data.MoveID)
			{
				Path->AbortMove(*Data.AIController, FPathFollowingResultFlags::OwnerFinished, Data.MoveID);
			}
		}
		Data.MoveID = FAIRequestID::InvalidRequest;
	}

	static EStateTreeRunStatus Finish(FData& Data, UWorld* World, EStateTreeRunStatus Result)
	{
#if WITH_GAMEPLAY_DEBUGGER
		if (Data.Activities.IsValid() && Data.Claim.IsValid() && Data.Activities->DebugSlot == Data.Claim.SlotHandle)
		{
			Data.Activities->DebugSlot = FSmartObjectSlotHandle();
			Data.Activities->bDebugApproaching = false;
			Data.Activities->DebugRemaining = -1.f;
		}
#endif
		CancelMove(Data);
		if (Data.bInteracting)
		{
			Data.bInteracting = false;
			Data.Interaction.Deactivate();
			Data.Interaction = FGameplayInteractionContext();
			Data.ObjectActor.Reset();
		}
		Release(Data, World ? World->GetSubsystem<USmartObjectSubsystem>() : nullptr);
		const uint32 Token = Data.Token;
		Data.Token = 0;
		if (ULomIdleActivityComponent* Component = Data.Activities.Get())
		{
			if (Data.bHasTarget) Component->InteractionTarget.Reset();
			Data.bHasTarget = false;
			if (Token != 0)
			{
				Component->StopActivity(Token);
			}
			else if (Data.bApproaching && World)
			{
				Component->NextInteractionTime = World->GetTimeSeconds() + 2.;
			}
		}
		Data.bApproaching = false;
		return Result;
	}

	static void StartAction(FData& Data)
	{
		const FLomIdleOption& Option = Data.Profile->Options[Data.Choice];
		const float Min = FMath::Max(0.1f, Option.MinSeconds);
		Data.Remaining = Option.Completion == ELomActivityEnd::Duration
			? FMath::FRandRange(Min, FMath::Max(Min, Option.MaxSeconds)) : FMath::Max(0.1f, Option.Timeout);
		Data.bApproaching = false;
		Data.Token = Data.Activities->BeginActivity(Option, Data.Pawn->GetWorld()->GetTimeSeconds());
#if WITH_GAMEPLAY_DEBUGGER
		Data.Activities->DebugRemaining = Data.Remaining;
#endif
		const auto* Home = Data.Pawn->FindComponentByClass<ULomAIHabitatComponent>();
		if (Home && Home->bTrace)
		{
			UE_LOG(LogTemp, Display, TEXT("[IdleAI] %s | %s %.2fs"), *Data.Pawn->GetName(), *Option.Activity.ToString(), Data.Remaining);
		}
	}

	static bool TryApproach(FData& Data, USmartObjectSubsystem& Objects, const TArray<FSmartObjectRequestResult>& Results,
		const ULomAIHabitatComponent* Home, int32& PathBudget)
	{
		AAIController& AI = *Data.AIController;
		APawn& Pawn = *Data.Pawn.Get();
		const FVector Feet = Pawn.GetNavAgentLocation();
		const FVector Offset = Pawn.GetActorLocation() - Feet;
		struct FCandidate
		{
			int32 Index;
			FTransform Target;
			FGameplayTag Category;
			float Priority;
			bool bRepeat;
		};
		TArray<FCandidate> Candidates;
		for (int32 Index = 0; Index < Results.Num(); ++Index)
		{
			const auto& Result = Results[Index];
			if (!Objects.GetBehaviorDefinition<UGameplayInteractionSmartObjectBehaviorDefinition>(Result))
			{
				continue;
			}
			const TOptional<FTransform> Slot = Objects.GetSlotTransform(Result);
			if (!Slot.IsSet())
			{
				continue;
			}
			const FVector Goal = Slot->GetLocation();
			FGameplayTagContainer Tags;
			if ((Home && !Home->Contains(Goal + Offset)) ||
				!Objects.ReadSlotData(Result.SlotHandle, [&Tags](FConstSmartObjectSlotView View) { View.GetActivityTags(Tags); }))
			{
				continue;
			}
			FGameplayTag Category;
			const float Weight = Data.Profile->ScoreSlot(Tags, FVector::Distance(Feet, Goal), Category);
			if (Weight > 0.f)
			{
				// Weighted sampling without replacement, before spending any path queries.
				const float Priority = -FMath::Loge(FMath::Max(UE_SMALL_NUMBER, FMath::FRand())) / Weight;
				const bool bRepeat = Data.Profile->bAvoidImmediateRepeat && Category.IsValid() && Category == Data.Activities->LastChoice;
				Candidates.Add(FCandidate{Index, Slot.GetValue(), Category, Priority, bRepeat});
			}
		}
		Candidates.Sort([](const FCandidate& A, const FCandidate& B)
		{
			return A.bRepeat != B.bRepeat ? !A.bRepeat : A.Priority < B.Priority;
		});
		for (const FCandidate& Candidate : Candidates)
		{
			if (PathBudget <= 0)
			{
				break;
			}
			const auto& Result = Results[Candidate.Index];
			const FVector Goal = Candidate.Target.GetLocation();
			--PathBudget;
			UNavigationPath* Route = UNavigationSystemV1::FindPathToLocationSynchronously(&AI, Feet, Goal, &AI);
			if (!Route || !Route->IsValid() || Route->IsPartial() ||
				(Home && Route->PathPoints.ContainsByPredicate([Home, Offset](const FVector& P) { return !Home->Contains(P + Offset); })))
			{
				continue;
			}
			Data.Claim = Objects.MarkSlotAsClaimed(Result.SlotHandle, ESmartObjectClaimPriority::Normal, FConstStructView());
			if (!Data.Claim.IsValid())
			{
				continue;
			}
			FAIMoveRequest Request(Goal);
			Request.SetAllowPartialPath(false);
			Request.SetAcceptanceRadius(Data.Profile->AcceptanceRadius);
			Request.SetReachTestIncludesAgentRadius(false);
			const FPathFollowingRequestResult Move = AI.MoveTo(Request);
			if (Move.Code == EPathFollowingRequestResult::Failed)
			{
				Release(Data, &Objects);
				continue;
			}
			Data.Target = Candidate.Target;
			Data.PendingCategory = Candidate.Category;
			Data.MoveID = Move.Code == EPathFollowingRequestResult::RequestSuccessful ? Move.MoveId : FAIRequestID::InvalidRequest;
			Data.Remaining = Data.Profile->ApproachTimeout;
			Data.bApproaching = true;
#if WITH_GAMEPLAY_DEBUGGER
			Data.Activities->DebugSlot = Data.Claim.SlotHandle;
			Data.Activities->bDebugApproaching = true;
			Data.Activities->DebugRemaining = Data.Remaining;
#endif
			return true;
		}
		return false;
	}
}

EStateTreeRunStatus FLomStateTreeTask_IdleActivity::EnterState(
	FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	auto& Data = Context.GetInstanceData(*this);
	AAIController* AI = Data.AIController;
	APawn* Pawn = IsValid(AI) ? AI->GetPawn() : nullptr;
	if (!Pawn || !Pawn->HasAuthority() || !IsValid(Data.Profile))
	{
		return EStateTreeRunStatus::Failed;
	}
	const auto* Home = Pawn->FindComponentByClass<ULomAIHabitatComponent>();
	if (Home && !Home->Contains(Pawn->GetActorLocation()))
	{
		return EStateTreeRunStatus::Failed;
	}
	auto* Activities = Pawn->FindComponentByClass<ULomIdleActivityComponent>();
	if (!Activities)
	{
		Activities = NewObject<ULomIdleActivityComponent>(Pawn);
		Activities->RegisterComponent();
	}
	Data.Activities = Activities;
	Data.Pawn = Pawn;
	Data.bApproaching = false;
	Data.Token = 0;
	Data.MoveID = FAIRequestID::InvalidRequest;
	const double Now = Pawn->GetWorld()->GetTimeSeconds();
	TArray<int32> Available;
	const float Total = Data.Profile->CollectLocalOptions(*Activities, Now, Available);
	auto* Objects = Pawn->GetWorld()->GetSubsystem<USmartObjectSubsystem>();
	if (Objects && Data.Profile->SmartObjectWeight > 0.f && Now >= Activities->NextInteractionTime &&
		FMath::FRand() * (Total + Data.Profile->SmartObjectWeight) < Data.Profile->SmartObjectWeight)
	{
		FSmartObjectRequest Request;
		Request.QueryBox = FBox::BuildAABB(Pawn->GetActorLocation(), FVector(Data.Profile->SearchRadius));
		Request.Filter.UserTags = Data.Profile->UserTags;
		Request.Filter.BehaviorDefinitionClasses.Add(UGameplayInteractionSmartObjectBehaviorDefinition::StaticClass());
		TArray<FSmartObjectRequestResult> Results;
		Objects->FindSmartObjects(Request, Results, Pawn);
		int32 PathBudget = 3;
		if (LomIdle::TryApproach(Data, *Objects, Results, Home, PathBudget))
		{
			return EStateTreeRunStatus::Running;
		}
		Activities->NextInteractionTime = Now + 2.;
	}
	if (!Available.IsEmpty())
	{
		float Roll = FMath::FRand() * Total;
		int32 Pick = 0;
		while (Pick + 1 < Available.Num() && Roll >= Data.Profile->Options[Available[Pick]].Weight)
		{
			Roll -= Data.Profile->Options[Available[Pick++]].Weight;
		}
		Data.Choice = Available[Pick];
		LomIdle::StartAction(Data);
		return EStateTreeRunStatus::Running;
	}
	return EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FLomStateTreeTask_IdleActivity::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	UWorld* World = Context.GetWorld();
	APawn* Pawn = Data.Pawn.Get();
	if (!World || !Pawn || !IsValid(Data.Profile) || !Data.Activities.IsValid() || !IsValid(Data.AIController) || Data.AIController->GetPawn() != Pawn)
	{
		return LomIdle::Finish(Data, World, EStateTreeRunStatus::Failed);
	}
	if (!Data.bInteracting)
	{
		Data.Remaining -= DeltaTime;
#if WITH_GAMEPLAY_DEBUGGER
		Data.Activities->DebugRemaining = Data.Remaining;
#endif
	}
	if (Data.Claim.IsValid())
	{
		auto* Objects = World->GetSubsystem<USmartObjectSubsystem>();
		if (!Objects || !Objects->IsClaimedSmartObjectValid(Data.Claim))
		{
			return LomIdle::Finish(Data, World, EStateTreeRunStatus::Failed);
		}
		const FVector Feet = Pawn->GetNavAgentLocation();
		const bool bAtSlot = FVector::DistSquared2D(Feet, Data.Target.GetLocation()) <= FMath::Square(double(Data.Profile->AcceptanceRadius + 5.f)) &&
			FMath::Abs(Feet.Z - Data.Target.GetLocation().Z) < 75.;
		if (Data.bApproaching)
		{
			if (bAtSlot)
			{
				LomIdle::CancelMove(Data);
				const auto* Component = Objects->GetSmartObjectComponent(Data.Claim);
				AActor* Owner = IsValid(Component) ? Component->GetOwner() : nullptr;
				const auto* Behavior = Objects->MarkSlotAsOccupied<UGameplayInteractionSmartObjectBehaviorDefinition>(Data.Claim);
				if (!Behavior || !IsValid(Owner))
				{
					return LomIdle::Finish(Data, World, EStateTreeRunStatus::Failed);
				}
				Data.Activities->InteractionTarget = Data.Target;
				Data.bHasTarget = true;
				Data.Interaction.SetContextActor(Pawn);
#if WITH_GAMEPLAY_DEBUGGER
				Data.Activities->bDebugApproaching = false;
				Data.Activities->DebugRemaining = -1.f;
#endif
				Data.Interaction.SetSmartObjectActor(Owner);
				Data.Interaction.SetClaimedHandle(Data.Claim);
				if (!Data.Interaction.Activate(*Behavior))
				{
					Data.Interaction = FGameplayInteractionContext();
					return LomIdle::Finish(Data, World, EStateTreeRunStatus::Failed);
				}
				Data.ObjectActor = Owner;
				Data.bApproaching = false;
				Data.bInteracting = true;
				Data.Activities->LastChoice = Data.PendingCategory;
				Data.Activities->NextInteractionTime = World->GetTimeSeconds() + Data.Profile->SmartObjectCooldown;
			}
			else
			{
				const UPathFollowingComponent* Path = Data.AIController->GetPathFollowingComponent();
				if (Data.Remaining <= 0.f || !Path || !Data.MoveID.IsValid() || Path->GetCurrentRequestId() != Data.MoveID ||
					Path->GetStatus() == EPathFollowingStatus::Idle)
				{
					return LomIdle::Finish(Data, World, EStateTreeRunStatus::Failed);
				}
			}
			return EStateTreeRunStatus::Running;
		}
		if (!Data.bInteracting || !Data.ObjectActor.IsValid())
		{
			return LomIdle::Finish(Data, World, EStateTreeRunStatus::Failed);
		}
		if (Data.Interaction.Tick(DeltaTime))
		{
			return EStateTreeRunStatus::Running;
		}
		return LomIdle::Finish(Data, World, Data.Interaction.GetLastRunStatus() == EStateTreeRunStatus::Succeeded
			? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed);
	}
	const auto Result = Data.Activities->Poll(Data.Token, Data.Remaining);
	if (Result == ELomActivityResult::Running) return EStateTreeRunStatus::Running;
	return LomIdle::Finish(Data, World, Result == ELomActivityResult::Succeeded
		? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed);
}

void FLomStateTreeTask_IdleActivity::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	LomIdle::Finish(Context.GetInstanceData(*this), Context.GetWorld(), EStateTreeRunStatus::Stopped);
}
