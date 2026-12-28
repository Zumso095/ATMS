#include "AI/LomHunterCombatComponent.h"
#include "AI/LomAIIdentity.h"
#include "AI/LomAIStimulusLibrary.h"
#include "AIController.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StateTreeAIComponent.h"
#include "Engine/World.h"
#include "FMODAudioComponent.h"
#include "FMODBlueprintStatics.h"
#include "FMODEvent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "NativeGameplayTags.h"
#include "Net/UnrealNetwork.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "StateTreeEvents.h"
#include "Telekinesis/LomTKPickupAdapter.h"
#include "TimerManager.h"

namespace LomHunter
{
	UE_DEFINE_GAMEPLAY_TAG_STATIC(ThrownItem, "Jelly.Message.Item.PlayerThrow");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Alert, "Jelly.AI.Hunter.Alert");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Full, "Jelly.AI.Hunter.Full");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Spotted, "Jelly.AI.Hunter.Spotted");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Noise, "Jelly.AI.Hunter.Noise");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Trap, "Jelly.AI.Hunter.Trap");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Rack, "Jelly.AI.SmartObjects.WeaponRack");

	static ULomHunterCombatComponent* Combat(AActor* Actor)
	{
		if (auto* AI = Cast<AController>(Actor)) Actor = AI->GetPawn();
		return IsValid(Actor) ? Actor->FindComponentByClass<ULomHunterCombatComponent>() : nullptr;
	}

	// Existing Blueprint members, kept on the original character and sensory filter.
	static UObject* Object(UObject* On, FName Name)
	{
		auto* Field = On ? FindFProperty<FObjectPropertyBase>(On->GetClass(), Name) : nullptr;
		return Field ? Field->GetObjectPropertyValue_InContainer(On) : nullptr;
	}

	static AController* Controller(AActor* Actor)
	{
		auto* Pawn = Cast<APawn>(Actor);
		return Pawn ? Pawn->GetController() : nullptr;
	}
}

void ULomThrowSignals::ReportPlayerThrow(AActor* Source, AActor* Item, FVector Direction)
{
	if (!IsValid(Source) || !Source->HasAuthority() || !IsValid(Item) || !UGameplayMessageSubsystem::HasInstance(Source)) return;
	const auto* Pawn = Cast<APawn>(Source);
	if (!Pawn || !Pawn->IsPlayerControlled()) return;
	FLomPlayerThrow Info;
	Info.Item = Item;
	Info.Source = Source;
	Info.Direction = Direction.IsNearlyZero() ? Pawn->GetBaseAimRotation().Vector() : Direction.GetSafeNormal();
	UGameplayMessageSubsystem::Get(Source).BroadcastMessage(LomHunter::ThrownItem, Info);
}

float FLomHunterStagger::Gain(float Kg, ELomHitZone Zone, int32 Hits, int32 Count, float Difficulty)
{
	if (Zone == ELomHitZone::Lower) return 0;
	const float Mass = FMath::Clamp(.5f * Kg, .1f, 3.f);
	const float Resistance = FMath::Clamp(1.f - .1f * Hits, .6f, 1.f);
	const float Repeat = 1.f / (1.f + .2f * FMath::Min(Count, 5));
	return FMath::Clamp(10.f * Mass * (Zone == ELomHitZone::Head ? 1.5f : 1.f) * Resistance * Repeat * Difficulty, 0.f, 40.f);
}

float FLomHunterStagger::Deflection(float Kg)
{
	return FMath::Clamp(20.f * FMath::Sqrt(FMath::Clamp(Kg * .5f, .2f, 2.f)), 5.f, 60.f);
}

void FLomHunterStagger::Advance(double Now)
{
	if (Now - LastRage >= 60.) Rages = 0;
	if (Now > DecayFrom && Value < 100)
	{
		Value = FMath::Max(0.f, Value - float(15. * (Now - DecayFrom)));
		DecayFrom = Now;
	}
}

bool FLomHunterStagger::Accept(double Now, float Kg, ELomHitZone Zone, float Difficulty, bool bProtected)
{
	Advance(Now);
	DecayFrom = Now + 3;
	if (Now < NextImpact || bProtected || Now < LockoutUntil || Zone == ELomHitZone::Lower) return false;
	NextImpact = Now + .2;
	Recent.RemoveAll([Now](double When) { return Now - When >= 4.; });
	Value = FMath::Min(100.f, Value + Gain(Kg, Zone, Recent.Num(), Rages, Difficulty));
	Recent.Add(Now);
	return true;
}

