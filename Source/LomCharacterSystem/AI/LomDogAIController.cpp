#include "AI/LomDogAIController.h"
#include "AI/LomAIIdentity.h"

#include "AI/LomDogCharacter.h"
#include "AI/LomAIVoiceComponent.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "AI/LomDogPackSubsystem.h"
#include "AI/LomAIHabitat.h"
#include "AI/LomAnimalNavigation.h"
#include "AI/LomIdleActivity.h"
#include "AI/StateTree/LomStateTreeTask_Escape.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "NavigationSystem.h"

namespace
{
	bool IsLiveContact(const AActor* Actor)
	{
		if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) return false;
		const auto* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(const_cast<AActor*>(Actor));
		return !ASC || (!ASC->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Character.Dead"))) &&
			(!ASC->HasAttributeSetForAttribute(UHealthAttributeSet::GetHealthAttribute()) ||
			 ASC->GetNumericAttribute(UHealthAttributeSet::GetHealthAttribute()) > 0.f));
	}
}

ALomDogAIController::ALomDogAIController()
{
	DefaultNavigationFilterClass = ULomOutdoorAnimalFilter::StaticClass();
	bRestrictToDefaultNavigationFilter = true;
	ConfigureSight(TEXT("DogSight"), 2300.f, 2450.f);
}

FName ALomDogAIController::ResolvePack(const ALomDogCharacter& Animal)
{
	const auto* Data = FLomAIHabitatData::Find(&Animal);
	return Data && !Data->GroupId.IsNone() ? Data->GroupId : Animal.Pack;
}

float ALomDogAIController::PatrolRadius() const
{
	return Territory.IsValid() ? Territory->ResolvePatrolRadius(Dog->TerritoryRadius) : Dog->TerritoryRadius;
}

FVector ALomDogAIController::PatrolCenter() const
{
	return Territory.IsValid() ? Territory->GetActorLocation() : Anchor;
}

void ALomDogAIController::PrepareBehavior_Implementation(APawn* InPawn)
{
	Super::PrepareBehavior_Implementation(InPawn);
	Dog = Cast<ALomDogCharacter>(InPawn);
	if (!Dog || !HasAuthority()) return;
	Mode = ELomDogMode::Calm;
	ResumeAt = 0.;
	Consecutive = Position = 0;
	QuietAt = DamageDeadline = 0.;
	bSleeping = false;
	LastSoundAt = -1000.;
	ULomAIHabitatLibrary::ConfigureHabitat(Dog, nullptr, Dog->HomeRadius, Dog->CalmSpeed, false);
	const auto* Home = FLomAIHabitatData::Find(Dog);
	Anchor = Home ? Home->SpawnPoint : Dog->GetActorLocation();
	Territory = Home ? Home->Zone.Get() : nullptr;
	PackId = ResolvePack(*Dog);
	InitializeSenses();
	GatherCover();
	GetWorld()->GetSubsystem<ULomDogPackSubsystem>()->Join(this);
}

void ALomDogAIController::Shutdown()
{
	if (!Dog) return;
	if (auto* Pack = GetWorld()->GetSubsystem<ULomDogPackSubsystem>()) Pack->Leave(this);
	if (IsValid(Dog)) CancelBite();
	Territory.Reset();
	PackId = NAME_None;
	Target.Reset();
	PreviousChoice.Reset();
	Contacts.Reset();
	Sounds.Reset();
	RecentNoises.Reset();
	Cover.Reset();
	LostTrail.Reset();
	Dog = nullptr;
}

void ALomDogAIController::OnUnPossess()
{
	Super::OnUnPossess();
	Shutdown();
}

void ALomDogAIController::EndPlay(const EEndPlayReason::Type Reason)
{
	Super::EndPlay(Reason);
	Shutdown();
}

void ALomDogAIController::RefreshSenses(FGameplayTag Activity)
{
	if (!Dog) return;
	const bool bCalm = Mode == ELomDogMode::Calm;
	bSleeping = bCalm && Activity == FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Idle.Sleep"));
	const bool bSniff = Mode == ELomDogMode::Sniff || Mode == ELomDogMode::Track ||
		Activity == FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Idle.Sniff"));
	ApplyDogSenses(bSleeping ? 0.f : bCalm ? 1250.f : 2200.f, bSleeping ? 550.f : bCalm ? 900.f : 2000.f,
		bSniff ? 32.f : bCalm ? 58.f : 78.f, bSleeping);
}

bool ALomDogAIController::Committed() const
{
	return Mode == ELomDogMode::Warn || Mode == ELomDogMode::Pounce || Mode == ELomDogMode::Maul;
}

