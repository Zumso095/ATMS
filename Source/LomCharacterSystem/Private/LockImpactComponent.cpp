#include "LockImpactComponent.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "FMODAudioComponent.h"
#include "FMODBlueprintStatics.h"
#include "FMODEvent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "TimerManager.h"

namespace
{
	constexpr uint8 HitsToBreak = 3;
	constexpr double RepeatStrikeWindow = 0.32;
	constexpr float SwingDuration = 0.30f;
	constexpr float DebrisLifetime = 4.0f;
	const FName LampPower(TEXT("LockLampPower"));
	const FName LampSlots[] = {TEXT("M_hp_emis1"), TEXT("M_hp_emis2"), TEXT("M_hp_emis3")};
}

ULomLockImpactComponent::ULomLockImpactComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void ULomLockImpactComponent::BeginPlay()
{
	Super::BeginPlay();
	TInlineComponentArray<UPrimitiveComponent*> Components(GetOwner());
	for (UPrimitiveComponent* Component : Components)
	{
		if (Component->GetFName() == TEXT("Lock"))
		{
			Anchor = Component;
			break;
		}
	}
	if (!Anchor)
	{
		return;
	}
	UpdateLockPresentation(Anchor->IsVisible());
	// Older placed actors can retain empty component overrides after a Blueprint upgrade.
	if (!BodyMesh)
	{
		BodyMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Jelly/Items/Base/Door/Locks_etc/Zamok/sm_lock2.sm_lock2"));
	}
	if (!ShackleMesh)
	{
		ShackleMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Jelly/Items/Base/Door/Locks_etc/Zamok/sm_lock2_001.sm_lock2_001"));
	}
	if (ImpactSparks.IsNull())
	{
		ImpactSparks = TSoftObjectPtr<UNiagaraSystem>(FSoftObjectPath(TEXT("/Jelly/Items/Base/Door/Locks_etc/Zamok/NS_LockImpactAmber.NS_LockImpactAmber")));
	}
	if (HitSound.IsNull())
	{
		HitSound = TSoftObjectPtr<UFMODEvent>(FSoftObjectPath(TEXT("/Game/FMOD/Events/SFX/ENVIRONMENT/01__Doors/sfx_padlock_hit.sfx_padlock_hit")));
	}
	if (BreakSound.IsNull())
	{
		BreakSound = TSoftObjectPtr<UFMODEvent>(FSoftObjectPath(TEXT("/Game/FMOD/Events/SFX/ENVIRONMENT/01__Doors/sfx_padlock_break.sfx_padlock_break")));
	}
	if (!BodyMesh || !ShackleMesh || GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	Body = AddLockMesh(*Anchor, BodyMesh);
	Shackle = AddLockMesh(*Anchor, ShackleMesh);
	for (const FName SlotName : LampSlots)
	{
		const int32 Slot = Body->GetMaterialIndex(SlotName);
		Lamps.Add(Slot == INDEX_NONE ? nullptr : Body->CreateDynamicMaterialInstance(Slot));
	}
	Anchor->SetRenderInMainPass(false);
	Anchor->SetRenderInDepthPass(false);
	Anchor->SetCastShadow(false);
	UpdateLockPresentation(bLockedVisual);
	OnRep_HitCount();
}

UStaticMeshComponent* ULomLockImpactComponent::AddLockMesh(USceneComponent& Parent, UStaticMesh* Mesh) const
{
	UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(GetOwner());
	Piece->SetMobility(EComponentMobility::Movable);
	Piece->SetStaticMesh(Mesh);
	Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Piece->SetupAttachment(&Parent);
	Piece->RegisterComponent();
	return Piece;
}

void ULomLockImpactComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ULomLockImpactComponent, HitCount);
}

void ULomLockImpactComponent::UpdateLockPresentation(bool bLocked)
{
	if (bLocked && !bLockedVisual && GetOwner()->HasAuthority())
	{
		HitCount = 0;
		RecentStrikes.Reset();
		OnRep_HitCount();
	}
	bLockedVisual = bLocked;
	if (Body)
	{
		Body->SetVisibility(bLocked);
		Shackle->SetVisibility(bLocked);
	}
}