void FLomHunterStagger::EndRage(double Now)
{
	Value = 0;
	LastRage = Now;
	LockoutUntil = Now + 10;
	Rages = FMath::Min(5, Rages + 1);
}

ULomHunterCombatComponent::ULomHunterCombatComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void ULomHunterCombatComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ULomHunterCombatComponent, bCover);
	DOREPLIFETIME(ULomHunterCombatComponent, bRaging);
	DOREPLIFETIME(ULomHunterCombatComponent, Intensity);
	DOREPLIFETIME(ULomHunterCombatComponent, Listeners);
}

void ULomHunterCombatComponent::BeginPlay()
{
	Super::BeginPlay();
	auto* Character = Cast<ACharacter>(GetOwner());
	if (!Character) return;
	Home = Character->GetActorLocation();
	Shotgun = Cast<UPrimitiveComponent>(LomHunter::Object(Character, TEXT("Shotgun")));
	if (!Character->HasAuthority()) return;
	if (UGameplayMessageSubsystem::HasInstance(this))
		ThrowHandle = UGameplayMessageSubsystem::Get(this).RegisterListener(LomHunter::ThrownItem, this, &ThisClass::Thrown);
	auto Probe = [this](UPrimitiveComponent* Part)
	{
		if (!Part) return;
		Part->SetCollisionEnabled(ECollisionEnabled::QueryAndProbe);
		Part->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Block);
		Part->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
		Part->SetNotifyRigidBodyCollision(true);
		Part->OnComponentHit.AddUniqueDynamic(this, &ThisClass::Contact);
	};
	if (auto* Mesh = Character->GetMesh(); Mesh && Mesh->GetPhysicsAsset())
	{
		Mesh->SetCollisionObjectType(ECC_WorldDynamic);
		Probe(Mesh);
		Mesh->SetNotifyRigidBodyCollisionBelow(true, NAME_None, true);
	}
	Probe(Shotgun.Get());
	auto* Capsule = Character->GetCapsuleComponent();
	Capsule->SetNotifyRigidBodyCollision(true);
	Capsule->OnComponentHit.AddUniqueDynamic(this, &ThisClass::Contact);
}

void ULomHunterCombatComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	ThrowHandle.Unregister();
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(FlushTimer);
	if (IsValid(Music)) Music->Stop();
	if (IsValid(Steam)) Steam->Deactivate();
	if (auto* C = Cast<ACharacter>(GetOwner()))
	{
		for (auto* Part : {static_cast<UPrimitiveComponent*>(C->GetCapsuleComponent()), static_cast<UPrimitiveComponent*>(C->GetMesh()), Shotgun.Get()})
			if (Part) Part->OnComponentHit.RemoveDynamic(this, &ThisClass::Contact);
	}
	Super::EndPlay(Reason);
}

