#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Misc/CoreDelegates.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"
#include "Serialization/BitWriter.h"
#include "Telekinesis/LomTK01Character.h"
#include "Telekinesis/LomTK01GameMode.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "Telekinesis/LomTelekinesisComponent.h"
#include "TimerManager.h"
#include "UObject/Package.h"

namespace LomTKBody
{
	bool SetTrialRate(ALomTelekinesisBody& Beam, int32 Hz);
	FVector TurnAcceleration(const FVector& ErrorRadians, const FVector& Spin, float Scale, float Step);
}

namespace LomTKTests
{
	// Confirm what is displayed even in NullRHI, where there are no rendered frames to inspect.
	bool CheckClientVisual(const ALomTelekinesisBody& Beam)
	{
		const bool bActive = Beam.IsVisualSmoothingEnabled() && Beam.GetGripCount() >= Beam.GetMinGrabbers();
		const FTransform Display = Beam.GetVisualTransform();
		TInlineComponentArray<UStaticMeshComponent*> Meshes(&Beam);
		int32 Visible = 0;
		bool bMatched = false;
		for (const UStaticMeshComponent* Mesh : Meshes)
		{
			if (!Mesh->IsRegistered() || !Mesh->IsVisible() || Mesh->IsA<USplineMeshComponent>()) continue;
			++Visible;
			bMatched = (Mesh != Beam.GetMesh()) == bActive && Mesh->GetComponentTransform().Equals(Display, 1.e-3);
		}
		const bool bAligned = Display.Equals(Beam.GetActorTransform(), 1.e-3);
		if (Visible == 1 && bMatched && Beam.IsActorTickEnabled() == bActive && (bActive || bAligned)) return true;
		UE_LOG(LogTemp, Warning, TEXT("TK01 visual state mismatch world=%s grips=%d expectedActive=%d tick=%d visible=%d matched=%d aligned=%d"),
			*Beam.GetWorld()->GetName(), Beam.GetGripCount(), bActive, Beam.IsActorTickEnabled(), Visible, bMatched, bAligned);
		return false;
	}

	// Both commands reset the same PIE arena. The last timer owns the run and its token.
	bool TryClaimArena(const TSharedRef<FString>& Command)
	{
		static TWeakPtr<FString> ActiveCommand;
		if (const auto Running = ActiveCommand.Pin())
		{
			UE_LOG(LogTemp, Warning, TEXT("TK01 cannot start %s while %s is running"), **Command, **Running);
			return false;
		}
		ActiveCommand = Command;
		return true;
	}

	static ALomTelekinesisBody* SpawnBody(UWorld* World, bool bHeavy, bool bPredictive)
	{
		const FTransform Spawn(FVector(300, 0, 100));
		ALomTelekinesisBody* Body = World->SpawnActorDeferred<ALomTelekinesisBody>(
			ALomTelekinesisBody::StaticClass(), Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Body)
		{
			Body->ConfigureTrial(bHeavy, bPredictive);
			Body->FinishSpawning(Spawn);
			// This test world never enters play. Apply the trial just as a normal spawn would.
			if (!Body->IsActorInitialized())
			{
				Body->PostInitializeComponents();
			}
		}
		return Body;
	}

