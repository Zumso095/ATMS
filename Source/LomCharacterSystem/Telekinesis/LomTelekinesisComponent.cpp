#include "Telekinesis/LomTelekinesisComponent.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Telekinesis/LomTelekinesisBody.h"

DEFINE_LOG_CATEGORY_STATIC(LogLomTKGrip, Log, All);

namespace
{
	constexpr float MinHoldDistance = 100.f;
	constexpr double SendTolerance = 0.002;
	constexpr double AssistMinDot = 0.995;
	constexpr double MaxAssistRadiusCm = 35.;
	constexpr double MaxRotationDegPerSec = 360.;

	// Send absolute input counters modulo one turn. A lost or repeated move
	// neither loses the last mouse delta nor applies the same rotation twice.
	uint32 PackAngles(const FVector2D& Angles)
	{
		return uint32(FRotator::CompressAxisToShort(Angles.X))
			| (uint32(FRotator::CompressAxisToShort(Angles.Y)) << 16);
	}

	FVector2D AngleChange(uint32 Current, uint32 Previous)
	{
		const auto Axis = [](uint16 A, uint16 B)
		{
			return double(int16(uint16(A - B))) * (360. / 65536.);
		};
		return FVector2D(Axis(uint16(Current), uint16(Previous)), Axis(uint16(Current >> 16), uint16(Previous >> 16)));
	}

	FVector ClipVisibleTarget(const APawn& Pawn, const ALomTelekinesisBody& Body, const FVector& Eye, const FVector& Desired)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(LomTKTarget), false, &Pawn);
		Params.AddIgnoredActor(&Body);
		if (Body.IsExternalPickup() && IsValid(Body.GetMesh())) Params.AddIgnoredActor(Body.GetMesh()->GetOwner());
		FHitResult Hit;
		return Pawn.GetWorld()->LineTraceSingleByChannel(Hit, Eye, Desired, ECC_Visibility, Params) ? Hit.ImpactPoint : Desired;
	}
}

FVector LomTKInput::FStableAim::Update(const FRotator& Control, float Distance, const FVector& FromEyes, double IdleRadiusCm)
{
	// Idle camera animation sweeps the crosshair by about 1.5 cm at 245 cm.
	// Any player turn or scroll bypasses the filter, as does a larger camera correction.
	if (Distance != Range || !Control.Equals(Rotation, 1.e-5)
		|| FVector::DistSquared(Offset, FromEyes) > FMath::Square(IdleRadiusCm))
	{
		Offset = FromEyes;
		Range = Distance;
		Rotation = Control;
	}
	return Offset;
}

void LomTKInput::FSendClock::Reset(double Now, bool bLocalAuthority, bool bUseTK10, int32 Hz)
{
	bDirect = bLocalAuthority && bUseTK10;
	SendPeriod = 1. / (Hz == 30 || Hz == 60 ? Hz : 20);
	LastSend = Now;
	NextSlot = Now + SendPeriod;
}

int32 LomTKInput::FSendClock::Consume(double Now)
{
	if (bDirect)
	{
		if (Now <= LastSend) return 0;
		LastSend = Now;
		return 1;
	}

	// Keep the original phase across small frame-time variations. Don't send
	// twice in quick succession if a hitch ended just before a slot boundary.
	const double Due = Now + SendTolerance - NextSlot;
	if (Due < 0. || Now - LastSend < 0.5 * SendPeriod) return 0;
	const int32 Slots = 1 + FMath::FloorToInt(Due / SendPeriod);
	NextSlot += Slots * SendPeriod;
	LastSend = Now;
	return Slots;
}

void LomTKInput::FMoveBudget::Reset(double Now, const FVector& InitialTarget)
{
	LastTime = Now;
	Origin = InitialTarget;
	StepCm = 0.;
}

FVector LomTKInput::FMoveBudget::Limit(double Now, const FVector& LastAccepted, const FVector& Desired, float MaxSpeed)
{
	if (Now > LastTime)
	{
		Origin = LastAccepted;
		StepCm = MaxSpeed * FMath::Min(Now - LastTime, 0.1);
		LastTime = Now;
	}
	// Multiple RPCs can land in one host frame. The latest valid aim replaces
	// the earlier one, but it cannot earn more travel from the same time.
	return Origin + (Desired - Origin).GetClampedToMaxSize(StepCm);
}