void ULomHunterCombatComponent::Thrown(FGameplayTag, const FLomPlayerThrow& Message)
{
	AActor* Item = Message.Item;
	if (!IsValid(Item) || !IsValid(Message.Source) || Item->GetWorld() != GetWorld()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	const FVector Start = Item->GetActorLocation();
	const FVector Delta = GetOwner()->GetActorLocation() - Start;
	auto& Flight = Flights.FindOrAdd(Item);
	if (Flight.At == Now && Flight.At > 0) return; // Shared throw completions.
	Flight = { Start, Message.Source->GetActorLocation(), Message.Direction, Start, Now, float(Item->GetVelocity().Size()) };
	if (Delta.Dot(Message.Direction) > 0 && FVector::CrossProduct(Delta, Message.Direction).Size() < 130.)
	{
		Meter.Advance(Now);
		Meter.DecayFrom = Now + 3;
	}
}

void ULomHunterCombatComponent::Contact(UPrimitiveComponent* Body, AActor* Item, UPrimitiveComponent* Part,
	FVector Impulse, const FHitResult& Hit)
{
	const FFlight* Flight = Flights.Find(Item);
	auto* Character = Cast<ACharacter>(GetOwner());
	if (!Flight || !Character || !IsValid(Part) || !Part->IsSimulatingPhysics() || !ULomTKPickupLibrary::IsLoosePickup(Item)) return;
	if (Flight->Speed < 400 && !ULomAIStimulusLibrary::IsThrownImpact(Item, Part, Impulse, 400)) return;
	const bool bGun = Body == Shotgun.Get();
	if (bGun && !IsArmed()) return;

	// The movement capsule is wider than the body. Require a hit on the actual physics asset.
	auto* Mesh = Character->GetMesh();
	FName Bone = Hit.MyBoneName;
	FVector Point = Hit.ImpactPoint;
	if (Body == Character->GetCapsuleComponent())
	{
		FHitResult Exact;
		const float Radius = FMath::Clamp(float(Part->Bounds.SphereRadius), 2.f, 40.f);
		const FVector Start = Point - Flight->Direction * (Radius + 5);
		if (!Mesh->SweepComponent(Exact, Start, Point + Flight->Direction * 90., FQuat::Identity,
			FCollisionShape::MakeSphere(Radius), false)) return;
		Point = Exact.ImpactPoint;
		Bone = Exact.BoneName;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(HunterImpact), false, Character);
	Params.AddIgnoredActor(Item);
	if (GetWorld()->LineTraceTestByChannel(Flight->Previous, Point, ECC_WorldStatic, Params)) return;
	const FString Name = Bone.ToString();
	const bool bHand = bGun || Name.Contains(TEXT("hand")) || Name.Contains(TEXT("arm")) || Name.Contains(TEXT("finger"));
	const ELomHitZone Zone = bHand ? ELomHitZone::Weapon : Name.Contains(TEXT("head")) ? ELomHitZone::Head :
		Point.Z < Mesh->GetSocketLocation(TEXT("pelvis")).Z ? ELomHitZone::Lower : ELomHitZone::Body;
	const float Kg = Part->GetMass();
	const double Now = GetWorld()->GetTimeSeconds();
	const FVector Direction = Flight->Direction;
	if (Kg > Pending.Kg) Pending = {Kg, Zone, Direction, Flight->Source, Now};
	Flights.Remove(Item);
	React(Direction, FMath::Clamp(.45f + Kg * .15f, .45f, 1.35f), false);
	if (!FlushTimer.IsValid())
		FlushTimer = GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ThisClass::ResolveImpact);
}

void ULomHunterCombatComponent::ResolveImpact()
{
	FlushTimer.Invalidate();
	const FImpact Hit = Pending;
	Pending = {};
	LastSource = Hit.Source;
	LastAlert = Hit.At;
	const bool bCounted = Meter.Accept(Hit.At, Hit.Kg, Hit.Zone, GlobalMult, bCover || bRaging || Ready());
	if (bCounted && Hit.Zone == ELomHitZone::Weapon && Hit.At >= DeflectStart && Hit.At <= DeflectEnd &&
		Hit.At >= Meter.NextDeflect && Offset == 0 && LockedTarget.IsValid())
	{
		Offset = (FMath::RandBool() ? 1.f : -1.f) * Meter.Deflection(Hit.Kg);
		Meter.NextDeflect = Hit.At + 1.5;
		bFastNext = true;
		React(GetOwner()->GetActorRightVector() * FMath::Sign(Offset), 1.55f, true);
	}
	if (bCounted && Ready()) Signal(TEXT("Jelly.AI.Hunter.Full"));
	else if (!bCover && !bRaging) Signal(TEXT("Jelly.AI.Hunter.Alert"));
}

void ULomHunterCombatComponent::Signal(FName Event) const
{
	if (auto* AI = LomHunter::Controller(GetOwner()))
		if (auto* Tree = AI->FindComponentByClass<UStateTreeAIComponent>())
			Tree->SendStateTreeEvent(FStateTreeEvent(FGameplayTag::RequestGameplayTag(Event)));
}

void ULomHunterCombatComponent::ReportSight(AController* Observer, AActor* Player, bool bSeen)
{
	auto* C = LomHunter::Combat(Observer);
	if (!C || !Observer->HasAuthority() || !IsValid(Player)) return;
	if (!bSeen) { C->Seen.Remove(Player); return; }
	if (!ULomAIIdentity::IsPlayerTarget(Player)) return;
	C->Seen.AddUnique(Player);
	C->LastAlert = C->GetWorld()->GetTimeSeconds();
	if (C->bPlacing) C->Signal(TEXT("Jelly.AI.Hunter.Spotted"));
}

TArray<AActor*> ULomHunterCombatComponent::Visible() const
{
	TArray<AActor*> Result;
	auto* AI = LomHunter::Controller(GetOwner());
	if (AI)
		for (const auto& Weak : Seen)
			if (auto* P = Cast<APawn>(Weak.Get()); P && P->IsPlayerControlled() &&
				!ULomAIStimulusLibrary::IsInvisibleTo(GetOwner(), P) && AI->LineOfSightTo(P))
				Result.Add(P);
	return Result;
}

