#include "AI/StateTree/LomStateTreeTask_HunterCombat.h"
#include "AI/LomHunterCombatComponent.h"
#include "AIController.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "Animation/AnimMontage.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameplayInteractionSmartObjectBehaviorDefinition.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "SmartObjectComponent.h"
#include "SmartObjectRequestTypes.h"
#include "SmartObjectRuntime.h"
#include "StateTreeExecutionContext.h"
#include "NativeGameplayTags.h"

namespace LomHunterTasks
{
	using FData = FLomHunterTaskData;
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Retry, "Jelly.AI.Hunter.Retry");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Return, "Jelly.AI.Hunter.Return");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Quiet, "Jelly.AI.Hunter.Quiet");

	// The original house slots play their own DailyLife montage. Observe that
	// action, including early cancellation, without starting a second montage.
	static void WorkSenses(FData& D)
	{
		const auto* Character = Cast<ACharacter>(D.AI->GetPawn());
		const UAnimMontage* Clip = Character ? Character->GetCurrentMontage() : nullptr;
		const FString Activity = GetNameSafe(Clip);
		int32 Profile = 0;
		if (Activity.Contains(TEXT("Sleep"))) Profile = 1;
		else if (Activity.Contains(TEXT("Chop"))) Profile = 2;
		else if (Activity.Contains(TEXT("Carry")) || Activity.Contains(TEXT("Repair")) ||
			Activity.Contains(TEXT("Wipe")) || Activity.Contains(TEXT("Wash"))) Profile = 3;
		else if (Activity.Contains(TEXT("WaterPlant")) || Activity.Contains(TEXT("Dig"))) Profile = 4;
		else if (Activity.Contains(TEXT("Sitting")) || Activity.Contains(TEXT("Drink")) ||
			Activity.Contains(TEXT("Smoke")) || Activity.Contains(TEXT("Talk"))) Profile = 5;
		if (D.Index == Profile) return;
		D.Index = Profile;
		switch (Profile)
		{
		case 1: D.Combat->SetSenses(0, .4f); break;
		case 2: D.Combat->SetSenses(.45f, .45f); break;
		case 3: D.Combat->SetSenses(.65f, 1); break;
		case 4: D.Combat->SetSenses(.5f, .75f); break;
		case 5: D.Combat->SetSenses(1, 1.1f); break;
		default: D.Combat->SetSenses(.8f, .65f); break;
		}
	}

	static void Stop(FData& D)
	{
		if (D.Move.IsValid() && D.AI.IsValid())
			if (auto* Path = D.AI->GetPathFollowingComponent(); Path && Path->GetCurrentRequestId() == D.Move)
				Path->AbortMove(*D.AI, FPathFollowingResultFlags::OwnerFinished, D.Move);
		D.Move = FAIRequestID::InvalidRequest;
	}

	static bool MoveTo(FData& D, const FVector& Goal, float Radius)
	{
		Stop(D);
		FAIMoveRequest Request(Goal);
		Request.SetAllowPartialPath(false);
		Request.SetAcceptanceRadius(Radius);
		Request.SetReachTestIncludesAgentRadius(false);
		const auto Result = D.AI->MoveTo(Request);
		D.Goal = Goal;
		if (Result.Code == EPathFollowingRequestResult::RequestSuccessful) D.Move = Result.MoveId;
		return Result.Code != EPathFollowingRequestResult::Failed;
	}

	static bool IsFreeTrapSpot(AActor* Spot);

	static bool FindSlot(FData& D, bool bTrap)
	{
		auto* AI = D.AI.Get();
		APawn* Pawn = AI->GetPawn();
		auto* Objects = Pawn->GetWorld()->GetSubsystem<USmartObjectSubsystem>();
		if (!Objects) return false;
		const FGameplayTag Desired = FGameplayTag::RequestGameplayTag(bTrap ? TEXT("Jelly.AI.SmartObjects.Trap") : TEXT("Jelly.AI.SmartObjects.WeaponRack"));
		const FVector Feet = Pawn->GetNavAgentLocation();
		FSmartObjectRequest Request;
		Request.QueryBox = FBox::BuildAABB(Feet, FVector(D.Combat->WorkZoneRadius));
		Request.Filter.UserTags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Users.OldMan")));
		TArray<FSmartObjectRequestResult> Results;
		Objects->FindSmartObjects(Request, Results, Pawn);
		struct FCandidate { int32 Index; FVector Point; };
		TArray<FCandidate> Candidates;
		for (int32 I = 0; I < Results.Num(); ++I)
		{
			FGameplayTagContainer Tags;
			const auto Slot = Objects->GetSlotTransform(Results[I]);
			if (Slot.IsSet() && Objects->ReadSlotData(Results[I].SlotHandle,
				[&Tags](FConstSmartObjectSlotView View){ View.GetActivityTags(Tags); }) && Tags.HasTagExact(Desired))
				Candidates.Add(FCandidate{I, Slot->GetLocation()});
		}
		Candidates.Sort([Feet](const FCandidate& A, const FCandidate& B)
		{
			return FVector::DistSquared(A.Point, Feet) < FVector::DistSquared(B.Point, Feet);
		});
		for (const auto& Candidate : Candidates)
		{
			auto* Path = UNavigationSystemV1::FindPathToLocationSynchronously(AI, Feet, Candidate.Point, AI);
			if (!Path || !Path->IsValid() || Path->IsPartial()) continue;
			D.Claim = Objects->MarkSlotAsClaimed(Results[Candidate.Index].SlotHandle, ESmartObjectClaimPriority::Normal, FConstStructView());
			if (!D.Claim.IsValid()) continue;
			auto* SO = Objects->GetSmartObjectComponent(D.Claim);
			D.Spot = SO ? SO->GetOwner() : nullptr;
			if (D.Spot.IsValid() && (!bTrap || IsFreeTrapSpot(D.Spot.Get())) && MoveTo(D, Candidate.Point, 60.f)) return true;
			Objects->MarkSlotAsFree(D.Claim);
			D.Claim = {};
		}
		return false;
	}

	static void CancelTrap(FData& D)
	{
		if (D.bStarted && D.Index == 0 && D.Spot.IsValid())
			if (auto* Fn = D.Spot->FindFunction(TEXT("CancelInteract")); Fn && Fn->ParmsSize == 0)
				D.Spot->ProcessEvent(Fn, nullptr);
	}

	static bool IsFreeTrapSpot(AActor* Spot)
	{
		if (!Spot) return false;
		auto* List = FindFProperty<FArrayProperty>(Spot->GetClass(), TEXT("ListOfTraps"));
		auto* Field = List ? CastField<FClassProperty>(List->Inner) : nullptr;
		if (!Field) return false;
		FScriptArrayHelper_InContainer Classes(List, Spot);
		if (Classes.Num() == 0) return false;
		for (int32 I = 0; I < Classes.Num(); ++I)
		{
			UClass* Type = Cast<UClass>(Field->GetObjectPropertyValue(Classes.GetRawPtr(I)));
			if (!Type) return false;
			for (TActorIterator<AActor> It(Spot->GetWorld(), Type); It; ++It)
				if (It->GetOwner() == Spot) return false;
		}
		return true;
	}

	static bool StartTrap(FData& D, double Now)
	{
		auto* Spot = D.Spot.Get();
		auto* Start = Spot ? Spot->FindFunction(TEXT("StartInteract")) : nullptr;
		if (!Start || Start->ParmsSize != sizeof(ACharacter*)) return false;
		auto* Character = Cast<ACharacter>(D.AI->GetPawn());
		if (!Character) return false;
		if (!IsFreeTrapSpot(Spot)) return false;
		double Seconds = 3;
		if (auto* Field = FindFProperty<FDoubleProperty>(Spot->GetClass(), TEXT("ObjectUsingTime")))
			Seconds = Field->GetPropertyValue_InContainer(Spot);
		else if (auto* Single = FindFProperty<FFloatProperty>(Spot->GetClass(), TEXT("ObjectUsingTime")))
			Seconds = Single->GetPropertyValue_InContainer(Spot);
		if (Seconds <= 0) return false;
		D.Combat->bPlacing = true;
		D.Combat->SetSenses(1,1,true);
		auto* Field = FindFProperty<FObjectPropertyBase>(Spot->GetClass(), TEXT("StartAnimMontage"));
		auto* Clip = Field ? Cast<UAnimMontage>(Field->GetObjectPropertyValue_InContainer(Spot)) : nullptr;
		if (Clip)
		{
			Spot->ProcessEvent(Start, &Character);
			D.Until = Now + Clip->GetPlayLength() + Seconds + .2;
		}
		else
		{
			// Unconfigured trap spots only start their timer on montage completion.
			// Keep the delay cancellable in this task; let the spot choose and spawn its trap.
			D.Index = 1;
			D.Until = Now + Seconds;
		}
		D.bStarted = true;
		return true;
	}

	static void StartRack(FData& D, USmartObjectSubsystem& Objects)
	{
		auto* Behavior = Objects.MarkSlotAsOccupied<UGameplayInteractionSmartObjectBehaviorDefinition>(D.Claim);
		if (!Behavior) return;
		D.Interaction.SetContextActor(D.AI->GetPawn());
		D.Interaction.SetSmartObjectActor(D.Spot.Get());
		D.Interaction.SetClaimedHandle(D.Claim);
		D.bInteracting = D.Interaction.Activate(*Behavior);
	}
}

