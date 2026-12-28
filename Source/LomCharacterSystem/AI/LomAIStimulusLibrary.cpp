#include "AI/LomAIStimulusLibrary.h"
#include "AI/LomAICharacter.h"
#include "AI/LomAIController.h"
#include "AI/LomAIIdentity.h"
#include "AI/LomAIVoiceComponent.h"
#include "Abilities/GameplayAbility.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Telekinesis/LomTelekinesisComponent.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Components/PrimitiveComponent.h"

float FLomAnimalConcern::Contribution(float Proximity, bool bMoving, bool bSprinting, bool bCarrying,
	bool bRevealed, float Seconds) const
{
	const float Speed = bMoving ? (bSprinting ? SprintMultiplier : 1.f) / FMath::Max(.1f, WalkSeconds) : 0.f;
	const float Rate = Speed + (bCarrying ? CarryPerSecond : 0.f);
	return Rate * FMath::Max(0.f, Seconds) * (1.f + FMath::Clamp(Proximity, 0.f, 1.f)) +
		(bRevealed ? RevealBoost : 0.f);
}

bool FLomAnimalConcern::Advance(float Gain, bool bOccupied, float Seconds)
{
	const float Previous = Level;
	const float Cooling = bOccupied ? 0.f : FMath::Max(0.f, Seconds) / FMath::Max(.1f, CooldownSeconds);
	Level = FMath::Clamp(Level + Gain - Cooling, 0.f, 1.f);
	return Previous < 1.f && Level >= 1.f;
}

void FLomAnimalConcern::Reset()
{
	if (auto* Animal = Cast<ALomAICharacter>(Observer.Get()))
		if (Animal->Voice) Animal->Voice->SetConcern(0.f);
	Observer.Reset();
	HiddenInRange.Reset();
	LastItem.Reset();
	LastItemAt = -DBL_MAX;
	PendingThrows = 0.f;
	Level = 0.f;
	LastSample = -1.;
}

void ULomAIStimulusLibrary::ResetAnimalConcern(FLomAnimalConcern& Concern)
{
	Concern.Reset();
}

bool ULomAIStimulusLibrary::IsInvisibleTo(AActor* Observer, AActor* Target)
{
	if (const auto* Controller = Cast<AController>(Observer)) Observer = Controller->GetPawn();
	auto* ASC = IsValid(Target) ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Target) : nullptr;
	static const auto Invisible = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Ability.Invisible"));
	static const auto Cue = FGameplayTag::RequestGameplayTag(TEXT("GameplayCue.Invisible"));
	if (!ASC || (!ASC->HasMatchingGameplayTag(Invisible) && !ASC->HasMatchingGameplayTag(Cue))) return false;
	if (!ULomAIIdentity::IsFarmPredator(Observer)) return true;

	// Base invisibility is ineffective against dogs and cats. The grant owns the upgrade level.
	static const auto Input = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Input.Invise"));
	for (const auto& Spec : ASC->GetActivatableAbilities())
		if (Spec.Level >= 2 && (Spec.GetDynamicSpecSourceTags().HasTagExact(Input) ||
			(Spec.Ability && Spec.Ability->GetAssetTags().HasTagExact(Invisible)))) return true;
	return false;
}

namespace
{
	float ConcernRange(const FLomAnimalConcern& Concern, const ALomAIController& AI)
	{
		return Concern.Radius > 0.f ? Concern.Radius : AI.GetGuardRadius();
	}
}

void ULomAIStimulusLibrary::ReportAnimalThrow(FLomAnimalConcern& Concern, AActor* Item, FVector Location)
{
	APawn* Animal = Concern.Observer.Get();
	auto* AI = Animal ? Cast<ALomAIController>(Animal->GetController()) : nullptr;
	if (!AI || !AI->HasAuthority() || AI->IsAIBlocked() || !IsValid(Item) || Item->IsA<APawn>()) return;
	if (FVector::DistSquared(Animal->GetActorLocation(), Location) > FMath::Square(ConcernRange(Concern, *AI))) return;
	auto* Thrower = Item->GetInstigator();
	if (ULomAIIdentity::IsHumanNPC(Thrower) || IsInvisibleTo(Animal, Thrower)) return;
	const double Now = AI->GetWorld()->GetTimeSeconds();
	if (Concern.LastItem.Get() == Item && Now - Concern.LastItemAt < .35) return;
	Concern.LastItemAt = Now;
	Concern.LastItem = Item;
	Concern.ItemLocation = Location;
	Concern.PendingThrows += Concern.ThrowBoost;
}