bool ULomHunterCombatComponent::PlayerInZone() const
{
	for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const APawn* Player = It->IsValid() ? It->Get()->GetPawn() : nullptr;
		if (IsValid(Player) && ULomAIIdentity::IsPlayerTarget(Player) &&
			FVector::DistSquared(Home, Player->GetActorLocation()) <= FMath::Square(WorkZoneRadius)) return true;
	}
	return false;
}

void ULomHunterCombatComponent::Heard(AController* Observer, FVector Point, float Priority)
{
	auto* C = LomHunter::Combat(Observer);
	if (!C || !Observer->HasAuthority()) return;
	const double Now = C->GetWorld()->GetTimeSeconds();
	if (C->bFighting && Now - C->LastNoise < 10 &&
		FVector::DistSquared(Point, C->GetOwner()->GetActorLocation()) > FVector::DistSquared(C->NoisePoint, C->GetOwner()->GetActorLocation())) return;
	if (C->bPlacing && Priority < C->NoiseScore && Now - C->LastNoise < 10) return;
	C->LastNoise = Now;
	C->NoiseScore = Priority;
	C->NoisePoint = Point;
	if (C->bFighting) return;
	C->LastAlert = Now;
	if (C->bWorking && ++C->Noises >= 3) C->Signal(TEXT("Jelly.AI.Hunter.Alert"));
}

void ULomHunterCombatComponent::ReplayNoise()
{
	if (GetWorld()->GetTimeSeconds() - LastNoise < 10 && NoiseScore >= 0)
		Signal(TEXT("Jelly.AI.Hunter.Noise"));
	NoiseScore = -1;
}

void ULomHunterCombatComponent::SetSenses(float AngleScale, float HearingScale, bool bInstant)
{
	auto* AI = LomHunter::Controller(GetOwner());
	auto* Sensor = LomHunter::Object(AI, TEXT("BP_SensoryFilterComponent"));
	if (!Sensor) return;
	const bool bNew = SensorOwner.Get() != AI;
	if (bNew && SensorOwner.IsValid()) Seen.Reset();
	SensorOwner = AI;
	auto Set = [Sensor, bNew](FName Name, double& Base, float Factor)
	{
		if (auto* P = FindFProperty<FDoubleProperty>(Sensor->GetClass(), Name))
		{
			if (bNew) Base = P->GetPropertyValue_InContainer(Sensor);
			P->SetPropertyValue_InContainer(Sensor, Base * Factor);
		}
		else if (auto* Single = FindFProperty<FFloatProperty>(Sensor->GetClass(), Name))
		{
			if (bNew) Base = Single->GetPropertyValue_InContainer(Sensor);
			Single->SetPropertyValue_InContainer(Sensor, float(Base * Factor));
		}
	};
	if (auto* Disabled = FindFProperty<FBoolProperty>(Sensor->GetClass(), TEXT("bDisableSight")))
		Disabled->SetPropertyValue_InContainer(Sensor, AngleScale == 0);
	Set(TEXT("CurrentSightAngle"), BaseAngle, AngleScale);
	Set(TEXT("CurrentHearingRadius"), BaseHearing, HearingScale);
	Set(TEXT("HearingGain"), BaseGain, AngleScale == 0 ? 1.25f : HearingScale);
	double Seconds = 1;
	Set(TEXT("SightConfirmSeconds"), Seconds, bInstant ? 0.f : 1.001f);
	Seconds = 1;
	Set(TEXT("NearConfirmSeconds"), Seconds, bInstant ? 0.f : 1.001f);
}

void ULomHunterCombatComponent::Equip(bool bArmed)
{
	if (IsArmed() == bArmed) return;
	if (auto* Function = GetOwner()->FindFunction(TEXT("SetWithWeapon")))
	{
		struct { bool bWithWeapon; } Params{bArmed};
		if (Function->ParmsSize == sizeof(Params)) GetOwner()->ProcessEvent(Function, &Params);
	}
}

bool ULomHunterCombatComponent::IsArmed() const
{
	auto* Flag = FindFProperty<FBoolProperty>(GetOwner()->GetClass(), TEXT("bWithWeapon"));
	return Flag && Flag->GetPropertyValue_InContainer(GetOwner());
}