#if UE_BUILD_DEVELOPMENT
void LomTKInput::FMoveIntervals::Record(double Now, int32 Skipped, uint32 Gaps)
{
	if (Moves == 0) First = Now;
	else
	{
		// Millisecond buckets up to the grip timeout. Keep the exact worst interval too.
		if (Histogram.IsEmpty()) Histogram.Init(0, 351);
		const double Ms = FMath::Max(0., (Now - Last) * 1000.);
		++Histogram[FMath::RoundToInt(FMath::Min(Ms, 350.))];
		MaxMs = FMath::Max(MaxMs, Ms);
		if (Now == Last) ++SameTick;
		if (Ms < 25.) ++Under25;
		if (Ms > 65.) ++Over65;
	}
	Last = Now;
	++Moves;
	SkippedSlots += Skipped;
	SequenceGaps += Gaps;
}

void LomTKInput::FMoveIntervals::Finish(const TCHAR* Direction, const AActor* Pawn, uint32 Id)
{
	if (!Moves) return;
	const auto Percentile = [this](double Fraction)
	{
		int32 Rank = FMath::CeilToInt((Moves - 1) * Fraction);
		for (int32 Ms = 0; Ms < Histogram.Num(); ++Ms)
		{
			Rank -= Histogram[Ms];
			if (Rank <= 0) return Ms;
		}
		return 0;
	};
	const double Hz = Last > First ? (Moves - 1) / (Last - First) : 0.;
	UE_LOG(LogLomTKGrip, Display, TEXT("TK08 cadence direction=%s net=%d pawn=%s id=%u moves=%d hz=%.2f ")
		TEXT("p50Ms=%d p95Ms=%d maxMs=%.2f sameTick=%d under25=%d over65=%d skippedSlots=%d seqGaps=%llu"),
		Direction, Pawn ? int32(Pawn->GetNetMode()) : -1, *GetNameSafe(Pawn), Id, Moves, Hz,
		Percentile(0.50), Percentile(0.95), MaxMs, SameTick, Under25, Over65, SkippedSlots, SequenceGaps);
	*this = FMoveIntervals();
}
#endif

ULomTelekinesisComponent::ULomTelekinesisComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void ULomTelekinesisComponent::BeginPlay()
{
	bGripShutdown = false;
	Super::BeginPlay();
}

void ULomTelekinesisComponent::LocalView(const APawn& Pawn, FVector& Origin, FVector& Direction) const
{
	if (GetPilotBody() || UsesWorldTargets())
	{
		if (const auto* PC = Cast<APlayerController>(Pawn.GetController()))
		{
			FRotator Rotation;
			PC->GetPlayerViewPoint(Origin, Rotation);
			Direction = Rotation.Vector();
			return;
		}
	}
	Origin = Pawn.GetPawnViewLocation();
	Direction = Pawn.GetControlRotation().Vector();
}

