#include "Telekinesis/LomJellyTKPilot.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Components/InputComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Telekinesis/LomGameplayAbility_Telekinesis.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "UObject/UnrealType.h"

bool ULomJellyTKPilot::IsWorldEnabled(const UWorld* World)
{
	return IsValid(World) && !World->bIsTearingDown
		&& (World->WorldType == EWorldType::PIE || World->WorldType == EWorldType::Game)
		&& !FParse::Param(FCommandLine::Get(), TEXT("JellyTKLegacy"))
		&& !FParse::Param(FCommandLine::Get(), TEXT("JellyTKPilot"));
}

bool ULomJellyTKPilot::HasTargetMode() const
{
	return UsesWorldTargets() ? IsWorldEnabled(GetWorld()) : GetPilotBody() && IsPilotAllowed(GetWorld());
}

bool ULomJellyTKPilot::IsPilotAllowed(const UWorld* World)
{
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
	return false;
#else
	if (!IsValid(World) || World->bIsTearingDown) return false;
	if (World->WorldType == EWorldType::PIE) return true;
#if UE_BUILD_DEVELOPMENT
	static const bool bOptedIn = FParse::Param(FCommandLine::Get(), TEXT("JellyTKPilot"));
	return bOptedIn && World->WorldType == EWorldType::Game;
#else
	return false;
#endif
#endif
}

void ULomJellyTKPilot::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ULomJellyTKPilot, PilotBody);
	DOREPLIFETIME(ULomJellyTKPilot, bWorldInput);
	DOREPLIFETIME_CONDITION(ULomJellyTKPilot, PilotHandle, COND_OwnerOnly);
}

void ULomJellyTKPilot::BeginPlay()
{
	Super::BeginPlay();
	if (IsPilotAllowed(GetWorld()) || IsWorldEnabled(GetWorld()))
	{
		if (APawn* Pawn = Cast<APawn>(GetOwner()))
		{
			Pawn->ReceiveControllerChangedDelegate.AddUniqueDynamic(this, &ThisClass::OnPilotControllerChanged);
			RefreshPilotInput();
		}
	}
}

void ULomJellyTKPilot::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	if (!GetOwner()->HasAuthority() || !HasServerGrip() || LastStartedGrip == GetGripId()) return;
	LastStartedGrip = GetGripId();
	OnServerGripStarted.Broadcast();
}

void ULomJellyTKPilot::EndPlay(const EEndPlayReason::Type Reason)
{
	if (APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		Pawn->ReceiveControllerChangedDelegate.RemoveDynamic(this, &ThisClass::OnPilotControllerChanged);
	}
	Uninstall();
	Super::EndPlay(Reason);
}

UAbilitySystemComponent* ULomJellyTKPilot::GetPilotASC() const
{
	return UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner(), true);
}

const FGameplayAbilitySpec* ULomJellyTKPilot::GetPilotSpec() const
{
	if (!PilotHandle.IsValid()) return nullptr;
	UAbilitySystemComponent* ASC = GetPilotASC();
	const FGameplayAbilitySpec* Spec = IsValid(ASC) ? ASC->FindAbilitySpecFromHandle(PilotHandle) : nullptr;
	if (!Spec || !Spec->Ability || !Spec->Ability->IsA<ULomGameplayAbility_Telekinesis>()) return nullptr;
	return Spec;
}

const ULomGameplayAbility_Telekinesis* ULomJellyTKPilot::GetSettings() const
{
	const auto* Grant = GetPilotSpec();
	return Grant ? Cast<ULomGameplayAbility_Telekinesis>(Grant->Ability) : nullptr;
}

bool ULomJellyTKPilot::GetWorldAimSettings(float& Range, float& MinDot, float& ExtraRange) const
{
	const auto* Settings = UsesWorldTargets() ? GetSettings() : nullptr;
	if (!Settings) return false;
	Range = FMath::Clamp(Settings->GrabRange, 1.f, Reach);
	MinDot = FMath::Clamp(Settings->AimAssistMinDot, 0.f, 1.f);
	ExtraRange = FMath::Clamp(Settings->AimAssistExtraRange, 0.f, Reach - Range);
	return true;
}