void ALomDogAIController::SeePlayer(AActor* Subject, bool bSeen)
{
	auto* Player = Cast<APawn>(Subject);
	if (!Dog || !Player || !ULomAIIdentity::IsPlayerTarget(Player) || !HasAuthority()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	auto& Memory = Contacts.FindOrAdd(Player);
	if (!bSeen) { Memory.bVisible = false; return; }
	if (IsAIBlocked() || bSleeping || !IsLiveContact(Player)) return;
	if (!Memory.bVisible)
	{
		Memory.VisibleSince = Now;
		if (!Committed() && Mode != ELomDogMode::Pursue && Mode != ELomDogMode::Retreat && Mode != ELomDogMode::Boundary)
			Dog->Voice->StartVoice(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Warn")));
	}
	Memory.bVisible = true;
	Memory.LastSeen = Now;
	Memory.LastPoint = Player->GetActorLocation();
	QuietAt = Now + QuietSeconds;
	if (Mode == ELomDogMode::Calm) Signal(TEXT("Jelly.AI.Dog.PlayerSighted"));
}

void ALomDogAIController::HearNoise(AActor* Source, FVector Location, double Audibility)
{
	if (!HasAuthority() || IsAIBlocked() || !Dog || Source == Dog || Source == this || ULomAIIdentity::IsDog(Source) ||
		Mode == ELomDogMode::Retreat || Committed()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now - LastSoundAt < 0.25 && Location.Equals(SoundPoint, 25.)) return;
	SoundPoint = Location;
	LastSoundAt = Now;
	if (RecentNoises.Num() >= 32) RecentNoises.RemoveAt(0);
	RecentNoises.Emplace(Now, Location);
	// Preserve a search fallback without interrupting a chase.
	if (Mode == ELomDogMode::Pursue || Mode == ELomDogMode::Intercept || Mode == ELomDogMode::Track) return;
	QuietAt = Now + QuietSeconds;
	if (Audibility > 0. && ULomAIIdentity::IsPlayerTarget(Source) && IsLiveContact(Source))
		ReportPlayerNoise(Source, FMath::Min(Audibility, 1.));
	if (Mode == ELomDogMode::Calm)
	{
		Sounds.RemoveAll([&](double At){ return Now - At > SoundWindow; });
		Sounds.Add(Now);
		if (Sounds.Num() < 3) return;
		Sounds.Reset();
	}
	if (Mode != ELomDogMode::Boundary) RecordSearch(Location, false);
}

void ALomDogAIController::Provoke(AActor* Source, FVector Location, bool bThrown)
{
	if (IsAIBlocked() || !Dog || Source == Dog || !HasAuthority() || Mode == ELomDogMode::Retreat) return;
	QuietAt = GetWorld()->GetTimeSeconds() + QuietSeconds;
	if (Mode == ELomDogMode::Maul && bThrown && IsHolding())
	{
		CancelBite();
		Target.Reset();
		ULomEscapeLibrary::SetEscapeThreat(this, Location);
		Signal(TEXT("Jelly.AI.Dog.HitDuringHold"));
	}
	else if (!Committed() && Mode != ELomDogMode::Pursue && Mode != ELomDogMode::Intercept)
		RecordSearch(Location, false);
}

void ALomDogAIController::OnControlChanged(bool bNowBlocked)
{
	if (!Dog) return;
	if (bNowBlocked)
	{
		CancelBite();
		Target.Reset();
		LostTrail.Reset();
		Sounds.Reset();
	}
	else QuietAt = GetWorld()->GetTimeSeconds() + QuietSeconds;
}

void ALomDogAIController::CollectBids(int32 Index, TArray<APawn*>& Players, TArray<FLomDogBid>& Bids) const
{
	if (IsAIBlocked() || !Dog || Mode == ELomDogMode::Retreat || Mode == ELomDogMode::Calm || Mode == ELomDogMode::Boundary) return;
	if (Committed())
	{
		if (Target.IsValid()) Bids.Add({Index, Players.AddUnique(Target.Get()), 0., true});
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	const int32 Before = Bids.Num();
	for (const auto& Pair : Contacts)
	{
		APawn* Player = Pair.Key.Get();
		const auto& M = Pair.Value;
		if (!IsLiveContact(Player) || !ULomAIIdentity::IsPlayerTarget(Player) || !M.bVisible || M.IgnoreUntil > Now || Now - M.VisibleSince < Confirmation) continue;
		const double Score = AggroScore(Player) - FVector::Dist2D(Dog->GetActorLocation(), M.LastPoint) * 0.01;
		Bids.Add({Index, Players.AddUnique(Player), Score, false});
	}
	if (!Target.IsValid() && RotateTarget(Consecutive, Bids.Num() - Before))
		Bids.RemoveAll([&](const FLomDogBid& B){ return B.Dog == Index && Players[B.Player] == PreviousChoice.Get(); });
}

bool ALomDogAIController::Outdoors(const AActor* Subject) const
{
	const APawn* Player = Cast<APawn>(Subject);
	auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!Dog || !Player || !Nav) return false;
	const auto* Data = Nav->GetNavDataForProps(Dog->GetNavAgentPropertiesRef(), Dog->GetNavAgentLocation());
	if (!Data) return false;
	const FVector Feet = Player->GetNavAgentLocation();
	FNavLocation Result;
	return Nav->ProjectPointToNavigation(Feet, Result, FVector(16.,16.,140.), Data,
		UNavigationQueryFilter::GetQueryFilter(*Data, this, ULomOutdoorAnimalFilter::StaticClass())) &&
		FVector::Dist2D(Feet, Result.Location) <= 16.;
}

bool ALomDogAIController::CanHold(const AActor* Subject) const
{
	return Subject && Subject == Target.Get() && IsLiveContact(Subject) &&
		ULomAIIdentity::IsPlayerTarget(Target.Get()) && Outdoors(Subject) && Dog->GetDistanceTo(Subject) < 300.f && LineOfSightTo(Subject);
}

void ALomDogAIController::RecordDamage()
{
	DamageDeadline = GetWorld()->GetTimeSeconds() + FMath::Max(0.5f, NoDamageSeconds);
}

bool ALomDogAIController::AtPostAlone() const
{
	for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const APawn* P = It->IsValid() ? It->Get()->GetPawn() : nullptr;
		if (IsLiveContact(P) && FVector::Dist2D(PatrolCenter(), P->GetActorLocation()) <= PatrolRadius())
			return false;
	}
	return true;
}

void ALomDogAIController::GatherCover()
{
	// Placed cover and explicit search points can coexist.
	for (const auto& Point : Dog->HidingPlaces) if (IsValid(Point)) Cover.AddUnique(Point.Get());
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		if (It->ActorHasTag(TEXT("HidingPlace")) || It->ActorHasTag(TEXT("DogCover"))) Cover.AddUnique(*It);
	}
}