bool ULomAIStimulusLibrary::UpdateAnimalConcern(AActor* Observer, FLomAnimalConcern& Concern,
	AActor*& Source, FVector& Location, bool& bOccupied)
{
	Source = nullptr;
	Location = FVector::ZeroVector;
	bOccupied = false;
	if (const auto* Controller = Cast<AController>(Observer)) Observer = Controller->GetPawn();
	auto* Animal = Cast<ALomAICharacter>(Observer);
	auto* AI = IsValid(Animal) ? Cast<ALomAIController>(Animal->GetController()) : nullptr;
	if (!AI || !AI->HasAuthority() || AI->GetPawn() != Animal || AI->IsAIBlocked())
	{
		Concern.Reset();
		return false;
	}
	const float Radius = ConcernRange(Concern, *AI);
	if (Radius <= 0.f) return false;
	auto* World = Animal->GetWorld();
	const double Now = World->GetTimeSeconds();
	if (Concern.Observer.Get() != Animal)
	{
		Concern.Reset();
		Concern.Observer = Animal;
		Concern.LastSample = Now;
	}
	const float Seconds = FMath::Clamp(float(Now - Concern.LastSample), 0.f, .5f);
	Concern.LastSample = Now;
	float Total = Concern.PendingThrows;
	Concern.PendingThrows = 0.f;
	float Strongest = Total;
	if (Total > 0.f)
	{
		Source = Concern.LastItem.Get();
		Location = Concern.ItemLocation;
	}
	static const auto Dead = FGameplayTag::RequestGameplayTag(TEXT("Character.Dead"));
	static const auto Sprint = FGameplayTag::RequestGameplayTag(TEXT("GameplayCue.Sprint"));
	static const auto Carry = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Ability.Telekinetic"));
	TSet<TWeakObjectPtr<APawn>> Hidden;
	// Proximity is independent of Sight. Iterate player controllers, never the whole actor population.
	for (auto It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APawn* P = It->IsValid() ? It->Get()->GetPawn() : nullptr;
		if (!CanTrackTarget(Animal, P) || !ULomAIIdentity::IsPlayerTarget(P)) continue;
		const float Distance = Animal->GetDistanceTo(P);
		if (Distance > Radius) continue;
		auto* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(P);
		if (ASC && ASC->HasMatchingGameplayTag(Dead)) continue;
		if (IsInvisibleTo(Animal, P))
		{
			Hidden.Add(P);
			continue;
		}
		bOccupied = true;
		const auto* TK = P->FindComponentByClass<ULomTelekinesisComponent>();
		const bool bCarry = (TK && TK->HasServerGrip()) || (ASC && ASC->HasMatchingGameplayTag(Carry));
		const float Gain = Concern.Contribution(1.f - Distance / Radius, P->GetVelocity().SizeSquared2D() > 100.,
			ASC && ASC->HasMatchingGameplayTag(Sprint), bCarry, Concern.HiddenInRange.Contains(P), Seconds);
		Total += Gain;
		if (Gain > Strongest)
		{
			Strongest = Gain;
			Source = P;
			Location = P->GetActorLocation();
		}
	}
	Concern.HiddenInRange = MoveTemp(Hidden);
	const bool bThreshold = Concern.Advance(Total, bOccupied || !Concern.HiddenInRange.IsEmpty() || Total > 0.f, Seconds);
	if (Animal->Voice) Animal->Voice->SetConcern(Concern.Level);
	return bThreshold;
}

bool ULomAIStimulusLibrary::MeetsImpactSpeed(double Speed, double Impulse, double Mass, double Threshold)
{
	const double ImpactSpeed = FMath::Max(Speed, Impulse / FMath::Max(0.1, Mass));
	return ImpactSpeed > 0. && ImpactSpeed >= Threshold;
}

bool ULomAIStimulusLibrary::IsThrownImpact(AActor* Other, UPrimitiveComponent* Part, FVector Impulse, float MinimumSpeed)
{
	if (!IsValid(Other) || Other->IsA<APawn>() || !IsValid(Part) || !Part->IsSimulatingPhysics()) return false;
	return MeetsImpactSpeed(Part->GetPhysicsLinearVelocity().Size(), Impulse.Size(), Part->GetMass(), MinimumSpeed);
}

bool ULomAIStimulusLibrary::IsGadgetAction(FGameplayTag Channel)
{
	static const FGameplayTagContainer Actions = []()
	{
		FGameplayTagContainer Tags;
		for (const TCHAR* Name : {TEXT("Jelly.Message.Action.SnapHit"), TEXT("Jelly.Message.Action.DNASucked"),
			TEXT("Jelly.Message.Action.TKGrab"), TEXT("Jelly.Message.Action.ItemScanned")})
			Tags.AddTag(FGameplayTag::RequestGameplayTag(FName(Name)));
		return Tags;
	}();
	return Channel.MatchesAny(Actions);
}

bool ULomAIStimulusLibrary::CanTrackTarget(const AActor* Observer, const AActor* Target)
{
	return IsValid(Observer) && IsValid(Target) && Observer != Target && !Target->IsActorBeingDestroyed();
}

double ULomAIStimulusLibrary::VisibleAggroRate(AActor* Observer, AActor* Target, double Radius,
	double DistanceWeight, double LookWeight, double SprintWeight, double TelekinesisWeight)
{
	if (!CanTrackTarget(Observer, Target)) return 0.;
	const FVector Delta = Target->GetActorLocation() - Observer->GetActorLocation();
	double Rate = Radius > 0. ? DistanceWeight * FMath::Clamp(1. - Delta.Size() / Radius, 0., 1.) : 0.;
	if (FVector::DotProduct(Observer->GetActorForwardVector(), Delta.GetSafeNormal()) > .6) Rate += LookWeight;
	const auto* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Target);
	// GA_J_Sprint grants this cue for the lifetime of GE_J_Sprint.
	static const FGameplayTag Sprint = FGameplayTag::RequestGameplayTag(TEXT("GameplayCue.Sprint"));
	if (ASC && ASC->HasMatchingGameplayTag(Sprint) && Target->GetVelocity().SizeSquared2D() > FMath::Square(10.))
		Rate += SprintWeight;
	if (ASC && ASC->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Ability.Telekinetic"))))
		Rate += TelekinesisWeight;
	return Rate;
}
