#include "AI/LomPigAIController.h"
#include "AI/LomPigCharacter.h"
#include "AI/LomAIHabitat.h"
#include "AI/StateTree/LomStateTreeTask_Escape.h"
#include "Components/SphereComponent.h"
#include "Components/StateTreeAIComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Sight.h"
#include "StateTree.h"
#include "StateTreeEvents.h"
#include "TimerManager.h"

bool FLomPigStimuli::Hear(double Now, float Window)
{
	Sounds.RemoveAll([=](double Time){ return Now - Time > Window; });
	Sounds.Add(Now);
	if (Sounds.Num() < 3) return false;
	Sounds.Reset();
	return true;
}

bool FLomPigStimuli::Hit(double Now, float Window, int32 Limit)
{
	if (Now - LastImpact > Window) Impacts = 0;
	LastImpact = Now;
	return ++Impacts >= FMath::Max(2, Limit);
}

ALomPigAIController::ALomPigAIController()
{
	auto* Senses = CreateDefaultSubobject<UAIPerceptionComponent>(TEXT("AIPerception"));
	SetPerceptionComponent(*Senses);
	auto* Sight = CreateDefaultSubobject<UAISenseConfig_Sight>(TEXT("PigSight"));
	Sight->SightRadius = 650.f;
	Sight->LoseSightRadius = 750.f;
	Sight->PeripheralVisionAngleDegrees = 180.f;
	Sight->DetectionByAffiliation.bDetectEnemies = true;
	Sight->DetectionByAffiliation.bDetectFriendlies = true;
	Sight->DetectionByAffiliation.bDetectNeutrals = true;
	Senses->ConfigureSense(*Sight);
	Senses->SetDominantSense(Sight->GetSenseImplementation());
}

void ALomPigAIController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	Pig = Cast<ALomPigCharacter>(InPawn);
	if (!Pig || !HasAuthority()) return;
	Phase = ELomPigPhase::Idle;
	Stimuli = {};
	bRetreat = bInsideClose = false;
	LastContactAt = LastNoise = -100.;
	ResumeAt = Until = StepAt = 0.;
	ULomAIHabitatLibrary::ConfigureHabitat(Pig, nullptr, Pig->HomeRadius, Pig->WalkSpeed, false);
	Pig->GetCharacterMovement()->MaxWalkSpeed = Pig->WalkSpeed;
	InitializeSenses(Pig);
	if (!ensure(BehaviorTreeAsset)) return;
	Tree = NewObject<UStateTreeAIComponent>(this);
	Tree->SetStateTree(BehaviorTreeAsset);
	Tree->RegisterComponent();
	if (!Tree->IsRunning()) Tree->StartLogic();
	GetWorldTimerManager().SetTimer(CheckTimer, this, &ALomPigAIController::CheckSurroundings, 0.2f, true);
}

void ALomPigAIController::OnUnPossess()
{
	GetWorldTimerManager().ClearTimer(CheckTimer);
	if (Tree)
	{
		Tree->StopLogic(TEXT("Unpossessed"));
		Tree->DestroyComponent();
		Tree = nullptr;
	}
	ResetPigAggro();
	Predators.Reset();
	LastContact.Reset();
	LastEmitter.Reset();
	Pig = nullptr;
	Super::OnUnPossess();
}

void ALomPigAIController::Signal(FName Tag)
{
	if (Tree && Tree->IsRunning()) Tree->SendStateTreeEvent(FStateTreeEvent(FGameplayTag::RequestGameplayTag(Tag)));
}

void ALomPigAIController::Change(ELomPigPhase Next, FVector Location)
{
	if (!Pig) return;
	const double Now = GetWorld()->GetTimeSeconds();
	Threat = Location;
	if (Next == ELomPigPhase::Escape) ULomEscapeLibrary::SetEscapeThreat(this, Location);
	const bool bChanged = Phase != Next;
	const bool bWasFleeing = Phase == ELomPigPhase::Escape;
	Phase = Next;
	UCharacterMovementComponent* Move = Pig->GetCharacterMovement();
	Move->MaxWalkSpeed = Next == ELomPigPhase::Escape ? Pig->RunSpeed : Next == ELomPigPhase::Agitated ? Pig->RunSpeed * 0.8f : Pig->WalkSpeed;
	Move->bOrientRotationToMovement = Next != ELomPigPhase::Guard;
	Move->bUseControllerDesiredRotation = Next == ELomPigPhase::Guard;
	if (Next == ELomPigPhase::Guard) SetFocalPoint(Threat);
	else ClearFocus(EAIFocusPriority::Gameplay);
	if (bWasFleeing && bChanged) ResetPigAggro();
	if (bChanged)
	{
		bRetreat = bInsideClose = false;
		Stimuli.Sounds.Reset();
	}
	switch (Next)
	{
	case ELomPigPhase::Idle:
		ResumeAt = Now + ReturnDelay;
		Stimuli = {};
		if (bChanged) Signal(TEXT("Jelly.AI.Pig.Idle"));
		break;
	case ELomPigPhase::Guard:
		Until = Now + GuardSeconds;
		if (bChanged) Signal(TEXT("Jelly.AI.Pig.Guard"));
		break;
	case ELomPigPhase::Agitated:
		Until = Now + AgitatedSeconds;
		if (bChanged) Signal(TEXT("Jelly.AI.Pig.Agitated"));
		break;
	case ELomPigPhase::Escape:
		Until = Now + EscapeSeconds;
		if (bChanged) Signal(TEXT("Jelly.AI.Pig.Escape"));
		break;
	}
}