EStateTreeRunStatus FLomStateTreeTask_HunterCombat::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	using enum ELomHunterAction;
	using enum EStateTreeRunStatus;
	auto& D = Context.GetInstanceData(*this);
	auto* AI = Cast<AAIController>(Context.GetOwner());
	if (!AI)
		if (const auto* Comp = Cast<UActorComponent>(Context.GetOwner())) AI = Cast<AAIController>(Comp->GetOwner());
	auto* Pawn = AI ? Cast<ACharacter>(AI->GetPawn()) : nullptr;
	auto* C = Pawn ? Pawn->FindComponentByClass<ULomHunterCombatComponent>() : nullptr;
	if (!C || !Pawn->HasAuthority()) return Failed;
	D.AI = AI;
	D.Combat = C;
	D.bStarted = D.bDeferred = D.bInteracting = false;
	D.Next = 0;
	D.Index = 0;
	const double Now = Pawn->GetWorld()->GetTimeSeconds();
	switch (D.Action)
	{
	case Work:
		C->bWorking = true;
		C->bFighting = false;
		D.Index = INDEX_NONE;
		C->SetSenses(.8f, .65f);
		C->Equip(false);
		break;
	case Alerted:
		C->Noises = 0;
		C->LastAlert = Now;
		return Succeeded;
	case Guard:
		C->LastAlert = Now;
		C->Noises = 0;
		C->bFighting = false;
		C->SetSenses(1,1);
		C->NextTrap = FMath::Max(C->NextTrap, Now + 5);
		break;
	case Draw:
		if (C->IsArmed()) return Succeeded;
		Pawn->GetCharacterMovement()->MaxWalkSpeed = 315;
		if (LomHunterTasks::FindSlot(D, false)) D.Until = Now + 12;
		else { D.bStarted = true; D.Until = Now + .45; }
		break;
	case Patrol:
		if (!C->Visible().IsEmpty()) C->Signal(TEXT("Jelly.AI.Hunter.Spotted"));
		break;
	case Trap:
		C->NextTrap = Now + FMath::Max(5.f, C->TrapInterval);
		if (!C->Visible().IsEmpty() || !LomHunterTasks::FindSlot(D, true)) return Failed;
		C->NoiseScore = -1;
		D.Until = Now + 12;
		break;
	case Chase:
	case Attack:
		C->bFighting = true;
		C->Equip(true);
		C->LastAlert = Now;
		if (D.Action == Chase)
		{
			C->LastDamage = Now;
			// Use the manager's normal one-selection exclusion. Its next successful
			// selection replaces LastTarget and starts a fresh history of one.
			if (C->FailedTarget.IsValid() && C->Visible().Num() > 1)
			{
				auto* Field = FindFProperty<FObjectPropertyBase>(AI->GetClass(), TEXT("BP_AggroManagerComponent"));
				auto* Manager = Field ? Field->GetObjectPropertyValue_InContainer(AI) : nullptr;
				if (Manager)
				{
					auto* Last = FindFProperty<FObjectPropertyBase>(Manager->GetClass(), TEXT("LastTarget"));
					auto* Count = FindFProperty<FIntProperty>(Manager->GetClass(), TEXT("BeingTargetCount"));
					if (Last && Count && C->FailedTarget->IsA(Last->PropertyClass))
					{
						Last->SetObjectPropertyValue_InContainer(Manager, C->FailedTarget.Get());
						Count->SetPropertyValue_InContainer(Manager, 3);
					}
				}
			}
			C->FailedTarget.Reset();
		}
		break;
	case Search:
		C->bFighting = false;
		break;
	case Windup:
	{
		const float Seconds = FMath::Max(.2f, C->Windup * (C->bFastNext ? .75f : 1.f));
		C->bFastNext = false;
		C->BeginAim(C->LookTarget(), Now, Seconds);
		D.Until = Now + Seconds - .1; // GA_J_ShootGun's montage contributes the last 100 ms.
		break;
	}
	case Shield:
		AI->StopMovement();
		C->bFighting = true;
		C->SetCover(true);
		D.Until = Now + .85;
		break;
	case Rage:
		C->SetRage(true);
		C->bFighting = true;
		D.Until = Now + FMath::FRandRange(8.f, 10.f);
		break;
	case PursueSource:
	case Investigate:
		D.Until = Now + 10;
		C->bFighting = D.Action == PursueSource;
		if (C->bFighting) Pawn->GetCharacterMovement()->MaxWalkSpeed = 315;
		if (!LomHunterTasks::MoveTo(D, C->bFighting ? C->LastSource : C->NoisePoint, 85)) return Failed;
		break;
	case Cooldown:
		D.Until = Now + .3;
		break;
	}
	return Running;
}

