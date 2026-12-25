#include "LomDoorSyncComponent.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"

namespace
{
	/** A walking player touches the door every frame. A short gap is still the same push. */
	constexpr double TouchGapSeconds = 0.2;
	constexpr double MaxExtrapolationSeconds = 0.05;
	constexpr float SettledDegrees = 1.5f;
}

float LomDoorSwing::Angle(const FQuat& Closed, const FQuat& Current)
{
	const FQuat Turn = Closed.Inverse() * Current;
	return float(FRotator::NormalizeAxis(FMath::RadiansToDegrees(2. * FMath::Atan2(Turn.Z, Turn.W))));
}

FQuat LomDoorSwing::Rotation(const FQuat& Closed, float AngleDegrees)
{
	return Closed * FQuat(FVector::UpVector, FMath::DegreesToRadians(double(AngleDegrees)));
}

FTransform LomDoorSwing::Pose(const FTransform& Closed, const FVector& HingeLocal, float AngleDegrees)
{
	FTransform Result = Closed;
	Result.SetRotation(Rotation(Closed.GetRotation(), AngleDegrees));
	Result.SetLocation(Closed.TransformPositionNoScale(HingeLocal) - Result.GetRotation().RotateVector(HingeLocal));
	return Result;
}

float LomDoorSwing::CorrectedSpeed(float Speed, float Error, float ServerSpeed, float DeltaSeconds, bool bTouching)
{
	if (DeltaSeconds <= 0.f) return Speed;
	const float Wanted = ServerSpeed + FMath::Clamp(6.f * Error, -180.f, 180.f);
	const float Rate = bTouching ? 3.f + 12.f * FMath::Min(1.f, FMath::Square(Error / 25.f)) : 15.f;
	return FMath::Lerp(Wanted, Speed, FMath::Exp(-Rate * DeltaSeconds));
}

FLomDoorSwing FLomDoorSwing::Pack(float AngleDegrees, float SpeedDegrees, bool bInFree)
{
	FLomDoorSwing Result;
	Result.Angle = int16(FMath::RoundToInt(FMath::Clamp(AngleDegrees, -180.f, 180.f) * 100.f));
	Result.Speed = int16(FMath::RoundToInt(FMath::Clamp(SpeedDegrees, -3200.f, 3200.f) * 10.f));
	Result.bFree = bInFree;
	return Result;
}

ULomDoorSyncComponent::ULomDoorSyncComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void ULomDoorSyncComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ULomDoorSyncComponent, Swing);
}

void ULomDoorSyncComponent::BeginPlay()
{
	Super::BeginPlay();
	TInlineComponentArray<UPrimitiveComponent*> Components(GetOwner());
	for (UPrimitiveComponent* Component : Components)
	{
		if (Component->GetFName() == DoorComponentName)
		{
			Door = Component;
			break;
		}
	}
	if (!Door)
	{
		UE_LOG(LogTemp, Error, TEXT("%s: door component '%s' not found, the door will not replicate"),
			*GetNameSafe(GetOwner()), *DoorComponentName.ToString());
		SetComponentTickEnabled(false);
		return;
	}
	ClosedRelative = Door->GetComponentTransform().GetRelativeTransform(GetOwner()->GetActorTransform());
	if (const auto* Hinge = GetOwner()->FindComponentByClass<UPhysicsConstraintComponent>())
	{
		HingeLocal = Door->GetComponentTransform().InverseTransformPositionNoScale(Hinge->GetComponentLocation());
	}
	if (!GetOwner()->HasAuthority())
	{
		Door->SetSimulatePhysics(false);
		Door->OnComponentHit.AddDynamic(this, &ThisClass::HandleHit);
	}
}

void ULomDoorSyncComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Door) Door->OnComponentHit.RemoveDynamic(this, &ThisClass::HandleHit);
	Super::EndPlay(Reason);
}