float ULomJellyTKPilot::GetBreakDistance() const
{
	const auto* Settings = UsesWorldTargets() ? GetSettings() : nullptr;
	return Settings ? Settings->BreakDistance : 0.f;
}

void ULomJellyTKPilot::OnGripOutOfRange()
{
	const uint32 Id = GetGripId();
	auto* ASC = GetPilotASC();
	const auto* Settings = GetSettings();
	if (Settings && ASC && Settings->GetBreakEffect() && GetOwner()->HasAuthority())
		ASC->ApplyGameplayEffectToSelf(Settings->GetBreakEffect()->GetDefaultObject<UGameplayEffect>(), 1.f, ASC->MakeEffectContext());
	if (HasServerGrip() && GetGripId() == Id) ReleaseServerGrip();
}

bool ULomJellyTKPilot::OwnsGrant(FGameplayAbilitySpecHandle Handle) const
{
	return Handle.IsValid() && Handle == PilotHandle && HasPilotAbility();
}

bool ULomJellyTKPilot::Install(ALomTelekinesisBody* Body)
{
	APawn* Pawn = Cast<APawn>(GetOwner());
	const bool bWorld = Body == nullptr;
	if (!IsRegistered() || !(bWorld ? IsWorldEnabled(GetWorld()) : IsPilotAllowed(GetWorld()))
		|| !IsValid(Pawn) || !Pawn->HasAuthority() || !Pawn->IsPlayerControlled()
		|| (!bWorld && (!IsValid(Body) || Body->GetWorld() != GetWorld() || !Body->HasAuthority()))
		|| PilotHandle.IsValid())
	{
		return false;
	}

	UAbilitySystemComponent* ASC = GetPilotASC();
	if (!IsValid(ASC) || ASC->GetAvatarActor() != Pawn) return false;

	// The grant belongs to the ASC, including after the pilot is removed.
	const FGameplayAbilitySpec* Spec = ULomGameplayAbility_Telekinesis::FindUniqueGrant(ASC);
	if (!Spec)
	{
		UE_LOG(LogTemp, Warning, TEXT("TK05 no unique TK grant pawn=%s"), *GetNameSafe(Pawn));
		return false;
	}
	Pawn->FlushNetDormancy();
	bWorldInput = bWorld;
	PilotBody = Body;
	PilotHandle = Spec->Handle;
	UE_LOG(LogTemp, Display, TEXT("TK05 bind grant pawn=%s tag=%s target=%s"), *Pawn->GetName(),
		*Spec->GetDynamicSpecSourceTags().ToStringSimple(), bWorld ? TEXT("TK09-world") : *Body->GetName());
	RefreshPilotInput();
	Pawn->ForceNetUpdate();
	return true;
}

bool ULomJellyTKPilot::SetTestTarget(ALomTelekinesisBody* Body)
{
	if (!bWorldInput || !GetOwner()->HasAuthority() || !IsPilotAllowed(GetWorld())) return false;
	if (Body && (!IsValid(Body) || Body->GetWorld() != GetWorld() || IsPilotAbilityActive())) return false;
	if (!Body) ReleaseGrip();
	GetOwner()->FlushNetDormancy();
	PilotBody = Body;
	RefreshPilotInput();
	GetOwner()->ForceNetUpdate();
	return true;
}

void ULomJellyTKPilot::Uninstall()
{
	RemovePilotInput();
	const bool bAuthority = GetOwner() && GetOwner()->HasAuthority();
	const bool bUpdateOwner = bAuthority && PilotHandle.IsValid() && !GetOwner()->IsActorBeingDestroyed()
		&& GetWorld() && !GetWorld()->bIsTearingDown;
	if (bUpdateOwner) GetOwner()->FlushNetDormancy();
	bWorldInput = false;
	PilotBody = nullptr;
	EndThrowCharge();
	ReleaseGrip();
	EndGrip();
	if (bAuthority)
	{
		ReleaseServerGrip();
		if (bUpdateOwner) GetOwner()->ForceNetUpdate();
	}
	PilotHandle = FGameplayAbilitySpecHandle();
}