EStateTreeRunStatus FLomStateTreeTask_HunterCombat::Tick(FStateTreeExecutionContext& Context, float Dt) const
{
	using enum ELomHunterAction;
	using enum EStateTreeRunStatus;
	auto& D = Context.GetInstanceData(*this);
	auto* AI = D.AI.Get();
	auto* C = D.Combat.Get();
	if (!AI || !C || AI->GetPawn() != C->GetOwner()) return Failed;
	const double Now = Context.GetWorld()->GetTimeSeconds();
	switch (D.Action)
	{
	case Work:
		if (Now >= D.Next)
		{
			D.Next = Now + .2;
			LomHunterTasks::WorkSenses(D);
		}
		break;
	case Guard:
		if (Now - C->LastAlert >= C->GuardSeconds && !C->bPlacing && Now >= D.Next)
		{
			D.Next = Now + 1;
			if (!C->PlayerInZone()) C->Signal(TEXT("Jelly.AI.Hunter.Quiet"));
		}
		break;
	case Patrol:
		if (Now >= C->NextTrap)
		{
			C->NextTrap = Now + C->TrapInterval;
			C->Signal(TEXT("Jelly.AI.Hunter.Trap"));
		}
		break;
	case Draw:
	case Trap:
	{
		const bool bTrap = D.Action == Trap;
		auto* Objects = Context.GetWorld()->GetSubsystem<USmartObjectSubsystem>();
		if (bTrap && !C->Visible().IsEmpty()) { C->Signal(TEXT("Jelly.AI.Hunter.Spotted")); return Running; }
		if (!D.bStarted)
		{
			const bool bAtSlot = FVector::DistSquared2D(AI->GetPawn()->GetNavAgentLocation(), D.Goal) < FMath::Square(75.);
			const bool bValid = D.Spot.IsValid() && Objects && Objects->IsClaimedSmartObjectValid(D.Claim);
			if (bValid && bAtSlot)
			{
				LomHunterTasks::Stop(D);
				if (bTrap) return LomHunterTasks::StartTrap(D, Now) ? Running : Failed;
				LomHunterTasks::StartRack(D, *Objects);
			}
			else if (bValid && Now < D.Until && AI->GetMoveStatus() != EPathFollowingStatus::Idle) break;
			else if (bTrap) return Failed;
			D.bStarted = true;
			D.Until = Now + (D.bInteracting ? 3. : .45);
		}
		if (D.bInteracting && !D.Interaction.Tick(Dt)) D.Until = Now;
		if (Now < D.Until) break;
		if (bTrap)
		{
			if (D.Index == 1)
			{
				if (!LomHunterTasks::IsFreeTrapSpot(D.Spot.Get()) || !Objects || !Objects->IsClaimedSmartObjectValid(D.Claim)) return Failed;
				auto* Spawn = D.Spot->FindFunction(TEXT("Spawntrap"));
				if (!Spawn || Spawn->ParmsSize != 0) return Failed;
				D.Spot->ProcessEvent(Spawn, nullptr);
			}
			D.bStarted = false;
			D.bDeferred = true;
		}
		else C->Equip(true);
		return Succeeded;
	}
	case Attack:
	case Chase:
		if (Now >= C->LastDamage + C->NoDamageSeconds && Now > C->LockedUntil && Now >= D.Next)
		{
			D.Next = Now + 1;
			const auto Targets = C->Visible();
			C->LastDamage = Now;
			if (Targets.Num() > 1)
			{
				C->FailedTarget = C->LookTarget();
				C->Signal(TEXT("Jelly.AI.Hunter.Retry"));
			}
			else if (Now - C->LastNoise < 10) C->ReplayNoise();
			else C->Signal(TEXT("Jelly.AI.Hunter.Return"));
		}
		break;
	case Windup:
		if (Now >= D.Until)
		{
			if (D.Combat->LockedTarget.IsValid()) C->SetLookTarget(C->LockedTarget.Get());
			D.bStarted = true;
			return Succeeded;
		}
		break;
	case Shield:
		if (Now >= D.Until) return C->Visible().IsEmpty() ? Failed : Succeeded;
		break;
	case Rage:
	{
		if (Now >= D.Until) return C->Visible().IsEmpty() ? Failed : Succeeded;
		if (Now < D.Next) break;
		const auto Players = C->Visible();
		if (Players.IsEmpty())
		{
			if (D.Move.IsValid() && AI->GetMoveStatus() != EPathFollowingStatus::Idle) break;
			LomHunterTasks::MoveTo(D, D.Goal.IsNearlyZero() ? C->LastSource : D.Goal, 100);
			D.Next = Now + .5;
			break;
		}
		LomHunterTasks::Stop(D);
		auto* P = Players[D.Index++ % Players.Num()];
		D.Focus = P;
		D.Goal = P->GetActorLocation();
		AI->SetFocus(P);
		C->SetLookTarget(P);
		C->BeginAim(P, Now, .1f);
		if (auto* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(AI->GetPawn()); ASC && C->ShotAbility)
			ASC->TryActivateAbilityByClass(C->ShotAbility);
		D.Next = Now + FMath::Max(.35f, C->EnragedInterval);
		break;
	}
	case PursueSource:
	case Investigate:
		if (!C->Visible().IsEmpty()) C->Signal(TEXT("Jelly.AI.Hunter.Spotted"));
		else if (Now >= D.Until) return Succeeded;
		break;
	case Cooldown:
		if (Now >= D.Until) return Succeeded;
		break;
	default: break;
	}
	return Running;
}

