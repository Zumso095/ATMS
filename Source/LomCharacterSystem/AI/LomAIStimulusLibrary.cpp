#include "AI/LomAIStimulusLibrary.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Components/PrimitiveComponent.h"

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