bool ULomTelekinesisComponent::Trace(const APawn& Pawn, const FVector& Origin, const FVector& Direction,
	FHitResult& Hit, const TCHAR* LogStage) const
{
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(LomTKGrip), false, &Pawn);
	float Range = Reach, MinDot = 1.f, ExtraRange = 0.f;
	const bool bWorldAim = UsesWorldTargets() && GetWorldAimSettings(Range, MinDot, ExtraRange);
	if (bWorldAim && (!FMath::IsFinite(Range) || Range <= 0.f || !FMath::IsFinite(MinDot)
		|| !FMath::IsFinite(ExtraRange) || ExtraRange < 0.f)) return false;
	const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Origin, Origin + Direction * (bWorldAim ? Range : Reach),
		ECC_Visibility, Query);
	if (bWorldAim)
	{
		// This also runs before local ability activation. Test the body's eligibility
		// here, then validate the ability and requested body in ServerBeginGrip.
		const double MaxDistanceSq = FMath::Square(double(Range) + ExtraRange);
		double BestDot = MinDot;
		const UStaticMeshComponent* Best = nullptr;
		for (TActorIterator<ALomTelekinesisBody> It(GetWorld()); It; ++It)
		{
			if (!It->IsWorldPickup()) continue;
			// A direct pickup (including a legacy item) takes precedence over assistance.
			if (bHit && (Hit.GetActor() == It->GetExternalPickup() || !It->CanAssistPastHit(Hit.GetActor())))
				return true;
			const auto* Candidate = It->GetMesh();
			if (!IsValid(Candidate)) continue;
			const FVector Delta = Candidate->Bounds.Origin - Origin;
			if (Delta.SizeSquared() > MaxDistanceSq) continue;
			const double Dot = FVector::DotProduct(Delta.GetSafeNormal(), Direction);
			if (Dot <= BestDot || !It->IsAvailableForGrip()) continue;
			Best = Candidate;
			BestDot = Dot;
		}
		// Never substitute the bounds centre as the contact. Both peers must see
		// the same physical mesh first, even with an offset player camera.
		FHitResult Assisted;
		if (Best && GetWorld()->LineTraceSingleByChannel(Assisted, Origin, Best->Bounds.Origin, ECC_Visibility, Query)
			&& Assisted.IsValidBlockingHit() && Assisted.GetActor() == Best->GetOwner() && Assisted.GetComponent() == Best)
		{
			Hit = Assisted;
			return true;
		}
		return bHit;
	}
	const ALomTelekinesisBody* Pilot = GetPilotBody();
	if (!Pilot) return bHit;

	const UStaticMeshComponent* Mesh = Pilot->GetMesh();
	const bool bReady = IsValid(Mesh) && (!Pilot->IsExternalPickup() || Mesh->GetOwner() != Pilot);
	const bool bDirect = bReady && bHit && Hit.IsValidBlockingHit() && Hit.GetComponent() == Mesh;
	FHitResult CenterHit;
	double AimDot = -1.;
	bool bAssisted = false;
	// A small lock may miss the centre pixel. Require the first blocking hit on
	// a second ray to be this exact mesh, independently on both peers.
	if (!bDirect && bReady && Pilot->IsExternalPickup() && Mesh->Bounds.SphereRadius <= MaxAssistRadiusCm
		&& (!bHit || Hit.GetActor() == Mesh->GetOwner() || Pilot->CanAssistPastHit(Hit.GetActor())))
	{
		const FVector Center = Mesh->Bounds.Origin;
		const FVector Delta = Center - Origin;
		AimDot = FVector::DotProduct(Delta.GetSafeNormal(), Direction);
		if (AimDot >= AssistMinDot && Delta.SizeSquared() <= FMath::Square(Reach)
			&& (!bHit || Hit.Distance + Mesh->Bounds.SphereRadius >= Delta.Size()))
		{
			bAssisted = GetWorld()->LineTraceSingleByChannel(CenterHit, Origin, Center, ECC_Visibility, Query)
				&& CenterHit.IsValidBlockingHit() && CenterHit.GetComponent() == Mesh;
		}
	}
	if (LogStage)
	{
		UE_LOG(LogLomTKGrip, Display, TEXT("TK05 trace=%s pawn=%s origin=%s eye=%s dir=%s first=%s/%s target=%s dot=%.4f centerHit=%s result=%s"),
			LogStage, *Pawn.GetName(), *Origin.ToCompactString(), *Pawn.GetPawnViewLocation().ToCompactString(),
			*Direction.ToCompactString(), *GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()),
			*GetNameSafe(bReady ? Mesh->GetOwner() : nullptr), AimDot, *GetNameSafe(CenterHit.GetActor()),
			!bReady ? TEXT("pending") : bDirect ? TEXT("direct") : bAssisted ? TEXT("assist") : TEXT("miss"));
	}
	if (bAssisted) Hit = CenterHit;
	return bDirect || bAssisted;
}

ALomTelekinesisBody* ULomTelekinesisComponent::TraceBody(FHitResult& Hit, bool bLogAttempt) const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (Pawn && Pawn->IsLocallyControlled())
	{
		FVector Origin, Direction;
		LocalView(*Pawn, Origin, Direction);
		if (Trace(*Pawn, Origin, Direction, Hit, bLogAttempt ? TEXT("camera") : nullptr))
			return ALomTelekinesisBody::ResolveHit(Hit);
	}
	return nullptr;
}