void FLomStateTreeTask_HunterCombat::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	using enum ELomHunterAction;
	auto& D = Context.GetInstanceData(*this);
	LomHunterTasks::Stop(D);
	if (D.bInteracting)
	{
		D.Interaction.Deactivate();
		D.Interaction = FGameplayInteractionContext();
	}
	if (D.Action == Trap) LomHunterTasks::CancelTrap(D);
	if (D.Claim.IsValid() && Context.GetWorld())
		if (auto* Objects = Context.GetWorld()->GetSubsystem<USmartObjectSubsystem>(); Objects && Objects->IsClaimedSmartObjectValid(D.Claim))
			Objects->MarkSlotAsFree(D.Claim);
	D.Claim = {};
	D.Spot.Reset();
	auto* C = D.Combat.Get();
	if (!C) return;
	switch (D.Action)
	{
	case Work: C->bWorking = false; C->SetSenses(1,1); break;
	case Trap:
		C->bPlacing = false;
		C->SetSenses(1,1);
		if (D.bDeferred) C->ReplayNoise();
		break;
	case Shield: C->SetCover(false); break;
	case Rage:
		if (D.AI.IsValid() && D.AI->GetFocusActor() == D.Focus.Get()) D.AI->ClearFocus(EAIFocusPriority::Gameplay);
		C->SetRage(false);
		break;
	case Windup: if (!D.bStarted) C->ClearAim(); break;
	case Attack:
	case Chase:
	case PursueSource: C->bFighting = false; break;
	default: break;
	}
	D.Combat.Reset();
	D.AI.Reset();
}