void ULomLockImpactComponent::OnRep_HitCount()
{
	for (int32 Index = 0; Index < Lamps.Num(); ++Index)
	{
		if (UMaterialInstanceDynamic* Lamp = Lamps[Index])
		{
			Lamp->SetScalarParameterValue(LampPower, Index < HitsToBreak - HitCount ? 1.0f : 0.0f);
		}
	}
}

bool ULomLockImpactComponent::RegisterLockImpact(AActor* Striker, bool bLocked)
{
	if (!GetOwner()->HasAuthority() || !bLocked || HitCount >= HitsToBreak || !IsValid(Striker))
	{
		return false;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto Entry = RecentStrikes.CreateIterator(); Entry; ++Entry)
	{
		if (!Entry.Key().IsValid() || Now - Entry.Value() >= RepeatStrikeWindow)
		{
			Entry.RemoveCurrent();
		}
	}
	if (RecentStrikes.Contains(Striker))
	{
		return false;
	}
	RecentStrikes.Add(Striker, Now);

	GetOwner()->FlushNetDormancy();
	++HitCount;
	OnRep_HitCount();
	MulticastLockImpact(HitCount, Striker->GetVelocity().GetSafeNormal());
	GetOwner()->ForceNetUpdate();
	return HitCount == HitsToBreak;
}

void ULomLockImpactComponent::MulticastLockImpact_Implementation(uint8 Count, FVector_NetQuantizeNormal IncomingDirection)
{
	if (!Body || !Anchor)
	{
		return;
	}
	RestoreSwing();
	if (UNiagaraSystem* Sparks = ImpactSparks.LoadSynchronous())
	{
		const FVector Direction = IncomingDirection.IsNearlyZero() ? Body->GetForwardVector() : -FVector(IncomingDirection);
		const float Scale = 0.35f + 0.14f * Count;
		if (UNiagaraComponent* Burst = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
			GetWorld(), Sparks, Body->Bounds.Origin, Direction.Rotation(), FVector(Scale), true, true))
		{
			FTimerHandle BurstTimer;
			GetWorld()->GetTimerManager().SetTimer(BurstTimer,
				FTimerDelegate::CreateWeakLambda(Burst, [Burst]() { Burst->DestroyComponent(); }), 0.48f, false);
		}
	}
	if (Count == HitsToBreak)
	{
		StartFall(IncomingDirection);
		Body->SetVisibility(false);
		Shackle->SetVisibility(false);
		PlayLockSound(BreakSound, FallingRoot);
	}
	else
	{
		PlayLockSound(HitSound, Anchor);
		RestRotation = Anchor->GetRelativeRotation().Quaternion();
		SwingElapsed = 0.0f;
		SwingStrength = Count == 1 ? 10.0f : 19.0f;
		bSwinging = true;
	}
	SetComponentTickEnabled(true);
}

void ULomLockImpactComponent::PlayLockSound(const TSoftObjectPtr<UFMODEvent>& Sound, USceneComponent* AttachTo) const
{
	UFMODEvent* Event = Sound.LoadSynchronous();
	if (!Event || !AttachTo)
	{
		return;
	}
	// Same setup as the door sounds in B_Pickupable_Door: attached, occluded, played after the settings are applied.
	UFMODAudioComponent* Audio = UFMODBlueprintStatics::PlayEventAttached(Event, AttachTo, NAME_None, FVector::ZeroVector,
		EAttachLocation::KeepRelativeOffset, true, false, true);
	if (!Audio)
	{
		return;
	}
	Audio->OcclusionDetails.bEnableOcclusion = true;
	Audio->OcclusionDetails.OcclusionTraceChannel = ECC_Visibility;
	Audio->OcclusionDetails.bUseComplexCollisionForOcclusion = true;
	Audio->Play();
}

void ULomLockImpactComponent::RestoreSwing()
{
	if (bSwinging && Anchor)
	{
		Anchor->SetRelativeRotation(RestRotation);
	}
	bSwinging = false;
}