bool ULomTelekinesisComponent::IsValidAim(const APawn& Pawn, const FVector& Direction)
{
	// Control rotation and grip input can arrive in different network frames.
	return Pawn.IsPlayerControlled() && !Direction.ContainsNaN() && Direction.IsNormalized()
		&& FVector::DotProduct(Pawn.GetControlRotation().Vector(), Direction) >= 0.707;
}

bool ULomTelekinesisComponent::CanGripBody(const ALomTelekinesisBody* Body) const
{
	return IsValid(Body);
}

bool ULomTelekinesisComponent::BeginGrip()
{
	if (bHolding || bGripShutdown)
	{
		return false;
	}
	FHitResult Hit;
	ALomTelekinesisBody* Body = TraceBody(Hit, true);
	if (!Body || !CanGripBody(Body))
	{
		if (GetPilotBody())
		{
			UE_LOG(LogLomTKGrip, Display, TEXT("TK05 local grip refused pawn=%s reason=%s"),
				*GetNameSafe(GetOwner()), Body ? TEXT("ineligible") : TEXT("no target"));
		}
		return false;
	}
	if (++LocalId == 0)
	{
		++LocalId;
	}
	LocalBody = Body;
	bHolding = true;
	bConfirmed = false;
	ConfirmationDeadline = GetWorld()->GetTimeSeconds() + 2.;
	LocalSequence = 0;
	LocalAngles = FVector2D::ZeroVector;
	HoldDistance = FMath::Clamp(Hit.Distance, MinHoldDistance, Reach);
	const auto* Pawn = CastChecked<APawn>(GetOwner());
	int32 Hz = 20;
	bLocalResponse = !Pawn->HasAuthority() && Body->UsesTK11() && Body->IsPredictive();
#if UE_BUILD_DEVELOPMENT
	// Record baseline trajectories with identical clocks and no local forces.
	if (!Pawn->HasAuthority() && Body->UsesTK10() && FParse::Param(FCommandLine::Get(), TEXT("JellyTKTrace")))
		bLocalResponse = true;
	if (!Pawn->HasAuthority() && Body->UsesTK10())
		FParse::Value(FCommandLine::Get(), TEXT("JellyTKSendHz="), Hz);
#endif
	SendClock.Reset(GetWorld()->GetTimeSeconds(), Pawn->HasAuthority(), Body->UsesTK10(), Hz);
	StableAim = {};
	RefreshTick();
	const uint32 RequestedId = LocalId;
	// Only submit a direction. The server controls the origin, distance and point of contact.
	const FVector Direction = (GetPilotBody() || UsesWorldTargets()) ? (Hit.ImpactPoint - Pawn->GetPawnViewLocation()).GetSafeNormal()
		: Pawn->GetControlRotation().Vector();
	ServerBeginGrip(Body, RequestedId, Direction);
	return bHolding && LocalId == RequestedId;
}

void ULomTelekinesisComponent::ClearLocalGrip(bool bNotifyServer)
{
	if (!bHolding) return;
	const uint32 ReleasedId = LocalId;
#if UE_BUILD_DEVELOPMENT
	SentIntervals.Finish(SendClock.IsDirect() ? TEXT("host") : TEXT("send"), GetOwner(), ReleasedId);
#endif
	bHolding = false;
	bConfirmed = false;
	if (bLocalResponse && LocalBody.IsValid())
		LocalBody->ClearLocalResponse(Cast<APawn>(GetOwner()), ReleasedId);
	bLocalResponse = false;
	LocalBody.Reset();
	RefreshTick();
	// Queue the old release before a listener can start another grip. On a host the
	// acknowledgement can run synchronously and will see bHolding already cleared.
	if (bNotifyServer)
	{
		ServerEndGrip(ReleasedId);
	}
	OnLocalGripEnded.Broadcast();
}

void ULomTelekinesisComponent::EndGrip()
{
	ClearLocalGrip(true);
}

void ULomTelekinesisComponent::RotateGrip(FVector2D Axis)
{
	if (!IsGripConfirmed() || !UsesWorldTargets() || Axis.ContainsNaN()) return;
	LocalAngles.X = FRotator::NormalizeAxis(LocalAngles.X + FMath::Clamp(Axis.X, -90., 90.));
	LocalAngles.Y = FRotator::NormalizeAxis(LocalAngles.Y + FMath::Clamp(Axis.Y, -90., 90.));
}