ALomTelekinesisBody* ULomJellyTKPilot::GetPilotBody() const
{
	return IsValid(PilotBody) ? PilotBody.Get() : nullptr;
}

bool ULomJellyTKPilot::HasPilotAbility() const
{
	return GetPilotSpec() != nullptr;
}

bool ULomJellyTKPilot::IsPilotAbilityActive() const
{
	const FGameplayAbilitySpec* Spec = GetPilotSpec();
	return Spec && Spec->IsActive();
}

bool ULomJellyTKPilot::CanGripBody(const ALomTelekinesisBody* Body) const
{
	return Super::CanGripBody(Body) && Body->GetWorld() == GetWorld() && HasTargetMode()
		&& (UsesWorldTargets() ? Body->IsWorldPickup() && Body->IsAvailableForGrip() : Body == GetPilotBody())
		&& (!GetOwner()->HasAuthority() || IsPilotAbilityActive());
}

bool ULomJellyTKPilot::TargetsPilot() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (!HasTargetMode() || !Pawn || !Pawn->IsLocallyControlled() || !HasPilotAbility())
	{
		UE_LOG(LogTemp, Display, TEXT("TK05 input unavailable pawn=%s body=%s spec=%d"),
			*GetNameSafe(Pawn), *GetNameSafe(GetPilotBody()), HasPilotAbility());
		return false;
	}
	FHitResult Hit;
	// On a listen host the GAS ability is not active yet at input routing time.
	const auto* Target = TraceBody(Hit, true);
	return UsesWorldTargets() ? Target && Target->IsWorldPickup() && Target->IsAvailableForGrip() : Target == GetPilotBody();
}

void ULomJellyTKPilot::ReleaseGrip()
{
	if (IsPilotAbilityActive())
	{
		GetPilotASC()->CancelAbilityHandle(PilotHandle);
	}
}

void ULomJellyTKPilot::OnPilotControllerChanged(APawn* Pawn, AController* OldController, AController* NewController)
{
	if (OldController && OldController != NewController)
	{
		ReleaseGrip();
		if (Pawn->HasAuthority()) ReleaseServerGrip();
	}
	RefreshPilotInput();
}

void ULomJellyTKPilot::RefreshPilotInput()
{
	RemovePilotInput();
	APawn* Pawn = Cast<APawn>(GetOwner());
	APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!GetPilotBody() || !HasTargetMode()
		|| !PC || !PC->IsLocalController()) return;

	InputController = PC;
	// Pawn input components are also gathered automatically. Push this one only once.
	PilotInput = NewObject<UInputComponent>(PC, NAME_None, RF_Transient);
	PilotInput->RegisterComponent();
	PilotInput->BindKey(EKeys::NumPadOne, IE_Pressed, this, &ThisClass::OnThrowPressed).bConsumeInput = false;
	PC->PushInputComponent(PilotInput);
}

void ULomJellyTKPilot::RemovePilotInput()
{
	if (IsValid(PilotInput))
	{
		if (APlayerController* PC = InputController.Get()) PC->PopInputComponent(PilotInput);
		PilotInput->DestroyComponent();
	}
	PilotInput = nullptr;
	InputController.Reset();
}

AActor* ULomJellyTKPilot::LegacyPickup() const
{
	const AActor* Avatar = GetOwner();
	if (!IsValid(Avatar) || !UsesWorldTargets() || GetHeldBody()) return nullptr;
	const auto* Field = FindFProperty<FObjectPropertyBase>(Avatar->GetClass(), TEXT("PickedItem"));
	return Field ? Cast<AActor>(Field->GetObjectPropertyValue_InContainer(Avatar)) : nullptr;
}