AActor* ULomHunterCombatComponent::LookTarget() const
{
	return Cast<AActor>(LomHunter::Object(LomHunter::Object(GetOwner(), TEXT("BP_J_AIComponents")), TEXT("LookAtTarget")));
}

void ULomHunterCombatComponent::SetLookTarget(AActor* Target)
{
	if (UObject* AI = LomHunter::Object(GetOwner(), TEXT("BP_J_AIComponents")))
		if (auto* Field = FindFProperty<FObjectPropertyBase>(AI->GetClass(), TEXT("LookAtTarget")))
			if (!Target || Target->IsA(Field->PropertyClass)) Field->SetObjectPropertyValue_InContainer(AI, Target);
}

void ULomHunterCombatComponent::SetCover(bool bOn)
{
	bCover = bOn;
	Meter.Value = 0;
	if (bOn) { ClearAim(); Equip(true); }
}

void ULomHunterCombatComponent::SetRage(bool bOn)
{
	if (bRaging && !bOn) Meter.EndRage(GetWorld()->GetTimeSeconds());
	bRaging = bOn;
	Meter.Value = 0;
	ClearAim();
}

void ULomHunterCombatComponent::BeginAim(AActor* Target, double Now, float Duration)
{
	LockedTarget = Target;
	DeflectEnd = Now + Duration;
	DeflectStart = FMath::Max(Now, DeflectEnd - .35);
	LockedUntil = DeflectEnd + .4;
	Offset = 0;
}

void ULomHunterCombatComponent::ClearAim()
{
	LockedTarget.Reset();
	Offset = 0;
	DeflectStart = DeflectEnd = LockedUntil = 0;
}

void ULomHunterCombatComponent::FireStarted(AActor* Shooter)
{
	auto* C = LomHunter::Combat(Shooter);
	if (!C) return;
	if (C->Pending.Kg > 0) { C->GetWorld()->GetTimerManager().ClearTimer(C->FlushTimer); C->ResolveImpact(); }
	C->DeflectEnd = 0;
	C->LockedUntil = C->GetWorld()->GetTimeSeconds() + .25;
}

void ULomHunterCombatComponent::DamageDealt(AActor* Shooter, AActor* Victim)
{
	if (auto* C = LomHunter::Combat(Shooter); C && ULomAIIdentity::IsPlayerTarget(Victim))
		C->LastDamage = C->GetWorld()->GetTimeSeconds();
}

bool ULomHunterCombatComponent::HasHunterCombat(AActor* Actor)
{
	return LomHunter::Combat(Actor) != nullptr;
}

FVector ULomHunterCombatComponent::ShotPoint(AActor* Shooter, AActor* Target)
{
	auto* C = LomHunter::Combat(Shooter);
	if (C && C->LockedTarget.IsValid()) Target = C->LockedTarget.Get();
	if (!IsValid(Target)) return FVector::ZeroVector;
	const FVector Center = Target->GetActorLocation();
	if (!C || C->bRaging) return Center;
	FVector Sum = Center;
	int32 Count = 1;
	for (auto* P : C->Visible())
		if (P != Target && FVector::DistSquared(P->GetActorLocation(), Center) <= FMath::Square(C->GroupRadius))
		{
			Sum += P->GetActorLocation();
			++Count;
		}
	const FVector Muzzle = CastChecked<ACharacter>(Shooter)->GetMesh()->GetSocketLocation(TEXT("shotgun"));
	return Muzzle + (Sum / Count - Muzzle).RotateAngleAxis(C->Offset, FVector::UpVector);
}

void ULomHunterCombatComponent::React_Implementation(FVector_NetQuantizeNormal Direction, float Strength, bool bMiss)
{
	if (GetNetMode() == NM_DedicatedServer) return;
	ReactAt = GetWorld()->GetTimeSeconds();
	Kick = GetOwner()->GetActorTransform().InverseTransformVectorNoScale(Direction) * Strength;
	Voice(bMiss ? Growl : Hurt, Strength, bMiss ? 1.35f : 1.f);
}