bool ULomTelekinesisComponent::IsGripConfirmed() const
{
	return bHolding && bConfirmed && LocalBody.IsValid();
}

void ULomTelekinesisComponent::RequestThrow()
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (Pawn && Pawn->IsLocallyControlled() && !UsesWorldTargets() && IsGripConfirmed())
	{
		FVector Origin, Direction;
		LocalView(*Pawn, Origin, Direction);
		ServerRequestThrow(LocalId, Direction);
	}
}

void ULomTelekinesisComponent::ServerRequestThrow_Implementation(uint32 Id, FVector_NetQuantizeNormal Direction)
{
	// The arena RPC must never bypass a world item's charged ability and mana cost.
	if (UsesWorldTargets()) return;
	APawn* Pawn = Cast<APawn>(GetOwner());
	ALomTelekinesisBody* Body = ServerBody.Get();
	if (!Id || Id != ActiveId || !Pawn) return;
	if (!Body || !CanGripBody(Body))
	{
		ReleaseServerGrip();
		return;
	}
	if (IsValidAim(*Pawn, Direction))
	{
		Body->RequestThrow(Pawn, Id, Direction);
	}
}

void ULomTelekinesisComponent::AdjustDistance(float DeltaCm)
{
	if (bHolding && FMath::IsFinite(DeltaCm))
	{
		HoldDistance = FMath::Clamp(HoldDistance + DeltaCm, MinHoldDistance, Reach);
	}
}

void ULomTelekinesisComponent::ServerBeginGrip_Implementation(ALomTelekinesisBody* RequestedBody,
	uint32 Id, FVector_NetQuantizeNormal Direction)
{
	APawn* Pawn = Cast<APawn>(GetOwner());
	FHitResult Hit;
	const TCHAR* Rejection = nullptr;
	if (bGripShutdown || !Pawn || !IsValid(RequestedBody) || !Id || ActiveId) Rejection = TEXT("state");
	else if (!IsValidAim(*Pawn, Direction)) Rejection = TEXT("aim");
	else if (!CanGripBody(RequestedBody)) Rejection = TEXT("ineligible");
	else if (!Trace(*Pawn, Pawn->GetPawnViewLocation(), Direction, Hit, TEXT("server"))
		|| ALomTelekinesisBody::ResolveHit(Hit) != RequestedBody) Rejection = TEXT("visibility");
	else if (!RequestedBody->TryGrip(Pawn, Id, Hit.ImpactPoint, Hit.ImpactPoint)) Rejection = TEXT("body");
	if (GetPilotBody() || UsesWorldTargets())
	{
		UE_LOG(LogLomTKGrip, Display, TEXT("TK05 server grip pawn=%s id=%u target=%s distance=%.1f result=%s"),
			*GetNameSafe(Pawn), Id, *GetNameSafe(RequestedBody), Hit.Distance, Rejection ? Rejection : TEXT("accepted"));
	}
	if (Rejection)
	{
		ClientGripEnded(Id, nullptr, 0, 0);
		return;
	}
	ServerBody = RequestedBody;
	ActiveId = Id;
	LastTarget = Hit.ImpactPoint;
	MoveBudget.Reset(GetWorld()->GetTimeSeconds(), LastTarget);
	LastSequence = 0;
	LastAngles = 0;
	LastRotationTime = GetWorld()->GetTimeSeconds();
	RotationAllowance = 0.;
	RefreshTick();
	// Both ticks run before physics. Apply this frame's host aim before the body computes forces.
	if (SendClock.IsDirect() && Pawn->IsLocallyControlled())
	{
		RequestedBody->AddTickPrerequisiteComponent(this);
	}
	const FVector LocalAnchor = RequestedBody->GetMesh()->GetComponentTransform().InverseTransformPosition(Hit.ImpactPoint);
	ClientGripAccepted(Id, RequestedBody->GetGripRevision(), RequestedBody->GetGripCount(), LocalAnchor);
}