FTransform ULomDoorSyncComponent::ClosedPose() const
{
	return ClosedRelative * GetOwner()->GetActorTransform();
}

float ULomDoorSyncComponent::CurrentAngle() const
{
	return LomDoorSwing::Angle(ClosedPose().GetRotation(), Door->GetComponentQuat());
}

float ULomDoorSyncComponent::ServerAngle() const
{
	const double Age = FMath::Clamp(GetWorld()->GetTimeSeconds() - SwingTime, 0., MaxExtrapolationSeconds);
	return Swing.GetAngle() + Swing.GetSpeed() * float(Age);
}

void ULomDoorSyncComponent::OnRep_Swing()
{
	if (const UWorld* World = GetWorld()) SwingTime = World->GetTimeSeconds();
}

void ULomDoorSyncComponent::HandleHit(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, FVector, const FHitResult&)
{
	const APawn* Pawn = Cast<APawn>(OtherActor);
	if (!Swing.bFree || !Pawn || !Pawn->IsPlayerControlled() || !Pawn->IsLocallyControlled()) return;
	LastTouch = GetWorld()->GetTimeSeconds();
	if (bPredicting) return;
	bPredicting = true;
	Door->SetSimulatePhysics(true);
	Door->SetPhysicsAngularVelocityInDegrees(ClosedPose().GetUnitAxis(EAxis::Z) * Swing.GetSpeed());
}

void ULomDoorSyncComponent::StopPredicting()
{
	if (!bPredicting) return;
	bPredicting = false;
	ShownAngle = CurrentAngle();
	Door->SetSimulatePhysics(false);
}

void ULomDoorSyncComponent::Predict(float DeltaTime)
{
	const double Quiet = GetWorld()->GetTimeSeconds() - LastTouch;
	const float Error = FMath::FindDeltaAngleDegrees(CurrentAngle(), ServerAngle());
	if (!Swing.bFree || Quiet > SettleSeconds || (Quiet > TouchGapSeconds && FMath::Abs(Error) < SettledDegrees))
	{
		StopPredicting();
		return;
	}
	const FVector Hinge = ClosedPose().GetUnitAxis(EAxis::Z);
	const float Speed = float(Door->GetPhysicsAngularVelocityInDegrees() | Hinge);
	const float Corrected = LomDoorSwing::CorrectedSpeed(Speed, Error, Swing.GetSpeed(), DeltaTime, Quiet <= TouchGapSeconds);
	Door->SetPhysicsAngularVelocityInDegrees(Hinge * (Corrected - Speed), true);
}

void ULomDoorSyncComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Door) return;
	if (GetOwner()->HasAuthority())
	{
		const bool bFree = Door->IsSimulatingPhysics();
		const float Speed = bFree
			? float(Door->GetPhysicsAngularVelocityInDegrees() | ClosedPose().GetUnitAxis(EAxis::Z)) : 0.f;
		Swing = FLomDoorSwing::Pack(CurrentAngle(), Speed, bFree);
		return;
	}
	if (bPredicting) Predict(DeltaTime);
	if (bPredicting) return;

	const float Goal = ServerAngle();
	// The first pose is not a movement: a late joiner must not see every open door swing.
	ShownAngle = bShown ? FMath::Lerp(Goal, ShownAngle, FMath::Exp(-FollowRate * DeltaTime)) : Goal;
	bShown = true;
	const FTransform Pose = LomDoorSwing::Pose(ClosedPose(), HingeLocal, ShownAngle);
	Door->SetWorldLocationAndRotation(Pose.GetLocation(), Pose.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
}

bool ULomDoorSyncComponent::SetHolder(AActor* Player, bool bHolding)
{
	for (auto It = Holders.CreateIterator(); It; ++It)
	{
		if (!It->IsValid()) It.RemoveCurrent();
	}
	if (IsValid(Player))
	{
		if (bHolding) Holders.Add(Player);
		else Holders.Remove(Player);
	}
	return !Holders.IsEmpty();
}