FRotator ULomHunterCombatComponent::PoseOffset(APawn* Pawn, int32 Joint)
{
	const auto* C = LomHunter::Combat(Pawn);
	if (!C) return FRotator::ZeroRotator;
	const float T = FMath::Clamp(float((C->GetWorld()->GetTimeSeconds() - C->ReactAt) / .25), 0.f, 1.f);
	const float Pulse = FMath::Sin(PI * T) * (1.f - T) * 1.65f;
	const float Shield = C->CoverAlpha;
	const float Draw = C->DrawAlpha;
	if (Joint == 1) return FRotator(0, -40 * Shield, 66 * Shield);
	if (Joint == 2) return FRotator(0, 87 * Shield, 0);
	if (Joint == 3) return FRotator(-48 * Draw, 25 * Draw, 0);
	if (Joint == 4) return FRotator(0, 0, 18 * Shield - 12 * Pulse);
	return FRotator(-14 * C->Kick.Y * Pulse, 10 * C->Kick.Y * Pulse, 16 * C->Kick.X * Pulse - 12 * Shield);
}

void ULomHunterCombatComponent::Voice(UFMODEvent* Event, float Volume, float Pitch)
{
	if (!Event || GetNetMode() == NM_DedicatedServer) return;
	if (auto* Audio = UFMODBlueprintStatics::PlayEventAttached(Event, GetOwner()->GetRootComponent(), NAME_None,
		FVector::ZeroVector, EAttachLocation::KeepRelativeOffset, true, false, true))
	{
		Audio->Play();
		Audio->SetVolume(Volume);
		Audio->SetPitch(Pitch);
	}
}

void ULomHunterCombatComponent::UpdateEffects()
{
	const double Now = GetWorld()->GetTimeSeconds();
	const float Level = Intensity / 100.f;
	if (Level > 0 && Anger)
	{
		if (!IsValid(Steam)) Steam = UNiagaraFunctionLibrary::SpawnSystemAttached(Anger, GetOwner()->GetRootComponent(),
			NAME_None, FVector(0,0,110), FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, false);
		if (IsValid(Steam))
		{
			if (!Steam->IsActive()) Steam->Activate();
			Steam->SetWorldScale3D(FVector(.09f + Level * .22f));
		}
		if (Now >= NextVoice)
		{
			Voice(Growl, .35f + .65f * Level, 1.f - .3f * Level);
			NextVoice = Now + 6 - 4 * Level;
		}
	}
	else if (IsValid(Steam) && Steam->IsActive()) Steam->Deactivate();
	const bool bListen = Listeners.ContainsByPredicate([](const APawn* P){ return IsValid(P) && P->IsLocallyControlled(); });
	if (bListen && ChaseMusic && !IsValid(Music))
		Music = UFMODBlueprintStatics::PlayEventAttached(ChaseMusic, GetOwner()->GetRootComponent(), NAME_None,
			FVector::ZeroVector, EAttachLocation::KeepRelativeOffset, true, true, true);
	if (!bListen && IsValid(Music)) { Music->Stop(); Music = nullptr; }
}

void ULomHunterCombatComponent::TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Dt, Type, Tick);
	const double Now = GetWorld()->GetTimeSeconds();
	if (GetOwner()->HasAuthority())
	{
		for (auto It = Flights.CreateIterator(); It; ++It)
		{
			auto* Item = It.Key().Get();
			auto& F = It.Value();
			if (!Item || Now - F.At > 4 || !ULomTKPickupLibrary::IsLoosePickup(Item))
			{ It.RemoveCurrent(); continue; }
			const FVector V = Item->GetVelocity();
			if (Now - F.At > .08 && (V.SizeSquared() < 400 * 400 || V.Dot(F.Direction) <= 0))
			{ It.RemoveCurrent(); continue; }
			F.Speed = V.Size();
			F.Previous = Item->GetActorLocation();
		}
		Meter.Advance(Now);
		Intensity = bRaging || bCover ? 100 : FMath::RoundToInt(Meter.Value);
		if (LockedUntil > 0 && Now > LockedUntil) ClearAim();
		if (Now >= NextSight)
		{
			NextSight = Now + .15;
			Seen.RemoveAll([](const auto& Weak){ return !Weak.IsValid(); });
			Listeners.Reset();
			for (auto* P : Visible()) Listeners.Add(CastChecked<APawn>(P));
		}
	}
	if (GetNetMode() == NM_DedicatedServer) return;
	CoverAlpha = FMath::FInterpConstantTo(CoverAlpha, bCover ? 1.f : 0.f, Dt, 6.f);
	DrawAlpha = FMath::Max(0.f, DrawAlpha - Dt * 2.5f);
	if (IsArmed() != bLastArmed) { bLastArmed = !bLastArmed; DrawAlpha = 1; }
	UpdateEffects();
}