void ULomTelekinesisComponent::ClientGripAccepted_Implementation(uint32 Id, uint32 Revision, int32 Count, FVector LocalAnchor)
{
	if (bHolding && Id == LocalId && LocalBody.IsValid())
	{
		bConfirmed = true;
		if (bLocalResponse)
			LocalBody->ConfirmLocalGrip(Cast<APawn>(GetOwner()), Id, Revision, Count, LocalAnchor);
		if (GetPilotBody() || UsesWorldTargets())
		{
			UE_LOG(LogLomTKGrip, Display, TEXT("TK05 local grip confirmed pawn=%s id=%u"), *GetNameSafe(GetOwner()), Id);
		}
	}
}

void ULomTelekinesisComponent::ServerMoveGrip_Implementation(uint32 Id, uint32 Sequence,
	FVector_NetQuantizeNormal Direction, uint16 DistanceCm, uint32 Angles)
{
	ApplyServerMove(Id, Sequence, Direction, DistanceCm, Angles);
}

void ULomTelekinesisComponent::ApplyServerMove(uint32 Id, uint32 Sequence, const FVector& Direction, float DistanceCm, uint32 Angles)
{
	APawn* Pawn = Cast<APawn>(GetOwner());
	ALomTelekinesisBody* Body = ServerBody.Get();
	if (!Pawn || !Pawn->HasAuthority() || !Id || Id != ActiveId || static_cast<int32>(Sequence - LastSequence) <= 0
		|| !IsValidAim(*Pawn, Direction) || !FMath::IsFinite(DistanceCm) || DistanceCm < MinHoldDistance || DistanceCm > Reach)
	{
		return;
	}
	if (!Body || !CanGripBody(Body))
	{
		ReleaseServerGrip();
		return;
	}

	const double Now = GetWorld()->GetTimeSeconds();
	const FVector Eye = Pawn->GetPawnViewLocation();
	const FVector Desired = Eye + Direction * DistanceCm;
	LomTKInput::FMoveBudget Candidate = MoveBudget;
	const FVector Target = ClipVisibleTarget(*Pawn, *Body, Eye, Candidate.Limit(Now, LastTarget, Desired, MaxTargetSpeed));
	// All packets processed during one server frame share one angular budget.
	const double Allowance = FMath::Min(45., RotationAllowance + FMath::Max(0., Now - LastRotationTime) * MaxRotationDegPerSec);
	FVector2D Delta = UsesWorldTargets() ? AngleChange(Angles, LastAngles) : FVector2D::ZeroVector;
	const double Requested = Delta.Size();
	if (Requested > Allowance) Delta *= Allowance / Requested;
	if (Body->UpdateGrip(Pawn, Id, Target, Delta))
	{
#if UE_BUILD_DEVELOPMENT
		AcceptedIntervals.Record(Now, 0, Sequence - LastSequence - 1);
#endif
		LastSequence = Sequence;
		LastAngles = Angles;
		LastRotationTime = Now;
		RotationAllowance = FMath::Max(0., Allowance - Requested);
		LastTarget = Target;
		MoveBudget = Candidate;
	}
}

void ULomTelekinesisComponent::ServerEndGrip_Implementation(uint32 Id)
{
	if (Id == ActiveId)
	{
		ReleaseServerGrip();
	}
}

void ULomTelekinesisComponent::ClientGripEnded_Implementation(uint32 Id, ALomTelekinesisBody* Body,
	uint32 Revision, int32 Count)
{
	// EndGrip may already have released the weak pointer, or started a new grip.
	if (IsValid(Body)) Body->ReceiveGripCount(Revision, Count);
	if (Id == LocalId)
	{
		ClearLocalGrip();
	}
}

