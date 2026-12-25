#include "AI/LomPigAIController.h"
#include "AI/LomAIIdentity.h"
#include "AI/LomPigCharacter.h"
#include "AI/LomAIHabitat.h"
#include "AI/StateTree/LomStateTreeTask_Escape.h"
#include "Components/SphereComponent.h"
#include "AI/LomAIVoiceComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

bool FLomPigStimuli::Hear(double Now, float Window)
{
	Sounds.RemoveAll([=](double Time){ return Now - Time > Window; });
	Sounds.Add(Now);
	if (Sounds.Num() < 3) return false;
	Sounds.Reset();
	return true;
}

bool FLomPigStimuli::ReactToNoise(double Now, float Window, ELomPigPhase Listener,
	bool bIgnoreSnort, bool bNearbyThreat)
{
	if (bNearbyThreat || (Listener != ELomPigPhase::Idle && Listener != ELomPigPhase::Guard)) return false;
	// A guard snort must never recruit another guard or sustain its focus timer.
	if (bIgnoreSnort)
		return false;
	return Listener == ELomPigPhase::Guard || Hear(Now, Window);
}

bool FLomPigStimuli::Hit(double Now, float Window, int32 Limit)
{
	if (Now - LastImpact > Window) Impacts = 0;
	LastImpact = Now;
	return ++Impacts >= FMath::Max(2, Limit);
}

ALomPigAIController::ALomPigAIController()
{
	ConfigureSight(TEXT("PigSight"), 650.f, 750.f);
}

void ALomPigAIController::PrepareBehavior_Implementation(APawn* InPawn)
{
	Super::PrepareBehavior_Implementation(InPawn);
	Pig = Cast<ALomPigCharacter>(InPawn);
	if (!Pig || !HasAuthority()) return;
	Phase = ELomPigPhase::Idle;
	bSevereThreat = false;
	Stimuli = {};
	LastProximity = LastDanger = LastContactAt = LastNoise = -100.;
	ResumeAt = 0.;
	ULomAIHabitatLibrary::ConfigureHabitat(Pig, nullptr, Pig->HomeRadius, Pig->WalkSpeed, false);
	Pig->GetCharacterMovement()->MaxWalkSpeed = Pig->WalkSpeed;
	InitializeSenses();
}

void ALomPigAIController::OnUnPossess()
{
	ResetPigAggro();
	Super::OnUnPossess();
	Predators.Reset();
	NearbyThreat.Reset();
	LastContact.Reset();
	LastEmitter.Reset();
	Pig = nullptr;
}

void ALomPigAIController::OnControlChanged(bool bNowBlocked)
{
	if (bNowBlocked) bSevereThreat = Phase == ELomPigPhase::Escape;
}

void ALomPigAIController::RecordDanger(FVector Location)
{
	if (!Pig) return;
	StepSource = Location;
	bSevereThreat = true;
	ULomEscapeLibrary::SetEscapeThreat(this, Location);
	LastDanger = GetWorld()->GetTimeSeconds();
	if (Phase != ELomPigPhase::Escape) NotifyBehavior(TEXT("Jelly.AI.Pig.Danger"));
}

void ALomPigAIController::RecordProximity(FVector Location)
{
	if (!Pig || IsAIBlocked()) return;
	StepSource = Location;
	LastProximity = GetWorld()->GetTimeSeconds();
	if (Phase != ELomPigPhase::Guard) NotifyBehavior(TEXT("Jelly.AI.Pig.ThreatNearby"));
}

bool ALomPigAIController::IsPredator(const AActor* Source) const
{
	if (!IsValid(Source)) return false;
	return ULomAIIdentity::IsFarmPredator(Source) ||
		PredatorTags.ContainsByPredicate([Source](FName Tag){return Source->ActorHasTag(Tag);});
}

void ALomPigAIController::FilteredSight(AActor* Source, bool bVisible)
{
	if (!Pig || !IsPredator(Source)) return;
	if (bVisible)
	{
		Predators.Add(Source);
		RecordDanger(Source->GetActorLocation());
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
	if (Stimuli.Hit(Now, AgitatedSeconds, ImpactsToFlee) || IsPredator(Source) || Phase == ELomPigPhase::Escape)
	{
		RecordDanger(Location);
		return;
	}
	StepSource = Location;
	if (Phase != ELomPigPhase::Agitated) NotifyBehavior(TEXT("Jelly.AI.Pig.DirectImpact"));
}

void ALomPigAIController::NearbyStimulus(FVector Location)
{
	if (Pig && !NearbyThreat.IsValid() && (Phase == ELomPigPhase::Idle || Phase == ELomPigPhase::Guard))
		RecordProximity(Location);
}

void ALomPigAIController::FilteredNoise(AActor* Source, FVector Location)
{
	if (!Pig || Source == Pig || Source == this) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (LastEmitter.Get() == Source && Now - LastNoise < 0.2 && Location.Equals(LastSound, 15.)) return;
	LastEmitter = Source;
	LastNoise = Now;
	LastSound = Location;
	bool bIgnoreSnort = false;
	if (const auto* Emitter = Cast<ALomPigCharacter>(Source))
	{
		const auto Voice = Emitter->Voice->GetActiveVoice();
		bIgnoreSnort = Voice != FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Agitated")) &&
			Voice != FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Escape"));
	}
	if (Stimuli.ReactToNoise(Now, SoundWindow, Phase, bIgnoreSnort, NearbyThreat.IsValid()))
		NearbyStimulus(Location);
}

void ALomPigAIController::AggroReached(AActor* Source, FVector Location)
{
	if (Pig && Source != Pig && Phase != ELomPigPhase::Escape)
		RecordDanger(Location);
}

float ALomPigAIController::GetGuardRadius() const
{
	return Pig ? Pig->GuardZone->GetScaledSphereRadius() : 0.f;
}

AActor* ALomPigAIController::ObserveThreat()
{
	NearbyThreat.Reset();
	if (!Pig || IsAIBlocked()) return nullptr;
	for (auto It = Predators.CreateIterator(); It; ++It)
	{
		if (!It->IsValid()) { It.RemoveCurrent(); continue; }
		const FVector Point = It->Get()->GetActorLocation();
		if (FVector::DistSquared(Point, Pig->GetActorLocation()) > FMath::Square(750.)) { It.RemoveCurrent(); continue; }
		return It->Get();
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
		if (IsPredator(Actor)) return Actor;
		if (D <= Distance && (ULomAIIdentity::IsGuardThreat(Actor) ||
			HostileTags.ContainsByPredicate([Actor](FName Tag){return Actor->ActorHasTag(Tag); })))
		{
			Distance = D;
			Nearest = Actor;
		}
	}
	NearbyThreat = Nearest;
	return Nearest;
}