bool ULomJellyTKPilot::ForwardLegacyRotation(FVector2D Axis)
{
	// Listen-server players already run ItemRotation on the authoritative mesh.
	const auto* Pawn = Cast<APawn>(GetOwner());
	if (!Pawn || Pawn->HasAuthority() || !Pawn->IsLocallyControlled()) return false;
	AActor* Item = LegacyPickup();
	if (!IsValid(Item)) return false;
	if (!Axis.ContainsNaN() && !Axis.IsNearlyZero()) ServerRotateLegacy(Item, Axis);
	return true;
}

void ULomJellyTKPilot::ServerRotateLegacy_Implementation(AActor* ExpectedItem, FVector2D Axis)
{
	// Ignore delayed mouse deltas after release or switching to a different item.
	if (!IsValid(ExpectedItem) || ExpectedItem != LegacyPickup() || ExpectedItem->IsHidden()
		|| ExpectedItem->GetOwner() || Axis.ContainsNaN() || Axis.IsNearlyZero()) return;
	const auto* ASC = GetPilotASC();
	if (!ASC || !ASC->GetActivatableAbilities().ContainsByPredicate([](const FGameplayAbilitySpec& Spec)
	{
		return Spec.IsActive() && Spec.Ability && Spec.Ability->GetClass()->GetFName() == TEXT("GA_J_Telekinetic_C");
	})) return;
	auto* Physical = Cast<UPrimitiveComponent>(ExpectedItem->GetRootComponent());
	if (!Physical || !Physical->IsSimulatingPhysics()) return;
	// Match CH_Jelly_Player.ItemRotation, including meshes with off-centre pivots.
	const FVector Before = Physical->GetCenterOfMass();
	const FVector2D Delta = Axis.GetClampedToMaxSize(45.);
	Physical->AddWorldRotation(FRotator(Delta.Y, 0., Delta.X), false, nullptr, ETeleportType::TeleportPhysics);
	Physical->AddWorldOffset(Before - Physical->GetCenterOfMass(), false, nullptr, ETeleportType::TeleportPhysics);
	Physical->WakeAllRigidBodies();
}

AActor* ULomJellyTKPilot::ResolveThrowTarget(AActor* LegacyItem, bool bStart)
{
	// GA_J_ThrowItem is instanced per actor. Snapshot independently on each peer.
	// A release and re-grab of the same item still gives it a new grip id.
	if (bStart)
	{
		ChargeGripId = IsValid(LegacyItem) ? 0 : GetGripId();
		ChargeItem = LegacyItem;
	}
	if (!ChargeGripId) return IsValid(LegacyItem) && ChargeItem == LegacyItem ? LegacyItem : nullptr;

	auto* Body = GetGripBody();
	if (IsValid(LegacyItem) || !UsesWorldTargets() || ChargeGripId != GetGripId()
		|| !IsPilotAbilityActive() || !CanGripBody(Body) || !Body->HasThrowSupport()) return nullptr;
	if (GetOwner()->HasAuthority() && !Body->HasGrip(Cast<APawn>(GetOwner()), ChargeGripId)) return nullptr;
	if (bStart) ChargeItem = Body->GetExternalPickup();
	return ChargeItem == Body->GetExternalPickup() ? ChargeItem.Get() : nullptr;
}

bool ULomJellyTKPilot::SubmitChargedThrow(AActor* Target, double Impulse, FSimpleDelegate OnThrown)
{
	auto* Pawn = Cast<APawn>(GetOwner());
	if (!Pawn || !Pawn->HasAuthority() || !IsValid(Target) || !ChargeGripId
		|| Target != ResolveThrowTarget(nullptr, false) || !FMath::IsFinite(Impulse) || Impulse <= 0.) return false;
	// Use the server's aim, never the camera transform of a remote pawn or a client-supplied force.
	const uint32 Id = ChargeGripId;
	EndThrowCharge();
	return GetGripBody()->RequestThrow(Pawn, Id, Pawn->GetControlRotation().Vector(), Impulse, MoveTemp(OnThrown));
}

void ULomJellyTKPilot::OnThrowPressed()
{
	if (IsPilotAbilityActive() && CanGripBody(GetLocalBody())) RequestThrow();
}
