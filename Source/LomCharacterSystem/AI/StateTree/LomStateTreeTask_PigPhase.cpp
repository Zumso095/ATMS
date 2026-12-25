#include "AI/StateTree/LomStateTreeTask_PigPhase.h"
#include "StateTreeExecutionContext.h"
#include "AI/LomPigCharacter.h"
#include "AI/StateTree/LomStateTreeTask_Escape.h"
#include "GameFramework/CharacterMovementComponent.h"

FLomStateTreeTask_PigPhase::FLomStateTreeTask_PigPhase(ELomPigPhase InPhase) : Phase(InPhase)
{
	bShouldCallTick = true;
	bConsideredForCompletion = false;
}

EStateTreeRunStatus FLomStateTreeTask_PigPhase::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	auto* AI = Cast<ALomPigAIController>(Data.AIController);
	if (!AI || !IsValid(AI->Pig) || !AI->HasAuthority() || AI->IsAIBlocked()) return EStateTreeRunStatus::Failed;
	AI->Phase = Phase;
	AI->bSevereThreat = Phase == ELomPigPhase::Escape;
	AI->Stimuli.Sounds.Reset();
	Data.EnteredAt = AI->GetWorld()->GetTimeSeconds();
	Data.UntilScan = .2f;
	Data.StepAt = 0.;
	Data.bInsideClose = false;
	auto* Move = AI->Pig->GetCharacterMovement();
	Data.PreviousSpeed = Move->MaxWalkSpeed;
	Data.bUseControllerRotation = Move->bUseControllerDesiredRotation;
	Data.bOrientToMovement = Move->bOrientRotationToMovement;
	Move->MaxWalkSpeed = Phase == ELomPigPhase::Escape ? AI->Pig->RunSpeed :
		Phase == ELomPigPhase::Agitated ? AI->Pig->RunSpeed * .8f : AI->Pig->WalkSpeed;
	Move->bOrientRotationToMovement = Phase != ELomPigPhase::Guard;
	Move->bUseControllerDesiredRotation = Phase == ELomPigPhase::Guard;
	if (Phase == ELomPigPhase::Guard) AI->SetFocalPoint(AI->StepSource);
	if (Phase == ELomPigPhase::Idle)
	{
		AI->ResumeAt = Data.EnteredAt + AI->ReturnDelay;
		AI->Stimuli = {};
	}
	return EStateTreeRunStatus::Running;
}

void FLomStateTreeTask_PigPhase::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	auto& Data = Context.GetInstanceData(*this);
	auto* AI = Cast<ALomPigAIController>(Data.AIController);
	if (!AI || !IsValid(AI->Pig) || Data.PreviousSpeed <= 0.f) return;
	if (Phase == ELomPigPhase::Guard) AI->ClearFocus(EAIFocusPriority::Gameplay);
	if (Phase == ELomPigPhase::Escape) AI->ResetPigAggro();
	auto* Move = AI->Pig->GetCharacterMovement();
	Move->MaxWalkSpeed = Data.PreviousSpeed;
	Move->bUseControllerDesiredRotation = Data.bUseControllerRotation;
	Move->bOrientRotationToMovement = Data.bOrientToMovement;
}

EStateTreeRunStatus FLomStateTreeTask_PigPhase::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	auto& Data = Context.GetInstanceData(*this);
	constexpr auto Running = EStateTreeRunStatus::Running;
	Data.UntilScan -= DeltaTime;
	if (Data.UntilScan > 0.f) return Running;
	Data.UntilScan = .2f;
	auto* AI = Cast<ALomPigAIController>(Data.AIController);
	if (!AI || !IsValid(AI->Pig)) return EStateTreeRunStatus::Failed;
	if (AI->IsAIBlocked()) return Running;
	const double Now = AI->GetWorld()->GetTimeSeconds();
	AActor* Nearby = AI->ObserveThreat();
	if (AI->IsPredator(Nearby))
	{
		AI->RecordDanger(Nearby->GetActorLocation());
		return Running;
	}

	Update(*AI, Data, Nearby, Now);
	return Running;
}

void FLomStateTreeTask_PigIdle::Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const
{
	if (Nearby) AI.RecordProximity(Nearby->GetActorLocation());
}

void FLomStateTreeTask_PigPhase::EndReaction(ALomPigAIController& AI, AActor* Nearby)
{
	if (Nearby) AI.RecordProximity(Nearby->GetActorLocation());
	else AI.NotifyBehavior(TEXT("Jelly.AI.Pig.Quiet"));
}

void FLomStateTreeTask_PigAgitated::Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const
{
	AI.UpdatePigAggro(Nearby);
	if (!AI.bSevereThreat && Now - FMath::Max(Data.EnteredAt, AI.Stimuli.LastImpact) >= AI.AgitatedSeconds)
		EndReaction(AI, Nearby);
}

void FLomStateTreeTask_PigEscape::Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const
{
	if (Nearby) ULomEscapeLibrary::SetEscapeThreat(&AI, Nearby->GetActorLocation());
	if (Now - FMath::Max(Data.EnteredAt, AI.LastDanger) >= AI.EscapeSeconds)
		EndReaction(AI, Nearby);
}

void FLomStateTreeTask_PigGuard::Update(ALomPigAIController& AI, FLomPigPhaseInstanceData& Data, AActor* Nearby, double Now) const
{
	if (Nearby) AI.RecordProximity(Nearby->GetActorLocation());
	AI.UpdatePigAggro(Nearby);
	if (AI.bSevereThreat) return;
	if (!Nearby && Now - FMath::Max(AI.LastProximity, Data.EnteredAt) >= AI.GuardSeconds)
	{
		AI.ResetPigAggro();
		AI.NotifyBehavior(TEXT("Jelly.AI.Pig.Quiet"));
		return;
	}

	AI.SetFocalPoint(AI.StepSource);
	const double Distance = Nearby ? AI.Pig->GetDistanceTo(Nearby) : DBL_MAX;
	if (Distance > AI.CloseDistance + 30.) Data.bInsideClose = false;
	if (!Data.bInsideClose && Distance < AI.CloseDistance && Now >= Data.StepAt)
	{
		Data.bInsideClose = true;
		Data.StepAt = Now + 1.;
		AI.NotifyBehavior(TEXT("Jelly.AI.Pig.TooClose"));
	}
}