void ULomLockImpactComponent::StartFall(const FVector& IncomingDirection)
{
	DestroyFallingLock();
	FallingRoot = NewObject<USceneComponent>(GetOwner());
	FallingRoot->SetMobility(EComponentMobility::Movable);
	FallingRoot->SetWorldTransform(Anchor->GetComponentTransform());
	FallingRoot->RegisterComponent();
	FallingBody = AddLockMesh(*FallingRoot, BodyMesh);
	FallingShackle = AddLockMesh(*FallingRoot, ShackleMesh);
	for (const FName SlotName : LampSlots)
	{
		const int32 Slot = FallingBody->GetMaterialIndex(SlotName);
		if (Slot != INDEX_NONE)
		{
			if (UMaterialInstanceDynamic* Lamp = FallingBody->CreateDynamicMaterialInstance(Slot))
			{
				Lamp->SetScalarParameterValue(LampPower, 0.0f);
			}
		}
	}

	const FBox Bounds = Body->Bounds.GetBox() + Shackle->Bounds.GetBox();
	FallCenter = Bounds.GetCenter();
	LocalCenter = Anchor->GetComponentTransform().InverseTransformPosition(FallCenter);
	FallVelocity = -IncomingDirection.GetSafeNormal2D() * 78.0f + FVector(0.0, 0.0, 32.0);
	GroundRadius = FMath::Clamp(static_cast<float>(Bounds.GetExtent().GetAbsMax()) * 0.68f, 1.5f, 14.0f);
	FallElapsed = 0.0f;
	bBounced = false;
	bSettled = false;
}

void ULomLockImpactComponent::DestroyFallingLock()
{
	if (FallingRoot)
	{
		FallingBody->DestroyComponent();
		FallingShackle->DestroyComponent();
		FallingRoot->DestroyComponent();
		FallingBody = nullptr;
		FallingShackle = nullptr;
		FallingRoot = nullptr;
	}
}

void ULomLockImpactComponent::UpdateFall(float DeltaTime)
{
	FallElapsed += DeltaTime;
	if (FallElapsed >= DebrisLifetime)
	{
		DestroyFallingLock();
		return;
	}
	if (bSettled)
	{
		return;
	}

	FallVelocity.Z += GetWorld()->GetGravityZ() * DeltaTime;
	const FVector NextCenter = FallCenter + FallVelocity * DeltaTime;
	FHitResult Ground;
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(LockDebrisGround), false, GetOwner());
	const FCollisionObjectQueryParams Floor(ECC_WorldStatic);
	const bool bOnGround = FallVelocity.Z < 0.0 &&
		GetWorld()->SweepSingleByObjectType(Ground, FallCenter, NextCenter,
			FQuat::Identity, Floor, FCollisionShape::MakeSphere(GroundRadius), Query)
		&& Ground.ImpactNormal.Z > 0.45;
	FallCenter = bOnGround ? Ground.Location : NextCenter;
	if (bOnGround)
	{
		if (bBounced)
		{
			bSettled = true;
		}
		else
		{
			bBounced = true;
			FallCenter += Ground.ImpactNormal * 0.5;
			FallVelocity.Z = FMath::Clamp(-FallVelocity.Z * 0.24, 35.0, 105.0);
			FallVelocity.X *= 0.34;
			FallVelocity.Y *= 0.34;
		}
	}
	const FQuat Roll(FVector(0.88, 0.0, 0.4749737), DeltaTime * (bBounced ? 2.5f : 7.2f));
	const FQuat Rotation = Roll * FallingRoot->GetComponentQuat();
	const FVector Pivot = Rotation.RotateVector(LocalCenter * FallingRoot->GetComponentScale());
	FallingRoot->SetWorldLocationAndRotation(FallCenter - Pivot, Rotation);
}

void ULomLockImpactComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (bSwinging)
	{
		SwingElapsed += DeltaTime;
		const float Alpha = SwingElapsed / SwingDuration;
		if (Alpha >= 1.0f || !Anchor)
		{
			RestoreSwing();
		}
		else
		{
			const float Angle = FMath::Sin(Alpha * UE_TWO_PI * 1.35f) * FMath::Square(1.0f - Alpha) * SwingStrength;
			Anchor->SetRelativeRotation(RestRotation * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(Angle)));
		}
	}
	if (FallingRoot)
	{
		UpdateFall(DeltaTime);
	}
	if (!bSwinging && !FallingRoot)
	{
		SetComponentTickEnabled(false);
	}
}