bool ALomPigAIController::IsPredator(const AActor* Source) const
{
	if (!IsValid(Source)) return false;
	if (PredatorTags.ContainsByPredicate([Source](FName Tag){return Source->ActorHasTag(Tag);})) return true;
	const FString Name = Source->GetClass()->GetName();
	return Name.StartsWith(TEXT("BP_J_Dog_")) || Name.StartsWith(TEXT("BP_J_Cat_"));
}

void ALomPigAIController::FilteredSight(AActor* Source, bool bVisible)
{
	if (!Pig || !IsPredator(Source)) return;
	if (bVisible)
	{
		Predators.Add(Source);
		Change(ELomPigPhase::Escape, Source->GetActorLocation());
	}
	else Predators.Remove(Source);
}

void ALomPigAIController::DirectStimulus(AActor* Source, FVector Location)
{
	if (!Pig || Source == Pig) return;
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bContact = LastContact.Get() == Source && Now - LastContactAt < 0.35;
	LastContact = Source;
	LastContactAt = Now;
	if (bContact) return;
	const bool bEscape = Stimuli.Hit(Now, AgitatedSeconds, ImpactsToFlee) || IsPredator(Source) || Phase == ELomPigPhase::Escape;
	Change(bEscape ? ELomPigPhase::Escape : ELomPigPhase::Agitated, Location);
}

void ALomPigAIController::NearbyStimulus(FVector Location)
{
	if (Pig && (Phase == ELomPigPhase::Idle || Phase == ELomPigPhase::Guard))
		Change(ELomPigPhase::Guard, Location);
}

void ALomPigAIController::FilteredNoise(AActor* Source, FVector Location)
{
	if (!Pig || Source == Pig || Source == this) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (LastEmitter.Get() == Source && Now - LastNoise < 0.2 && Location.Equals(LastSound, 15.)) return;
	LastEmitter = Source;
	LastNoise = Now;
	LastSound = Location;
	if (Phase == ELomPigPhase::Guard || (Phase == ELomPigPhase::Idle && Stimuli.Hear(Now, SoundWindow)))
		NearbyStimulus(Location);
}

void ALomPigAIController::AggroReached(AActor* Source, FVector Location)
{
	if (Pig && Source != Pig && Phase != ELomPigPhase::Escape)
		Change(ELomPigPhase::Escape, Location);
}

bool ALomPigAIController::NeedsReturn() const
{
	return Pig && !ULomAIHabitatLibrary::IsInHabitat(Pig);
}

void ALomPigAIController::FinishRetreat()
{
	bRetreat = false;
}

void ALomPigAIController::CheckSurroundings()
{
	if (!Pig || !Tree || !Tree->IsRunning()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It = Predators.CreateIterator(); It; ++It)
	{
		if (!It->IsValid()) { It.RemoveCurrent(); continue; }
		const FVector Point = It->Get()->GetActorLocation();
		if (FVector::DistSquared(Point, Pig->GetActorLocation()) > FMath::Square(750.)) { It.RemoveCurrent(); continue; }
		if (Phase != ELomPigPhase::Escape || Now >= Until) Change(ELomPigPhase::Escape, Point);
		else ULomEscapeLibrary::SetEscapeThreat(this, Point);
		return;
	}
	TArray<AActor*> Nearby;
	Pig->GuardZone->GetOverlappingActors(Nearby, APawn::StaticClass());
	AActor* Nearest = nullptr;
	double Distance = Pig->GuardZone->GetScaledSphereRadius();
	for (AActor* Actor : Nearby)
	{
		if (!IsValid(Actor) || Actor == Pig) continue;
		const double D = FVector::Dist2D(Pig->GetActorLocation(), Actor->GetActorLocation());
		if (D > Pig->GuardZone->GetScaledSphereRadius()) continue;
		if (IsPredator(Actor))
		{
			if (Phase != ELomPigPhase::Escape || Now >= Until) Change(ELomPigPhase::Escape, Actor->GetActorLocation());
			else ULomEscapeLibrary::SetEscapeThreat(this, Actor->GetActorLocation());
			return;
		}
		if (D <= Distance && (CastChecked<APawn>(Actor)->IsPlayerControlled() ||
			HostileTags.ContainsByPredicate([Actor](FName Tag){return Actor->ActorHasTag(Tag); })))
		{
			Distance = D;
			Nearest = Actor;
		}
	}
	if (Phase == ELomPigPhase::Escape || Phase == ELomPigPhase::Agitated)
	{
		if (Phase == ELomPigPhase::Escape && Nearest) ULomEscapeLibrary::SetEscapeThreat(this, Nearest->GetActorLocation());
		if (Phase == ELomPigPhase::Agitated && Nearest) UpdatePigAggro(Nearest, 0.2f);
		if (Now < Until) return;
		Change(Nearest ? ELomPigPhase::Guard : ELomPigPhase::Idle, Nearest ? Nearest->GetActorLocation() : Threat);
		return;
	}
	if (Nearest)
	{
		Change(ELomPigPhase::Guard, Nearest->GetActorLocation());
		UpdatePigAggro(Nearest, 0.2f);
		if (Phase != ELomPigPhase::Guard) return;
		if (Distance > CloseDistance + 30.) bInsideClose = false;
		if (!bInsideClose && Distance < CloseDistance && Now > StepAt)
		{
			bInsideClose = bRetreat = true;
			StepAt = Now + 1.;
			Signal(TEXT("Jelly.AI.Pig.BackAway"));
		}
	}
	else
	{
		bInsideClose = false;
		if (Phase == ELomPigPhase::Guard && Now >= Until)
		{
			ResetPigAggro();
			Change(ELomPigPhase::Idle, Threat);
		}
	}
}