	static APawn* SpawnPlayer(UWorld* World)
	{
		APawn* Pawn = World->SpawnActor<APawn>();
		APlayerController* Controller = World->SpawnActor<APlayerController>();
		if (Controller && Pawn)
		{
			Controller->Possess(Pawn);
			return Pawn->GetController() == Controller ? Pawn : nullptr;
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKSendClockTest, "Lom.Telekinesis.TargetCadence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKSendClockTest::RunTest(const FString& Parameters)
{
	// Count field bits before the RPC envelope, packet headers and any transport overhead.
	FBitWriter Payload(256, false);
	uint32 Id = 7, Sequence = 120;
	FVector_NetQuantizeNormal Direction(FVector(1., 2., 3.).GetSafeNormal());
	uint16 Distance = 245;
	bool bSerialized = false;
	Payload << Id << Sequence;
	Direction.NetSerialize(Payload, nullptr, bSerialized);
	Payload << Distance;
	TestTrue(TEXT("Move fields serialize"), bSerialized && !Payload.IsError());
	AddInfo(FString::Printf(TEXT("TK11 move fields: %lld bits per update before RPC framing"), Payload.GetNumBits()));

	LomTKInput::FSendClock Clock;
	for (const int32 Hz : {20, 30, 60})
	{
		const FString Label = FString::Printf(TEXT("%d Hz client "), Hz);
		Clock.Reset(120., false, true, Hz);
		TestFalse(Label + TEXT("uses network input even at frame rate"), Clock.IsDirect());
		TestEqual(Label + TEXT("no duplicate aim on the grip frame"), Clock.Consume(120.), 0);
		int32 Sends = 0;
		int32 OffPhase = 0;
		for (int32 Frame = 1; Frame <= 1200; ++Frame)
		{
			const double Now = 120. + Frame / 60. + (Frame % 2 ? -0.0009 : 0.0009);
			const int32 Slots = Clock.Consume(Now);
			if (Slots) ++Sends;
			if (Slots != (Frame % (60 / Hz) == 0 ? 1 : 0)) ++OffPhase;
		}
		TestEqual(Label + TEXT("sends over twenty seconds"), Sends, 20 * Hz);
		TestEqual(Label + TEXT("jitter does not shift phase"), OffPhase, 0);

		Clock.Reset(200., false, true, Hz);
		int32 DueSlots = 0;
		Sends = 0;
		for (int32 Frame = 1; Frame <= 12; ++Frame)
		{
			const double Now = 200. + Frame / 12.;
			const int32 Slots = Clock.Consume(Now);
			DueSlots += Slots;
			if (Slots) ++Sends;
			TestEqual(Label + TEXT("no catch-up RPC in the same frame"), Clock.Consume(Now), 0);
		}
		TestEqual(Label + TEXT("one send per slow frame"), Sends, 12);
		TestEqual(Label + TEXT("missed slots discarded"), DueSlots - Sends, Hz - 12);
		TestEqual(Label + TEXT("resumes at the next deadline"), Clock.Consume(201. + 1. / Hz), 1);
	}

	Clock.Reset(0., false, true);
	TestEqual(TEXT("Hitch consumes four slots at once"), Clock.Consume(0.243), 4);
	TestEqual(TEXT("No back-to-back send after a late frame"), Clock.Consume(0.250), 0);
	TestEqual(TEXT("Fresh aim after minimum separation"), Clock.Consume(0.272), 1);
	TestEqual(TEXT("Original phase restored"), Clock.Consume(0.300), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKGripRevisionTest, "Lom.Telekinesis.GripRevision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKGripRevisionTest::RunTest(const FString& Parameters)
{
	using LomTKInput::IsNewerRevision;
	TestFalse(TEXT("Initial state is not an update"), IsNewerRevision(0, 0));
	TestTrue(TEXT("First accepted grip"), IsNewerRevision(1, 0));
	TestTrue(TEXT("Late join near wrap"), IsNewerRevision(MAX_uint32, 0));
	TestFalse(TEXT("Zero never supersedes a live state"), IsNewerRevision(0, MAX_uint32));
	TestFalse(TEXT("Matching replication after acknowledgement"), IsNewerRevision(7, 7));
	TestTrue(TEXT("Re-grab can skip an intermediate release"), IsNewerRevision(9, 7));
	TestFalse(TEXT("Delayed release cannot undo the re-grab"), IsNewerRevision(8, 9));
	TestTrue(TEXT("Wrap skips zero"), IsNewerRevision(1, MAX_uint32));
	TestFalse(TEXT("Delayed pre-wrap update"), IsNewerRevision(MAX_uint32, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKStableAimTest, "Lom.Telekinesis.StableAim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKStableAimTest::RunTest(const FString& Parameters)
{
	LomTKInput::FStableAim Aim;
	const FVector Initial(245., 0., 0.);
	const FVector Bob(245., 0.4, 1.6);
	const FRotator Turn(0., 0.01, 0.);
	TestTrue(TEXT("First aim"), Aim.Update(FRotator::ZeroRotator, 245.f, Initial).Equals(Initial));
	TestTrue(TEXT("Idle sway"), Aim.Update(FRotator::ZeroRotator, 245.f, Bob).Equals(Initial));
	TestTrue(TEXT("Small intentional turn"), Aim.Update(Turn, 245.f, Bob).Equals(Bob));
	TestTrue(TEXT("Scroll"), Aim.Update(Turn, 246.f, Initial).Equals(Initial));
	const FVector Correction(245., 0., 5.);
	TestTrue(TEXT("Camera collision"), Aim.Update(Turn, 246.f, Correction).Equals(Correction));
	const FVector FloorBob = Correction + FVector(-1.68, 1.81, -1.77);
	TestTrue(TEXT("Idle floor camera cannot wake client prediction"), Aim.Update(Turn, 246.f, FloorBob, 4.).Equals(Correction));
	TestTrue(TEXT("A small turn still responds immediately"), Aim.Update(FRotator::ZeroRotator, 246.f, FloorBob, 4.).Equals(FloorBob));
	TestTrue(TEXT("Host retains the original camera tolerance"), Aim.Update(FRotator::ZeroRotator, 246.f, Correction).Equals(Correction));
	Aim = {};
	TestTrue(TEXT("Regrab"), Aim.Update(Turn, 246.f, Correction + FVector::UpVector).Equals(Correction + FVector::UpVector));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKHostTargetTest, "Lom.Telekinesis.HostTargetCadence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKHostTargetTest::RunTest(const FString& Parameters)
{
	LomTKInput::FSendClock Clock;
	LomTKInput::FMoveBudget Budget;
	constexpr float Speed = 1400.f;
	const FVector Far(5000., 0., 0.);
	for (const int32 Hz : {30, 60, 120})
	{
		const auto Check = [&](bool bAuthority, bool bTK10, int32 Expected, const TCHAR* Mode)
		{
			const FString Label = FString::Printf(TEXT("%s at %d FPS "), Mode, Hz);
			FVector Target = FVector::ZeroVector;
			Clock.Reset(12., bAuthority, bTK10);
			Budget.Reset(12., Target);
			TestEqual(Label + TEXT("uses the direct path only for the host"), Clock.IsDirect(), Expected == Hz);
			TestEqual(Label + TEXT("no movement on grip frame"), Clock.Consume(12.), 0);
			int32 Updates = 0, Duplicates = 0;
			for (int32 Frame = 1; Frame <= Hz; ++Frame)
			{
				const double Now = 12. + static_cast<double>(Frame) / Hz;
				if (Clock.Consume(Now))
				{
					++Updates;
					Target = Budget.Limit(Now, Target, Far, Speed);
				}
				Duplicates += Clock.Consume(Now);
			}
			TestEqual(Label + TEXT("updates per second"), Updates, Expected);
			TestEqual(Label + TEXT("no extra updates while time is paused"), Duplicates, 0);
			TestTrue(Label + TEXT("same one-second travel allowance"), Target.Equals(FVector(Speed, 0., 0.), 0.001));
		};
		Check(true, true, Hz, TEXT("TK10 host"));
		Check(false, true, 20, TEXT("TK10 client"));
		Check(true, false, 20, TEXT("TK09 host and arena"));
		Check(false, false, 20, TEXT("TK09 client and arena"));
	}
	Clock.Reset(20., true, true);
	TestEqual(TEXT("Host samples only the latest aim after a hitch"), Clock.Consume(20.23), 1);
	Clock.Reset(21., true, false);
	TestEqual(TEXT("Re-grabbing a baseline body restores the 20 Hz delay"), Clock.Consume(21.01), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMoveBudgetTest, "Lom.Telekinesis.ServerTargetSpeed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMoveBudgetTest::RunTest(const FString& Parameters)
{
	LomTKInput::FMoveBudget Budget;
	const FVector Start(10., 20., 30.);
	const FVector FarX = Start + FVector(1000., 0., 0.);
	const FVector FarY = Start + FVector(0., 1000., 0.);
	constexpr float Speed = 1000.f;
	Budget.Reset(10., Start);
	TestTrue(TEXT("Initial frame has no travel allowance"), Budget.Limit(10., Start, FarX, Speed).Equals(Start));
	const FVector First = Budget.Limit(10.05, Start, FarX, Speed);
	TestTrue(TEXT("50 ms permits 50 cm"), First.Equals(Start + FVector(50., 0., 0.)));
	const FVector Duplicate = Budget.Limit(10.05, First, FarX, Speed);
	TestTrue(TEXT("Same-frame input cannot add distance"), Duplicate.Equals(First));
	const FVector Latest = Budget.Limit(10.05, Duplicate, FarY, Speed);
	TestTrue(TEXT("Latest direction wins inside the original radius"), Latest.Equals(Start + FVector(0., 50., 0.)));
	const FVector Next = Budget.Limit(10.10, Latest, FarY, Speed);
	TestTrue(TEXT("Next frame starts at the last accepted target"), Next.Equals(Start + FVector(0., 100., 0.)));
	const FVector AfterHitch = Budget.Limit(10.32, Next, FarY, Speed);
	TestTrue(TEXT("Long frame remains limited to 100 ms"), AfterHitch.Equals(Next + FVector(0., 100., 0.)));
	Budget.Reset(11., FarX);
	TestTrue(TEXT("Re-grab clears the old travel allowance"), Budget.Limit(11., FarX, FarY, Speed).Equals(FarX));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTelekinesisGripsTest, "Lom.Telekinesis.SharedGrips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTelekinesisGripsTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	APawn* First = LomTKTests::SpawnPlayer(World);
	APawn* Second = LomTKTests::SpawnPlayer(World);
	ALomTelekinesisBody* Beam = LomTKTests::SpawnBody(World, true, false);
	if (!TestNotNull(TEXT("Player one"), First) || !TestNotNull(TEXT("Player two"), Second)
		|| !TestNotNull(TEXT("Beam"), Beam)) return false;

	const FVector Center = Beam->GetActorLocation();
	const FVector A = Center + FVector(0, -95, 0);
	const FVector B = Center + FVector(0, 95, 0);
	const FVector Pull(0, 60, 120);
	TestEqual(TEXT("Heavy quorum"), Beam->GetMinGrabbers(), 2);
	TestFalse(TEXT("Reject out-of-bounds anchor"), Beam->TryGrip(First, 1, Center + Pull, A));
	TestTrue(TEXT("First grip"), Beam->TryGrip(First, 1, A, A + Pull));
	TestFalse(TEXT("One player cannot meet quorum alone"), Beam->TryGrip(First, 2, B, B + Pull));
	Beam->Tick(1.f / 60.f);
	TestEqual(TEXT("Single player cannot carry"), Beam->GetLastForceCount(), 0);
	TestEqual(TEXT("Single player strains at the beam"), Beam->GetLastStrainCount(), 1);
	TestTrue(TEXT("Independent ID spaces"), Beam->TryGrip(Second, 1, B, B + Pull));
	Beam->ReleaseGrip(First, 2);
	TestFalse(TEXT("Stale update rejected"), Beam->UpdateGrip(Second, 2, B));
	TestEqual(TEXT("Stale release has no effect"), Beam->GetGripCount(), 2);
	Beam->Tick(1.f / 60.f);
	TestEqual(TEXT("Both grips exert force"), Beam->GetLastForceCount(), 2);
	TestEqual(TEXT("No strain with a full team"), Beam->GetLastStrainCount(), 0);
	TestNull(TEXT("Ownership stays with server"), Beam->GetOwner());
	Beam->SetActorRotation(FRotator(0, 90, 0), ETeleportType::TeleportPhysics);
	TestTrue(TEXT("Grip rotates with beam"), Beam->GetGripLocation(0).Equals(Center + FVector(95, 0, 0), 0.1));
	Second->GetController()->UnPossess();
	Beam->Tick(1.f / 60.f);
	TestEqual(TEXT("Unpossess removes exactly one grip"), Beam->GetGripCount(), 1);
	TestTrue(TEXT("Other grip remains"), Beam->HasGrip(First, 1));
	TestEqual(TEXT("Loss of quorum stops carrying"), Beam->GetLastForceCount(), 0);
	TestEqual(TEXT("The remaining grip strains"), Beam->GetLastStrainCount(), 1);
	Beam->SetActorLocation(FVector(1000, 0, 100), false, nullptr, ETeleportType::TeleportPhysics);
	Beam->Tick(1.f / 60.f);
	TestEqual(TEXT("Out of reach releases"), Beam->GetGripCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTelekinesisRotationTest, "Lom.Telekinesis.ManualRotation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTelekinesisRotationTest::RunTest(const FString& Parameters)
{
	using LomTKBody::TurnAcceleration;
	const FVector Zero = FVector::ZeroVector;
	const FVector Error = FVector::RightVector * FMath::DegreesToRadians(45.);
	constexpr float Dt = 1.f / 60.f;
	TestTrue(TEXT("Stationary with no error"), TurnAcceleration(Zero, Zero, 1.f, Dt).IsZero());
	TestTrue(TEXT("Heavier load accelerates more slowly"),
		TurnAcceleration(Error, Zero, .6f, Dt).Size() < TurnAcceleration(Error, Zero, 1.f, Dt).Size());
	for (const int32 Hz : {12, 30, 60, 120})
	{
		const float Step = 1.f / Hz;
		FVector Remaining = Error, Spin = Zero;
		double Peak = 0.;
		for (int32 Frame = 0; Frame < Hz; ++Frame)
		{
			Spin += TurnAcceleration(Remaining, Spin, .8f, Step) * Step;
			Peak = FMath::Max(Peak, Spin.Size());
			Remaining -= Spin * Step;
		}
		TestTrue(TEXT("Speed respects the per-load limit"), Peak <= FMath::DegreesToRadians(240.) * .8 + .001);
		TestTrue(TEXT("Converges without accumulating spin"), Remaining.Size() < .002 && Spin.Size() < .02);
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	APawn* First = LomTKTests::SpawnPlayer(World);
	APawn* Second = LomTKTests::SpawnPlayer(World);
	auto* Beam = LomTKTests::SpawnBody(World, true, false);
	if (!First || !Second || !Beam) return false;
	const FVector Center = Beam->GetActorLocation();
	const FVector A = Center - FVector(0, 95, 0), B = Center + FVector(0, 95, 0);
	const FVector2D Turn(25., 10.);
	if (!TestTrue(TEXT("First grip"), Beam->TryGrip(First, 1, A, A))) return false;
	Beam->UpdateGrip(First, 1, A, Turn);
	Beam->Tick(Dt);
	TestFalse(TEXT("One hand cannot rotate a heavy beam"), Beam->bTurning);
	if (!TestTrue(TEXT("Second grip"), Beam->TryGrip(Second, 1, B, B))) return false;
	Beam->Tick(Dt);
	TestFalse(TEXT("No latent rotation when quorum returns"), Beam->bTurning);
	TestFalse(TEXT("Stale angular input rejected"), Beam->UpdateGrip(First, 2, A, Turn));
	Beam->UpdateGrip(First, 1, A, Turn);
	Beam->UpdateGrip(Second, 1, B, -Turn);
	Beam->Tick(Dt);
	TestFalse(TEXT("Opposing commands cancel"), Beam->bTurning);
	Beam->UpdateGrip(First, 1, A, Turn);
	Beam->UpdateGrip(Second, 1, B, Turn);
	Beam->Tick(Dt);
	const FQuat Goal = FRotator(Turn.Y, 0., Turn.X).Quaternion();
	TestTrue(TEXT("Cooperative input applies the world roll and pitch once"), Beam->bTurning && Beam->TurnGoal.Equals(Goal, .0001));
	TestTrue(TEXT("Torque never writes the mesh transform"), Beam->GetActorQuat().Equals(FQuat::Identity, .0001));
	// This world does not advance Chaos. Supply the reached pose to verify the
	// unloaded spring after the manual control passes back to physical anchors.
	Beam->SetActorRotation(Goal, ETeleportType::TeleportPhysics);
	Beam->Tick(Dt);
	TestFalse(TEXT("Control stops at the target"), Beam->bTurning);
	for (int32 I = 0; I < 2; ++I)
	{
		const auto& Grip = Beam->Grips[I];
		TestTrue(TEXT("Off-centre springs do not undo the turn"),
			(Grip.SmoothedTarget + Grip.TargetOffset).Equals(Beam->GetGripLocation(I), .01));
	}
	Beam->UpdateGrip(First, 1, A, FVector2D(0., 30.));
	Beam->Tick(Dt);
	const FQuat Next = FRotator(30., 0., 0.).Quaternion() * Goal;
	TestTrue(TEXT("Second turn composes in world space"), Beam->bTurning && Beam->TurnGoal.Equals(Next, .0001));
	Beam->ReleaseGrip(Second, 1);
	TestFalse(TEXT("Loss of support ends the drive"), Beam->bTurning);
	TestTrue(TEXT("Unassisted grip keeps no spring bias"), Beam->Grips.Num() == 1 && Beam->Grips[0].TargetOffset.IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTelekinesisLightTest, "Lom.Telekinesis.LightCubeReplication",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTelekinesisLightTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	APawn* Pawn = LomTKTests::SpawnPlayer(World);
	if (!TestNotNull(TEXT("Player"), Pawn)) return false;
	for (bool bPredictive : {false, true})
	{
		ALomTelekinesisBody* Cube = LomTKTests::SpawnBody(World, false, bPredictive);
		if (!TestNotNull(TEXT("Cube"), Cube)) return false;
		TestTrue(TEXT("Movement replicated"), Cube->GetIsReplicated() && Cube->IsReplicatingMovement());
		TestTrue(TEXT("Engine replication mode"), Cube->GetPhysicsReplicationMode() == (bPredictive
			? EPhysicsReplicationMode::PredictiveInterpolation : EPhysicsReplicationMode::Default));
		TestEqual(TEXT("Light quorum"), Cube->GetMinGrabbers(), 1);
		const FVector Anchor = Cube->GetActorLocation();
		TestTrue(TEXT("One player grips"), Cube->TryGrip(Pawn, 1, Anchor, Anchor + FVector(0, 0, 100)));
		Cube->Tick(1.f / 60.f);
		TestEqual(TEXT("One player lifts"), Cube->GetLastForceCount(), 1);
		Cube->ReleaseGrip(Pawn, 1);
		TestEqual(TEXT("Released"), Cube->GetGripCount(), 0);
	}
	return true;
}

namespace LomTKTests
{
	// In-process PIE only. All input originates on the two remote clients.
	struct FTrial : TSharedFromThis<FTrial>
	{
		TSharedRef<FString> Command = MakeShared<FString>(TEXT("Lom.TK01.Trial"));
		TWeakObjectPtr<ALomTK01GameMode> Mode;
		TArray<TWeakObjectPtr<ULomTelekinesisComponent>> Hands;
		TWeakObjectPtr<ALomTK01Character> ServerPlayers[2];
		bool bPredictive = false;
		bool bSmooth = false;
		double StartDeadline = 0;
		int32 Stage = 0;
		int32 Hz = 30;
		FDelegateHandle Samples;
		struct FFrame
		{
			double Time;
			FVector Ends[5][2]; // Server, client physics 1/2, client visuals 1/2.

			void SetEnds(int32 Track, const FTransform& Pose)
			{
				// Half length is already in world cm. The mesh scale includes the cube's stretch.
				const FVector Axis = Pose.GetUnitAxis(EAxis::Y) * 150.;
				Ends[Track][0] = Pose.GetLocation() - Axis;
				Ends[Track][1] = Pose.GetLocation() + Axis;
			}

			double Separation(int32 A, int32 B) const
			{
				return FMath::Max(FVector::Dist(Ends[A][0], Ends[B][0]), FVector::Dist(Ends[A][1], Ends[B][1]));
			}
		};
		int32 VisualFrames[2] = {};
		bool bValidPresentation = true;
		TArray<FFrame> Frames;
		TArray<double> SpeedChanges;
		TArray<double> ServerSpeedChanges;
		FRepMovement LastMovement[2];
		int32 Updates[2] = {};
		int64 StartBytes = 0;
		int64 SentBytes = 0;
		TArray<double> CenterErrors;
		TArray<double> EndErrors;
		TArray<double> Angles;

		static ALomTelekinesisBody* FindBeam(UWorld* World)
		{
			for (TActorIterator<ALomTelekinesisBody> It(World); It; ++It)
			{
				if (It->GetMinGrabbers() == 2) return *It;
			}
			return nullptr;
		}

		// Whole server downlink, including both connections and unrelated replicated traffic.
		int64 TotalBytes() const
		{
			const UNetDriver* Driver = Mode->GetWorld()->GetNetDriver();
			if (!Driver || Driver->ClientConnections.Num() != 2) return -1;
			int64 Total = 0;
			for (const UNetConnection* Connection : Driver->ClientConnections)
			{
				Total += Connection->OutTotalBytes;
			}
			return Total;
		}

		// EndFrame samples all three worlds after simulation, once per rendered game frame.
		void SampleMotion()
		{
			if (!Mode.IsValid() || !Hands[0].IsValid() || !Hands[1].IsValid()) return;
			const ALomTelekinesisBody* Server = FindBeam(Mode->GetWorld());
			if (!Server) return;
			const ALomTelekinesisBody* Clients[] = {FindBeam(Hands[0]->GetWorld()), FindBeam(Hands[1]->GetWorld())};
			if (!Clients[0] || !Clients[1]) return;
			const double Now = Mode->GetWorld()->GetTimeSeconds();
			if (!Frames.IsEmpty() && Now <= Frames.Last().Time) return;
			FFrame& Frame = Frames.AddDefaulted_GetRef();
			Frame.Time = Now;
			const int64 Bytes = TotalBytes();
			if (Frames.Num() == 1) StartBytes = Bytes;
			SentBytes = StartBytes < 0 || Bytes < StartBytes ? -1 : Bytes - StartBytes;
			Frame.SetEnds(0, Server->GetActorTransform());
			for (int32 I = 0; I < 2; ++I)
			{
				const ALomTelekinesisBody* Client = Clients[I];
				Frame.SetEnds(I + 1, Client->GetActorTransform());
				Frame.SetEnds(I + 3, Client->GetVisualTransform());
				if (bValidPresentation && !CheckClientVisual(*Client)) bValidPresentation = false;
				if (Client->IsActorTickEnabled() && !Client->GetMesh()->IsVisible()) ++VisualFrames[I];
				const FRepMovement& Move = Client->GetReplicatedMovement();
				if (Frames.Num() > 1 && (Move.ServerFrame != LastMovement[I].ServerFrame
					|| Move.Location != LastMovement[I].Location || Move.Rotation != LastMovement[I].Rotation))
					++Updates[I];
				LastMovement[I] = Move;
				const FVector Offset = Server->GetActorLocation() - Client->GetActorLocation();
				const FVector HalfAxisDelta = (Server->GetActorRightVector() - Client->GetActorRightVector()) * 150.;
				CenterErrors.Add(Offset.Size());
				EndErrors.Add(FMath::Max((Offset + HalfAxisDelta).Size(), (Offset - HalfAxisDelta).Size()));
				Angles.Add(FMath::RadiansToDegrees(Server->GetActorQuat().AngularDistance(Client->GetActorQuat())));
			}
		}

		static double Jump(const FFrame& A, const FFrame& B, const FFrame& C, int32 Track)
		{
			double Result = 0;
			for (int32 J = 0; J < 2; ++J)
			{
				const FVector V0 = (B.Ends[Track][J] - A.Ends[Track][J]) / (B.Time - A.Time);
				const FVector V1 = (C.Ends[Track][J] - B.Ends[Track][J]) / (C.Time - B.Time);
				Result = FMath::Max(Result, (V1 - V0).Size());
			}
			return Result;
		}

		// Fit each track independently on the same overlapping interval for every lag.
		int32 FitLag(int32 Track, TArray<double>& Chosen) const
		{
			double Best = TNumericLimits<double>::Max();
			int32 BestLag = 0;
			for (int32 Lag = 0; Lag <= 200; Lag += 2)
			{
				TArray<double> Errors;
				double Sum = 0;
				int32 K = 1;
				for (const FFrame& Frame : Frames)
				{
					if (Frame.Time - Frames[0].Time < 0.2) continue;
					const double T = Frame.Time - Lag * 0.001;
					while (K + 1 < Frames.Num() && Frames[K].Time < T) ++K;
					const FFrame& A = Frames[K-1];
					const FFrame& B = Frames[K];
					const double Alpha = (T - A.Time) / (B.Time - A.Time);
					double Error = 0;
					for (int32 J = 0; J < 2; ++J)
					{
						const FVector Pos = FMath::Lerp(A.Ends[0][J], B.Ends[0][J], Alpha);
						Error = FMath::Max(Error, FVector::Dist(Pos, Frame.Ends[Track][J]));
					}
					Errors.Add(Error);
					Sum += Error * Error;
				}
				if (Sum < Best)
				{
					Best = Sum;
					BestLag = Lag;
					Chosen = MoveTemp(Errors);
				}
			}
			return BestLag;
		}

		bool ReportMotion()
		{
			if (Frames.Num() < 3 || Frames.Last().Time - Frames[0].Time <= 0.2)
			{
				UE_LOG(LogTemp, Warning, TEXT("TK01 visual insufficient paired motion samples"));
				return false;
			}
			const double Duration = Frames.Last().Time - Frames[0].Time;
			TArray<double> Residuals;
			int32 LagSum = 0;
			for (int32 N = 2; N < Frames.Num(); ++N)
			{
				ServerSpeedChanges.Add(Jump(Frames[N-2], Frames[N-1], Frames[N], 0));
			}
			for (int32 Client = 1; Client <= 2; ++Client)
			{
				const int32 Visual = Client + 2;
				TArray<double> PhysicsJumps, VisualJumps, PhysicsErrors, VisualErrors, Gaps;
				double MaxGap = 0;
				bool bMoved = false;
				for (int32 N = 0; N < Frames.Num(); ++N)
				{
					const FFrame& Frame = Frames[N];
					bMoved |= FVector::Dist(Frame.Ends[Client][0], Frames[0].Ends[Client][0]) > 1.
						|| FVector::Dist(Frame.Ends[Client][1], Frames[0].Ends[Client][1]) > 1.;
					PhysicsErrors.Add(Frame.Separation(0, Client));
					VisualErrors.Add(Frame.Separation(0, Visual));
					const double Gap = Frame.Separation(Client, Visual);
					Gaps.Add(Gap);
					MaxGap = FMath::Max(MaxGap, Gap);
					if (!FMath::IsFinite(Gap)) bValidPresentation = false;
					if (N >= 2)
					{
						PhysicsJumps.Add(Jump(Frames[N-2], Frames[N-1], Frame, Client));
						VisualJumps.Add(Jump(Frames[N-2], Frames[N-1], Frame, Visual));
					}
				}
				TArray<double> PhysicsAligned, VisualAligned;
				const int32 PhysicsLag = FitLag(Client, PhysicsAligned);
				const int32 VisualLag = FitLag(Visual, VisualAligned);
				LagSum += PhysicsLag;
				Residuals.Append(PhysicsAligned);
				SpeedChanges.Append(PhysicsJumps);
				const auto* ServerPawn = ServerPlayers[Client - 1].Get();
				const APlayerState* Peer = ServerPawn ? ServerPawn->GetPlayerState() : nullptr;
				UE_LOG(LogTemp, Display, TEXT("TK01 visual client=%d hz=%d frames=%d enabledFrames=%d ")
					TEXT("physicsJumpP95CmSec=%.2f visualJumpP95CmSec=%.2f gapP95Cm=%.2f gapMaxCm=%.2f ")
					TEXT("physicsEndP95Cm=%.2f visualEndP95Cm=%.2f physicsLagMs=%d visualLagMs=%d addedLagMs=%d ")
					TEXT("physicsAlignedP95Cm=%.2f visualAlignedP95Cm=%.2f peerRttMs=%.1f"),
					Client, Hz, Frames.Num(), VisualFrames[Client-1], P95(PhysicsJumps), P95(VisualJumps),
					P95(Gaps), MaxGap, P95(PhysicsErrors), P95(VisualErrors), PhysicsLag, VisualLag,
					VisualLag - PhysicsLag, P95(PhysicsAligned), P95(VisualAligned), Peer ? Peer->GetPingInMilliseconds() : -1.f);
				if (MaxGap > 11.1 || (bMoved && VisualFrames[Client-1] == Frames.Num() && MaxGap <= 1.e-3))
				{
					UE_LOG(LogTemp, Warning, TEXT("TK01 visual client=%d unexpected gapMaxCm=%.4f limitCm=11.1 moved=%d activeFrames=%d"),
						Client, MaxGap, bMoved, VisualFrames[Client-1]);
					bValidPresentation = false;
				}
			}
			UE_LOG(LogTemp, Display, TEXT("TK01 rate hz=%d fps=%.1f observedHz=%.2f jumpP95CmSec=%.2f lagMs=%.1f alignedEndP95Cm=%.2f outBytesSec=%.1f smooth=%d serverJumpP95CmSec=%.2f"),
				Hz, (Frames.Num()-1)/Duration, (Updates[0]+Updates[1])/(2*Duration),
				P95(SpeedChanges), LagSum*0.5, P95(Residuals), SentBytes < 0 ? -1. : SentBytes/Duration,
				bSmooth ? 1 : 0, P95(ServerSpeedChanges));
			return bValidPresentation;
		}

		static double P95(TArray<double>& Values)
		{
			Values.Sort();
			return Values.IsEmpty() ? -1. : Values[FMath::CeilToInt(0.95 * Values.Num()) - 1];
		}

		static FVector StartPosition(int32 Index)
		{
			return FVector(-360, Index == 0 ? -95 : 95, 100);
		}

		bool PositionPlayers()
		{
			UWorld* World = Mode->GetWorld();
			TArray<ALomTK01Character*> Players;
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				auto* Player = PC ? Cast<ALomTK01Character>(PC->GetPawn()) : nullptr;
				if (!Player || Player->GetController() != PC || !Player->GetPlayerState())
				{
					UE_LOG(LogTemp, Warning, TEXT("TK01 setup: server controller %s lacks a TK01 character or PlayerState"), *GetNameSafe(PC));
					return false;
				}
				Players.Add(Player);
			}
			if (Players.Num() != 2)
			{
				UE_LOG(LogTemp, Warning, TEXT("TK01 setup: expected two server players, found %d"), Players.Num());
				return false;
			}

			// Match both owning worlds before moving either pawn. PIE world order is not login order.
			for (int32 I = 0; I < 2; ++I)
			{
				const auto* Local = Cast<ALomTK01Character>(Hands[I]->GetOwner());
				const APlayerState* State = Local ? Local->GetPlayerState() : nullptr;
				if (State)
				{
					for (ALomTK01Character* Player : Players)
					{
						if (Player->GetPlayerState()->GetPlayerId() == State->GetPlayerId()) ServerPlayers[I] = Player;
					}
				}
				if (!ServerPlayers[I].IsValid() || (I == 1 && ServerPlayers[0] == ServerPlayers[1]))
				{
					UE_LOG(LogTemp, Warning, TEXT("TK01 setup: client %d has no unique server pawn, playerId=%d"),
						I, State ? State->GetPlayerId() : -1);
					return false;
				}
			}
			for (int32 I = 0; I < 2; ++I)
			{
				Hands[I]->EndGrip();
				auto* Local = CastChecked<ALomTK01Character>(Hands[I]->GetOwner());
				Local->GetCharacterMovement()->StopMovementImmediately();
				ALomTK01Character* Player = ServerPlayers[I].Get();
				Player->GetCharacterMovement()->StopMovementImmediately();
				// Fixed, clear arena slots. Either pawn may initially occupy the other's slot.
				if (!Player->TeleportTo(StartPosition(I), FRotator::ZeroRotator, false, true))
				{
					UE_LOG(LogTemp, Warning, TEXT("TK01 setup: teleport failed for %s to %s"),
						*Player->GetName(), *StartPosition(I).ToString());
					return false;
				}
				AController* Controller = Player->GetController();
				Controller->SetControlRotation(FRotator::ZeroRotator);
				Controller->ClientSetRotation(FRotator::ZeroRotator, true);
				Player->ForceNetUpdate();
			}
			StartDeadline = World->GetTimeSeconds() + 5.;
			return true;
		}

		bool AtStart(bool bLog) const
		{
			for (int32 I = 0; I < 2; ++I)
			{
				auto* Local = Hands[I].IsValid() ? Cast<ALomTK01Character>(Hands[I]->GetOwner()) : nullptr;
				for (ALomTK01Character* Player : {ServerPlayers[I].Get(), Local})
				{
					// The character capsule settles vertically after teleporting to Z=100.
					const FVector Slot = StartPosition(I);
					if (!Player || !Player->GetController() || (Player == Local && !Player->IsLocallyControlled())
						|| FVector::Dist2D(Player->GetActorLocation(), Slot) > 2.
						|| FMath::Abs(Player->GetActorLocation().Z - Slot.Z) > 15.
						|| Player->GetVelocity().Size() > 1.
						|| !Player->GetControlRotation().Equals(FRotator::ZeroRotator, 1.))
					{
						if (bLog)
						{
							UE_LOG(LogTemp, Warning, TEXT("TK01 setup timeout: %s %d pawn=%s controller=%s goal=%s pos=%s velocity=%s view=%s"),
								Player == Local ? TEXT("client") : TEXT("server"), I, *GetNameSafe(Player),
								Player ? *GetNameSafe(Player->GetController()) : TEXT("none"), *Slot.ToString(),
								Player ? *Player->GetActorLocation().ToString() : TEXT("none"),
								Player ? *Player->GetVelocity().ToString() : TEXT("none"),
								Player ? *Player->GetControlRotation().ToString() : TEXT("none"));
						}
						return false;
					}
				}
			}
			return true;
		}

		void Schedule(float Delay = 1.2f)
		{
			FTimerHandle Timer;
			Mode->GetWorld()->GetTimerManager().SetTimer(Timer,
				FTimerDelegate::CreateWeakLambda(Mode.Get(), [Self = AsShared()] { Self->Advance(); }), Delay, false);
		}

		bool CheckBeam(UWorld* World, int32 Count) const
		{
			if (ALomTelekinesisBody* It = FindBeam(World))
			{
				const FVector Position = It->GetActorLocation();
				UE_LOG(LogTemp, Display, TEXT("TK01 stage=%d world=%s grips=%d forces=%d pos=%s"),
					Stage, *World->GetPackage()->GetName(), It->GetGripCount(), It->GetLastForceCount(), *Position.ToString());
				auto Reject = [&](const TCHAR* Reason)
				{
					UE_LOG(LogTemp, Warning, TEXT("TK01 stage=%d world=%s reason=%s"), Stage, *World->GetName(), Reason);
					return false;
				};
				if (It->GetOwner()) return Reject(TEXT("unexpected beam owner"));
				if (It->GetGripCount() != Count) return Reject(TEXT("incorrect grip count"));
				if (World->GetNetMode() == NM_Client && !CheckClientVisual(*It))
					return Reject(TEXT("client visual mesh or tick did not follow quorum"));
				if (It->IsPredictive() != bPredictive || It->GetPhysicsReplicationMode() != (bPredictive
					? EPhysicsReplicationMode::PredictiveInterpolation : EPhysicsReplicationMode::Default))
					return Reject(TEXT("replication mode mismatch"));
				if (It->HasAuthority() && It->GetLastForceCount() != (Count == 2 ? 2 : 0))
					return Reject(TEXT("incorrect server force count"));
				// One player may shift the beam or raise one end, but its centre stays near the floor.
				if (Stage == 2 && !(Position.Z < 60)) return Reject(TEXT("solo beam lifted"));
				if (Stage == 4 && !(Position.Z > 90)) return Reject(TEXT("lift Z <= 90"));
				if (Stage == 5 && !(Position.Z > 90 && Position.Y > 30)) return Reject(TEXT("carry needs Z > 90 and Y > 30"));
				if (Stage == 6 && !(FMath::Abs(It->GetActorRightVector().X) > 0.15)) return Reject(TEXT("turn below threshold"));
				return true;
			}
			UE_LOG(LogTemp, Warning, TEXT("TK01 stage=%d world=%s beam missing"), Stage, *World->GetName());
			return false;
		}

		static void Aim(ULomTelekinesisComponent* Hand, double Rise, double Side)
		{
			APawn* Pawn = CastChecked<APawn>(Hand->GetOwner());
			const FVector Eye = Pawn->GetPawnViewLocation();
			const FVector Target(0, Eye.Y + Side, 15 + Rise);
			Pawn->GetController()->SetControlRotation((Target - Eye).Rotation());
		}

		bool BeginClientGrip(int32 Index)
		{
			if (Hands[Index]->BeginGrip()) return true;
			const auto* Pawn = CastChecked<APawn>(Hands[Index]->GetOwner());
			UE_LOG(LogTemp, Warning, TEXT("TK01 stage=%d client=%d BeginGrip failed eye=%s view=%s beam=%s"),
				Stage, Index, *Pawn->GetPawnViewLocation().ToString(), *Pawn->GetControlRotation().ToString(),
				*GetNameSafe(FindBeam(Pawn->GetWorld())));
			return false;
		}

		void Finish(bool bPassed)
		{
			FCoreDelegates::OnEndFrame.Remove(Samples);
			for (auto& Hand : Hands)
			{
				if (Stage > 0 && Hand.IsValid()) Hand->EndGrip();
			}
			if (bPassed || !CenterErrors.IsEmpty()) bPassed &= ReportMotion();
			if (!CenterErrors.IsEmpty())
			{
				const APlayerController* PC = Mode->GetWorld()->GetFirstPlayerController();
				const float Ping = PC && PC->PlayerState ? PC->PlayerState->GetPingInMilliseconds() : -1.f;
				UE_LOG(LogTemp, Display, TEXT("TK01 metrics mode=%s pingMs=%.1f n=%d p95CenterCm=%.2f p95EndCm=%.2f p95Deg=%.2f"),
					bPredictive ? TEXT("pi") : TEXT("default"), Ping, CenterErrors.Num(),
					P95(CenterErrors), P95(EndErrors), P95(Angles));
			}
			UE_LOG(LogTemp, Display, TEXT("TK01 trial mode=%s stage=%d %s"),
				bPredictive ? TEXT("pi") : TEXT("default"), Stage, bPassed ? TEXT("PASS") : TEXT("FAIL"));
		}

		void Advance()
		{
			if (Stage == 0)
			{
				const bool bExpired = Mode->GetWorld()->GetTimeSeconds() >= StartDeadline;
				if (!AtStart(bExpired))
				{
					if (bExpired) return Finish(false);
					return Schedule(0.1f);
				}
			}
			constexpr int32 Expected[] = {0, 0, 1, 2, 2, 2, 2, 1, 0};
			bool bValid = CheckBeam(Mode->GetWorld(), Expected[Stage]);
			for (auto& Hand : Hands)
			{
				APawn* Pawn = Hand.IsValid() ? Cast<APawn>(Hand->GetOwner()) : nullptr;
				bValid &= Pawn && Pawn->IsLocallyControlled() && Pawn->GetController()
					&& CheckBeam(Pawn->GetWorld(), Expected[Stage]);
			}
			if (!bValid)
			{
				UE_LOG(LogTemp, Warning, TEXT("TK01 stage=%d expected %d grips, valid local pawns and matching beam state in all worlds"), Stage, Expected[Stage]);
				return Finish(false);
			}

			switch (Stage)
			{
			case 0: for (auto& Hand : Hands) Aim(Hand.Get(), 0, 0); break;
			case 1:
				if (!BeginClientGrip(0)) return Finish(false);
				Aim(Hands[0].Get(), 140, 60);
				break;
			case 2:
				Aim(Hands[0].Get(), 0, 0);
				if (!BeginClientGrip(1)) return Finish(false);
				break;
			case 3:
				Samples = FCoreDelegates::OnEndFrame.AddSP(AsShared(), &FTrial::SampleMotion);
				for (auto& Hand : Hands) Aim(Hand.Get(), 195, 0);
				break;
			case 4: for (auto& Hand : Hands) Aim(Hand.Get(), 195, 85); break;
			case 5:
				Hands[0]->AdjustDistance(-75.f);
				Hands[1]->AdjustDistance(75.f);
				break;
			case 6:
				FCoreDelegates::OnEndFrame.Remove(Samples);
				Samples.Reset();
				Hands[1]->EndGrip();
				break;
			case 7: Hands[0]->EndGrip(); break;
			case 8: return Finish(true);
			}
			++Stage;
			Schedule();
		}
	};

	static void RunTrial(const TArray<FString>& Args)
	{
		if (!GEngine || Args.Num() > 2
			|| (Args.Num() && Args[0] != TEXT("pi") && Args[0] != TEXT("default") && Args[0] != TEXT("smooth"))
			|| (Args.Num() == 2 && (Args[0] != TEXT("default") || (Args[1] != TEXT("30") && Args[1] != TEXT("60")))))
		{
			UE_LOG(LogTemp, Warning, TEXT("TK01 run one trial at a time: Lom.TK01.Trial default [30|60], pi or smooth"));
			return;
		}
		TSharedRef<FTrial> Trial = MakeShared<FTrial>();
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!IsValid(World) || World->WorldType != EWorldType::PIE) continue;
			if (UGameplayStatics::GetCurrentLevelName(World, true) != TEXT("L_TK01")) continue;
			if (World->GetNetMode() == NM_DedicatedServer)
			{
				if (Trial->Mode.IsValid())
				{
					UE_LOG(LogTemp, Warning, TEXT("TK01 setup: multiple dedicated L_TK01 servers"));
					return;
				}
				Trial->Mode = World->GetAuthGameMode<ALomTK01GameMode>();
			}
			else if (World->GetNetMode() == NM_Client)
			{
				APlayerController* PC = World->GetFirstPlayerController();
				if (!PC || !PC->IsLocalController() || !PC->GetPawn()) continue;
				if (auto* Hand = PC->GetPawn()->FindComponentByClass<ULomTelekinesisComponent>())
				{
					Trial->Hands.Add(Hand);
				}
			}
		}
		if (!Trial->Mode.IsValid() || Trial->Hands.Num() != 2)
		{
			UE_LOG(LogTemp, Warning, TEXT("TK01 needs a dedicated L_TK01 PIE server and two ready local clients, server=%s clients=%d"),
				*GetNameSafe(Trial->Mode.Get()), Trial->Hands.Num());
			return;
		}
		if (!TryClaimArena(Trial->Command)) return;
		Trial->bPredictive = Args.Num() && Args[0] == TEXT("pi");
		Trial->bSmooth = Args.Num() && Args[0] == TEXT("smooth");
		Trial->Hz = Args.Num() == 2 ? FCString::Atoi(*Args[1]) : 30;
		if (!Trial->PositionPlayers()) return Trial->Finish(false);
		Trial->Mode->ResetTrial(Trial->bPredictive);
		if (!Trial->bPredictive)
		{
			auto* Beam = FTrial::FindBeam(Trial->Mode->GetWorld());
			if (!Beam || !LomTKBody::SetTrialRate(*Beam, Trial->Hz))
			{
				UE_LOG(LogTemp, Warning, TEXT("TK01 setup: cannot configure beam=%s hz=%d"), *GetNameSafe(Beam), Trial->Hz);
				return Trial->Finish(false);
			}
			if (Trial->bSmooth) Beam->SetTrialSmoothing(true);
		}
		Trial->Schedule();
	}

	static FAutoConsoleCommand TrialCommand(TEXT("Lom.TK01.Trial"),
		TEXT("Reset both TK01 players and run a two-client test. Args: default [30|60], pi or smooth (Default 30 Hz)"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunTrial));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKVisualMetricsTest, "Lom.Telekinesis.VisualMetrics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKVisualMetricsTest::RunTest(const FString& Parameters)
{
	using FTrial = LomTKTests::FTrial;
	FTrial Trial;
	// Constant 100 cm/s travel with delays that fall between sample times.
	for (int32 N = 0; N <= 50; ++N)
	{
		FTrial::FFrame& Frame = Trial.Frames.AddDefaulted_GetRef();
		Frame.Time = N * 0.02;
		const double DelaysCm[] = {0., 3., 5., 7., 9.};
		for (int32 Track = 0; Track < 5; ++Track)
		{
			const FVector Center(100. * Frame.Time - DelaysCm[Track], 0., 0.);
			Frame.SetEnds(Track, FTransform(FQuat::Identity, Center, FVector(0.3, 3., 0.3)));
		}
	}
	const FTrial::FFrame& Last = Trial.Frames.Last();
	TestEqual(TEXT("World half length"), Last.Ends[3][1].Y, 150.);
	TestEqual(TEXT("Same-frame gap"), Last.Separation(1, 3), 4.);
	TestTrue(TEXT("Uniform travel"), FTrial::Jump(Trial.Frames[0], Trial.Frames[1], Trial.Frames[2], 3) < 1.e-6);
	for (int32 Track = 1; Track <= 4; ++Track)
	{
		TArray<double> Errors;
		TestEqual(TEXT("Independent lag in ms"), Trial.FitLag(Track, Errors), 10 + 20 * Track);
		TestTrue(TEXT("Aligned endpoints coincide"), !Errors.IsEmpty() && FTrial::P95(Errors) < 1.e-6);
	}
	return true;
}

#endif