void ALomDogAIController::UpdateContacts(double Now)
{
	for (auto It = Contacts.CreateIterator(); It; ++It)
	{
		APawn* P = It.Key().Get();
		auto& M = It.Value();
		if (!IsLiveContact(P) || !ULomAIIdentity::IsPlayerTarget(P)) { It.RemoveCurrent(); continue; }
		if (!M.bVisible) continue;
		M.LastPoint = P->GetNavAgentLocation();
		M.LastSeen = Now;
		if (M.Trail.IsEmpty() || FVector::Dist2D(M.Trail.Last(), M.LastPoint) > 135.)
		{
			if (M.Trail.Num() >= 4) M.Trail.RemoveAt(0);
			M.Trail.Add(M.LastPoint);
		}
	}
}

bool ALomDogAIController::IsInGrabRange() const
{
	return Target.IsValid() && Dog->GetDistanceTo(Target.Get()) <= GrabRange && CanHold(Target.Get());
}

void ALomDogAIController::CancelBite()
{
	if (ObservedHealth.IsValid()) ObservedHealth->OnHealthChanged.Remove(HealthChanged);
	ObservedHealth.Reset();
	HealthChanged.Reset();
	if (!IsValid(Dog)) return;
	const FGameplayTagContainer BiteTags(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Ability.Bite")));
	Dog->GetAbilitySystemComponent()->CancelAbilities(&BiteTags);
}

bool ALomDogAIController::IsHolding() const
{
	if (!Target.IsValid() || !CanHold(Target.Get())) return false;
	const auto* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Target.Get());
	return ASC && ASC->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.BiteHeld"))) &&
		Dog->GetAbilitySystemComponent()->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Ability.Bite")));
}

void ALomDogAIController::ClearTarget()
{
	DamageDeadline = 0.;
	Target.Reset();
	LostTrail.Reset();
	QuietAt = GetWorld()->GetTimeSeconds() + QuietSeconds;
	Signal(TEXT("Jelly.AI.Dog.AreaClear"));
}

void ALomDogAIController::AssignTarget(APawn* Selected, int32 Rank)
{
	Position = Rank;
	QuietAt = GetWorld()->GetTimeSeconds() + QuietSeconds;
	if (Target.Get() == Selected) return;
	const bool bNewTarget = PreviousChoice.Get() != Selected || DamageDeadline <= 0.;
	Consecutive = PreviousChoice.Get() == Selected ? Consecutive + 1 : 1;
	Target = PreviousChoice = Selected;
	if (bNewTarget) RecordDamage();
}

void ALomDogAIController::RecordSearch(const FVector& Location, bool bTrack)
{
	LostTrail.Reset();
	if (bTrack)
	{
		if (const auto* Memory = Contacts.Find(Target)) LostTrail = Memory->Trail;
	}
	Target.Reset();
	SearchOrigin = Location;
	++SearchRevision;
	if (bTrack) Signal(TEXT("Jelly.AI.Dog.TrailLost"));
	else if (Mode != ELomDogMode::Investigate) Signal(TEXT("Jelly.AI.Dog.NoiseLocated"));
}

void ALomDogAIController::RecordBoundary(const FVector& Location)
{
	if (auto* M = Contacts.Find(Target)) M->IgnoreUntil = GetWorld()->GetTimeSeconds() + BoundarySeconds + SearchSeconds;
	Target.Reset();
	SearchOrigin = Location;
	Signal(TEXT("Jelly.AI.Dog.PathBlocked"));
}