void ULomTelekinesisComponent::ReleaseServerGrip()
{
	const uint32 ReleasedId = ActiveId;
#if UE_BUILD_DEVELOPMENT
	AcceptedIntervals.Finish(TEXT("accepted"), GetOwner(), ReleasedId);
#endif
	ALomTelekinesisBody* Body = ServerBody.Get();
	if (Body)
	{
		if (SendClock.IsDirect()) Body->RemoveTickPrerequisiteComponent(this);
		Body->ReleaseGrip(Cast<APawn>(GetOwner()), ActiveId);
	}
	ActiveId = 0;
	ServerBody.Reset();
	RefreshTick();
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (ReleasedId && Pawn && Pawn->IsPlayerControlled() && !Pawn->IsActorBeingDestroyed())
	{
		const bool bNotify = IsValid(Body) && Body->UsesTK11() && !Pawn->IsLocallyControlled();
		ClientGripEnded(ReleasedId, bNotify ? Body : nullptr, bNotify ? Body->GetGripRevision() : 0,
			bNotify ? Body->GetGripCount() : 0);
	}
	if (ReleasedId && !ActiveId)
	{
		OnServerGripEnded.Broadcast();
	}
}

void ULomTelekinesisComponent::RefreshTick()
{
	SetComponentTickEnabled(bHolding || ActiveId != 0);
}

void ULomTelekinesisComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	const APawn* Pawn = CastChecked<APawn>(GetOwner());
	if (ActiveId && (!ServerBody.IsValid() || !ServerBody->HasGrip(Pawn, ActiveId)))
	{
		ReleaseServerGrip();
	}
	if (ActiveId && Pawn->HasAuthority() && UsesWorldTargets())
	{
		// Remote grips have no local hold on the server. Check even between move
		// packets, against the accepted target and the actual mesh, not the pawn.
		const float BreakDistance = GetBreakDistance();
		const auto* Mesh = ServerBody->GetMesh();
		if (BreakDistance > 0.f && IsValid(Mesh)
			&& FVector::DistSquared(LastTarget, Mesh->GetComponentLocation()) > FMath::Square(double(BreakDistance)))
		{
			OnGripOutOfRange();
			return;
		}
	}
	if (!bHolding)
	{
		return;
	}
	if (!Pawn->IsLocallyControlled())
	{
		ClearLocalGrip(Pawn->HasAuthority() && ActiveId == LocalId);
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (!LocalBody.IsValid() || (!bConfirmed && Now >= ConfirmationDeadline))
	{
		EndGrip();
		return;
	}
	const int32 Slots = SendClock.Consume(Now);
	if (Slots > 0 || (bLocalResponse && bConfirmed))
	{
		FVector Origin, Direction;
		LocalView(*Pawn, Origin, Direction);
		float Distance = HoldDistance;
		if (GetPilotBody() || UsesWorldTargets())
		{
			// Keep the visible hold point under the crosshair even with an offset camera.
			FVector Delta = Origin + Direction * HoldDistance - Pawn->GetPawnViewLocation();
			if (LocalBody->UsesTK10() && (Slots || LocalBody->UsesTK11()))
			{
				// Sampling every client frame catches both ends of the idle camera cycle.
				// At floor reach its arc can exceed 3 cm and restart a settled spring.
				const double IdleRadius = bLocalResponse && LocalBody->UsesTK11() ? 4. : 3.;
				Delta = StableAim.Update(Pawn->GetControlRotation(), HoldDistance, Delta, IdleRadius);
			}
			Direction = Delta.GetSafeNormal();
			Distance = FMath::Clamp(static_cast<float>(Delta.Size()), MinHoldDistance, Reach);
		}
		// Local feedback follows the camera every frame, including frames without a network slot.
		if (bLocalResponse && bConfirmed)
		{
			const FVector Eye = Pawn->GetPawnViewLocation();
			LocalBody->UpdateLocalResponse(Pawn, LocalId,
				ClipVisibleTarget(*Pawn, *LocalBody.Get(), Eye, Eye + Direction * Distance), DeltaTime);
		}
		if (!Slots) return;
#if UE_BUILD_DEVELOPMENT
		SentIntervals.Record(Now, Slots - 1, 0);
#endif
		if (SendClock.IsDirect())
		{
			ApplyServerMove(LocalId, ++LocalSequence, Direction, Distance, PackAngles(LocalAngles));
		}
		else
		{
			ServerMoveGrip(LocalId, ++LocalSequence, Direction, static_cast<uint16>(FMath::RoundToInt(Distance)), PackAngles(LocalAngles));
		}
	}
}

void ULomTelekinesisComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	bGripShutdown = true;
	if (ActiveId)
	{
		ReleaseServerGrip();
	}
	ClearLocalGrip();
	Super::EndPlay(Reason);
}
