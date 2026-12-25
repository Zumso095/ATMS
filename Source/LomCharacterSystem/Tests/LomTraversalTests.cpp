#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "Character/LomCharacter.h"
#include "Character/LomCharacterMovementComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayEffect.h"
#include "Traversal/LomLadder.h"
#include "Traversal/LomTraversalComponent.h"
#include "Traversal/LomTraversalRules.h"
#include "Traversal/LomZipline.h"

namespace LomTraversalTest
{
	constexpr double Dt = 1. / 60.;
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	FLomLadderRail MakeRail()
	{
		FLomLadderRail Rail;
		Rail.Base = FVector(50., 0., 0.);
		Rail.ExitOffset = FVector(-110., 0., 0.);
		Rail.MinAlong = 90.;
		Rail.MaxAlong = 490.;
		return Rail;
	}

	/** Game world without a map. Characters have no controller and take input directly. */
	struct FScene
	{
		UWorld* World = nullptr;

		FScene()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false);
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			// Without a game mode UWorld::BeginPlay starts nothing, and components would never tick.
			World->GetWorldSettings()->NotifyBeginPlay();
		}

		~FScene()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}

		ALomCharacter* AddCharacter(const FVector& Location)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ALomCharacter* Character = World->SpawnActor<ALomCharacter>(Location, FRotator::ZeroRotator, Params);
			Character->GetCharacterMovement()->bRunPhysicsWithNoController = true;
			Character->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
			ULomTraversalComponent* Traversal = NewObject<ULomTraversalComponent>(Character);
			Character->AddInstanceComponent(Traversal);
			Traversal->RegisterComponent();
			return Character;
		}

		void Tick(double Seconds, TFunctionRef<void()> BeforeFrame = [] {})
		{
			for (int32 Frame = FMath::RoundToInt(Seconds / Dt); Frame > 0; --Frame)
			{
				BeforeFrame();
				++GFrameCounter;
				World->Tick(LEVELTICK_All, static_cast<float>(Dt));
			}
		}
	};

	ULomTraversalComponent* GetTraversal(const AActor* Actor)
	{
		return Actor->FindComponentByClass<ULomTraversalComponent>();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalInputTest, "Lom.Traversal.Rules.InputAndView", LomTraversalTest::Flags)
bool FLomTraversalInputTest::RunTest(const FString& Parameters)
{
	using namespace LomTraversal;
	for (const double Yaw : { 0., 100., -100., 180. })
	{
		const FRotator View(0., Yaw, 0.);
		const FVector Forward = View.Vector();
		const FVector Right = FRotationMatrix(View).GetUnitAxis(EAxis::Y);
		TestEqual(TEXT("W climbs up for any direction"), static_cast<int32>(GetClimbInput(Forward, Yaw)), 1);
		TestEqual(TEXT("S climbs down for any direction"), static_cast<int32>(GetClimbInput(-Forward, Yaw)), -1);
		TestEqual(TEXT("Strafing does nothing"), static_cast<int32>(GetClimbInput(Right, Yaw)), 0);
	}
	TestEqual(TEXT("No input"), static_cast<int32>(GetClimbInput(FVector::ZeroVector, 0.)), 0);

	TestEqual(TEXT("View inside the limit"), LimitViewYaw(80., 0., 100., 10.), 80.);
	TestEqual(TEXT("View returns to the limit"), LimitViewYaw(105., 0., 100., 10.), 100.);
	TestEqual(TEXT("View returns gradually"), LimitViewYaw(170., 0., 100., 10.), 160.);
	TestEqual(TEXT("Limit works across 180 degrees"), LimitViewYaw(-75., 180., 100., 10.), -80.);
	TestEqual(TEXT("Zero means no limit"), LimitViewYaw(170., 0., 0., 10.), 170.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalLadderRulesTest, "Lom.Traversal.Rules.Ladder", LomTraversalTest::Flags)
bool FLomTraversalLadderRulesTest::RunTest(const FString& Parameters)
{
	using namespace LomTraversal;
	const FLomLadderRail Rail = LomTraversalTest::MakeRail();
	const double Dt = LomTraversalTest::Dt;
	const auto Step = [&](const FVector& Location, int8 Input) { return StepLadder(Rail, Location, Input, 200., 600., {}, 185., Dt); };

	TestEqual(TEXT("Closest point keeps the height"), Rail.GetClosestPoint(FVector(200., 80., 300.)), FVector(50., 0., 300.));
	TestEqual(TEXT("Closest point below"), Rail.GetClosestPoint(FVector(50., 0., 0.)).Z, 90.);
	TestEqual(TEXT("Closest point above"), Rail.GetClosestPoint(FVector(50., 0., 900.)).Z, 490.);

	TestEqual(TEXT("Up"), Step(FVector(50., 0., 300.), 1).Delta, FVector(0., 0., 200. * Dt));
	TestEqual(TEXT("Down"), Step(FVector(50., 0., 300.), -1).Delta, FVector(0., 0., -200. * Dt));
	TestTrue(TEXT("Hangs without input"), Step(FVector(50., 0., 300.), 0).Delta.IsNearlyZero());
	TestEqual(TEXT("Attaching is limited by speed"), Step(FVector(250., 0., 300.), 0).Delta, FVector(-600. * Dt, 0., 0.));

	TestTrue(TEXT("Waits at the top without input"), !Step(FVector(50., 0., 490.), 0).bReachedTop);
	FVector Location(50., 0., 490.);
	bool bReached = false;
	for (int32 Frame = 0; Frame < 60 && !bReached; ++Frame)
	{
		const FLadderStep Next = Step(Location, 1);
		Location += Next.Delta;
		bReached = Next.bReachedTop;
	}
	TestTrue(TEXT("Climbs over the top"), bReached);
	TestTrue(TEXT("Stands on the platform"), Location.Equals(FVector(-60., 0., 490.), 1.));
	TestTrue(TEXT("Steps off at the bottom"), Step(FVector(50., 0., 90.), -1).bReachedBottom);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalSharingTest, "Lom.Traversal.Rules.Sharing", LomTraversalTest::Flags)
bool FLomTraversalSharingTest::RunTest(const FString& Parameters)
{
	using namespace LomTraversal;
	const double Above[] = { 300. };
	TestEqual(TEXT("Stops below another player"), LimitByOthers(100., 130., Above, 185.), 115.);
	TestEqual(TEXT("Never pushed back when already too close"), LimitByOthers(200., 210., Above, 185.), 200.);
	TestEqual(TEXT("May always move away"), LimitByOthers(200., 190., Above, 185.), 190.);
	TestEqual(TEXT("Stops above another player"), LimitByOthers(500., 400., Above, 185.), 485.);
	TestFalse(TEXT("Place is taken"), IsPlaceFree(200., Above, 185.));
	TestTrue(TEXT("Place is free"), IsPlaceFree(100., Above, 185.));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalZiplineRulesTest, "Lom.Traversal.Rules.Zipline", LomTraversalTest::Flags)
bool FLomTraversalZiplineRulesTest::RunTest(const FString& Parameters)
{
	using namespace LomTraversal;
	const double Dt = LomTraversalTest::Dt;
	FLomZiplineRail Rail;
	Rail.Direction = FVector(0.8, 0., -0.6);
	Rail.Length = 5000.;

	FVector Location = FVector::ZeroVector;
	FVector Velocity = FVector::ZeroVector;
	double LastSpeed = 0.;
	bool bEnd = false;
	int32 Frames = 0;
	for (; Frames < 1200 && !bEnd; ++Frames)
	{
		const FZiplineStep Step = StepZipline(Rail, Location, Velocity, 300., 400., 1200., 600., {}, 100., Dt);
		if (Step.Speed < LastSpeed || Step.Speed > 1200.)
		{
			AddError(FString::Printf(TEXT("Speed %.1f after %.1f"), Step.Speed, LastSpeed));
			break;
		}
		if (Frames == 0)
		{
			TestTrue(TEXT("Starts slowly"), Step.Speed < 320.);
		}
		LastSpeed = Step.Speed;
		Location += Step.Delta;
		Velocity = Rail.Direction * Step.Speed;
		bEnd = Step.bReachedEnd;
	}
	TestTrue(TEXT("Reaches B"), bEnd);
	TestEqual(TEXT("Reaches the maximum speed"), LastSpeed, 1200.);
	TestTrue(TEXT("Stops exactly at B"), Location.Equals(Rail.Direction * Rail.Length, 0.1));

	TestTrue(TEXT("Running uphill does not move the rider up"),
		StepZipline(Rail, FVector::ZeroVector, -Rail.Direction * 900., 300., 400., 1200., 600., {}, 100., Dt).Speed > 0.);
	const double Ahead[] = { 100. };
	TestEqual(TEXT("Waits for the rider ahead"),
		StepZipline(Rail, FVector::ZeroVector, Rail.Direction * 900., 300., 400., 1200., 600., Ahead, 100., Dt).Speed, 0.);

	TestEqual(TEXT("Moving item"), GetItemHitSpeed(FVector(500., 0., 0.), FVector::ZeroVector, 2., FVector::ZeroVector), 500.);
	TestEqual(TEXT("Item stopped by the hit"), GetItemHitSpeed(FVector::ZeroVector, FVector(1200., 0., 0.), 2., FVector::ZeroVector), 600.);
	TestEqual(TEXT("Rider hits a resting item"), GetItemHitSpeed(FVector::ZeroVector, FVector(1200., 0., 0.), 2., FVector(-600., 0., 0.)), 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalLadderClimbTest, "Lom.Traversal.World.Ladder", LomTraversalTest::Flags)
bool FLomTraversalLadderClimbTest::RunTest(const FString& Parameters)
{
	LomTraversalTest::FScene Scene;
	ALomLadder* Ladder = Scene.World->SpawnActor<ALomLadder>();
	ALomCharacter* Character = Scene.AddCharacter(FVector(120., 0., 200.));
	ULomTraversalComponent* Traversal = LomTraversalTest::GetTraversal(Character);
	UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	const FVector Forward = FVector::ForwardVector;

	Movement->Velocity = FVector(0., 0., -1500.);
	if (!TestTrue(TEXT("A falling character catches the ladder"), Ladder->StartTraversal(Character))) return false;
	TestTrue(TEXT("The fall ends"), Movement->Velocity.IsNearlyZero());
	TestFalse(TEXT("Can't start twice"), Ladder->StartTraversal(Character));
	Scene.Tick(0.5);
	TestTrue(TEXT("On the ladder"), Traversal->IsOnLadder());
	TestTrue(TEXT("Pulled to the ladder at the same height"), Character->GetActorLocation().Equals(FVector(50., 0., 200.), 2.));
	TestTrue(TEXT("Faces the wall"), FMath::Abs(FRotator::NormalizeAxis(Character->GetActorRotation().Yaw - 180.)) < 1.);

	// The game builds input from the body axes in the same way.
	const auto Climb = [&] { Character->AddMovementInput(Character->GetActorForwardVector()); };
	const auto Strafe = [&] { Character->AddMovementInput(Character->GetActorRightVector()); };
	const double Before = Character->GetActorLocation().Z;
	Scene.Tick(0.5, Strafe);
	TestTrue(TEXT("Strafing does not move"), Character->GetActorLocation().Equals(FVector(50., 0., Before), 1.));
	Scene.Tick(0.5, Climb);
	TestTrue(TEXT("Climb speed"), FMath::IsNearlyEqual(Character->GetActorLocation().Z - Before, 100., 8.));

	// A second player below is stopped, not pushed and does not push.
	ALomCharacter* Second = Scene.AddCharacter(FVector(50., 0., 95.));
	TestTrue(TEXT("Free place below"), Ladder->StartTraversal(Second));
	Scene.Tick(1., [&] { Second->AddMovementInput(Second->GetActorForwardVector()); });
	const double Gap = Character->GetActorLocation().Z - Second->GetActorLocation().Z;
	TestTrue(TEXT("Capsules do not overlap"), Gap >= Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 2.);
	TestTrue(TEXT("The upper player stays"), FMath::IsNearlyEqual(Character->GetActorLocation().Z - Before, 100., 8.));

	// Knocked off in the air: no second grab before landing.
	LomTraversalTest::GetTraversal(Second)->KnockOff();
	TestTrue(TEXT("Falls"), Second->GetCharacterMovement()->IsFalling());
	TestNull(TEXT("Target cleared"), LomTraversalTest::GetTraversal(Second)->GetTarget());
	Scene.Tick(0.45);
	Second->SetActorLocation(FVector(50., 0., 95.));
	TestFalse(TEXT("No grab after a knock-off"), Ladder->StartTraversal(Second));
	Second->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	Second->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
	TestTrue(TEXT("Grab works again after landing"), Ladder->StartTraversal(Second));
	Second->Destroy();

	Scene.Tick(2.5, [&] { if (Traversal->IsOnLadder()) Climb(); });
	TestFalse(TEXT("Left at the top"), Traversal->IsOnLadder());
	TestTrue(TEXT("Moved over the platform"), Character->GetActorLocation().X < -50.);
	TestNull(TEXT("Ladder is free"), Traversal->GetTarget());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalZiplineRideTest, "Lom.Traversal.World.Zipline", LomTraversalTest::Flags)
bool FLomTraversalZiplineRideTest::RunTest(const FString& Parameters)
{
	LomTraversalTest::FScene Scene;
	ALomZipline* Zipline = Scene.World->SpawnActor<ALomZipline>(FVector(0., 0., 5000.), FRotator::ZeroRotator);
	Zipline->EndPoint = FVector(3000., 0., 500.);
	const FVector Top(0., 0., 4900.);
	ALomCharacter* Character = Scene.AddCharacter(Top);
	ULomTraversalComponent* Traversal = LomTraversalTest::GetTraversal(Character);

	TestFalse(TEXT("Can't ride up"), Zipline->StartTraversal(Character));
	Zipline->EndPoint = FVector(3000., 0., -500.);
	Character->SetActorLocation(Top + FVector(2000., 0., 0.));
	TestFalse(TEXT("Only from the upper point"), Zipline->StartTraversal(Character));
	Character->SetActorLocation(Top);
	if (!TestTrue(TEXT("Starts at A"), Zipline->StartTraversal(Character))) return false;

	Scene.Tick(0.5);
	const double Early = Character->GetVelocity().Size();
	Scene.Tick(0.5);
	const double Late = Character->GetVelocity().Size();
	TestTrue(TEXT("On the zipline"), Traversal->IsOnZipline());
	TestTrue(TEXT("Accelerates gradually"), Late > Early + 150. && Late < 800.);

	Traversal->RequestRelease();
	Scene.Tick(LomTraversalTest::Dt);
	TestTrue(TEXT("Falls after release"), Character->GetCharacterMovement()->IsFalling());
	const double Kept = Character->GetVelocity().X;
	TestTrue(TEXT("Keeps a part of the speed"), Kept > Late * 0.4 && Kept < Late * 0.75);

	Scene.Tick(0.5);
	Character->GetCharacterMovement()->StopMovementImmediately();
	Character->SetActorLocation(Top);
	if (!TestTrue(TEXT("Rides again"), Zipline->StartTraversal(Character))) return false;
	Scene.Tick(6., [&] { if (!Traversal->IsOnZipline()) Character->GetCharacterMovement()->DisableMovement(); });
	TestNull(TEXT("Let go at B"), Traversal->GetTarget());
	TestTrue(TEXT("Rode to B"), Character->GetActorLocation().X > 2900.);
	return true;
}

/** A rope hung too low over the platform: the riding path is under the floor. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalZiplineLowRopeTest, "Lom.Traversal.World.ZiplineLowRope", LomTraversalTest::Flags)
bool FLomTraversalZiplineLowRopeTest::RunTest(const FString& Parameters)
{
	LomTraversalTest::FScene Scene;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Cube"), Cube)) return false;
	// Platform with its top at 406 and its edge at X = 150.
	AStaticMeshActor* Floor = Scene.World->SpawnActor<AStaticMeshActor>(FVector(-350., 0., 396.), FRotator::ZeroRotator);
	Floor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);
	Floor->GetStaticMeshComponent()->SetWorldScale3D(FVector(10., 10., 0.2));
	Floor->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));

	ALomZipline* Zipline = Scene.World->SpawnActor<ALomZipline>(FVector(0., 0., 500.), FRotator::ZeroRotator);
	Zipline->EndPoint = FVector(1381., 0., -300.);
	Zipline->StartSpeed = 100.f;
	Zipline->MaxSpeed = 100.f;
	ALomCharacter* Character = Scene.AddCharacter(FVector(0., 0., 406. + 95.));
	Scene.Tick(0.5);
	const double StartX = Character->GetActorLocation().X;
	if (!TestTrue(TEXT("Starts"), Zipline->StartTraversal(Character))) return false;

	double LastX = StartX;
	double WorstStep = 0.;
	Scene.Tick(4., [&]
	{
		const double X = Character->GetActorLocation().X;
		WorstStep = FMath::Min(WorstStep, X - LastX);
		LastX = X;
	});
	TestTrue(FString::Printf(TEXT("Never dragged back (worst step %.3f cm)"), WorstStep), WorstStep > -0.05);
	TestTrue(FString::Printf(TEXT("Rides at about the set speed (%.0f cm in 4 s)"), LastX - StartX), LastX - StartX > 300. && LastX - StartX < 480.);
	TestTrue(TEXT("Still on the zipline"), LomTraversalTest::GetTraversal(Character)->IsOnZipline());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalZiplineCatchTest, "Lom.Traversal.World.ZiplineCatch", LomTraversalTest::Flags)
bool FLomTraversalZiplineCatchTest::RunTest(const FString& Parameters)
{
	LomTraversalTest::FScene Scene;
	ALomZipline* Zipline = Scene.World->SpawnActor<ALomZipline>(FVector(0., 0., 5000.), FRotator::ZeroRotator);
	Zipline->EndPoint = FVector(3000., 0., -500.);
	ALomCharacter* Character = Scene.AddCharacter(FVector::ZeroVector);
	UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	const FLomZiplineRail Rail = Zipline->GetRail();
	const FVector Middle = Rail.Start + Rail.Direction * 1500.;

	const FVector Near = Middle - FVector(0., 0., 50.);
	Character->SetActorLocation(Near);
	Movement->SetMovementMode(MOVE_Walking);
	TestFalse(TEXT("Not from the ground"), Zipline->CanCatch(*Character));
	Movement->SetMovementMode(MOVE_Falling);
	const auto CatchesFrom = [&](const FVector& Location)
	{
		Character->SetActorLocation(Location);
		return Zipline->CanCatch(*Character);
	};
	// This character is a remote player seen by the server: 60 cm of network slack is added to RopeReach.
	TestTrue(TEXT("In the air near the rope"), CatchesFrom(Near) && Zipline->CanUse(Character));
	TestFalse(TEXT("Too far below"), CatchesFrom(Middle - FVector(0., 0., 150.)));
	TestFalse(TEXT("The rope is below the body"), CatchesFrom(Middle + FVector(0., 0., 260.)));
	TestFalse(TEXT("Too far to the side"), CatchesFrom(Near + FVector(0., 150., 0.)));
	TestFalse(TEXT("Jumping beside A, inside its key radius"), CatchesFrom(Rail.Start + FVector(0., 200., 0.)));
	TestTrue(TEXT("That radius still works for the key at A"), Zipline->IsInReach(*Character));
	TestFalse(TEXT("Jumping behind A"), CatchesFrom(Rail.Start - Rail.Direction.GetSafeNormal2D() * 200.));
	TestFalse(TEXT("Nothing left to ride"), CatchesFrom(Rail.Start + Rail.Direction * (Rail.Length - 50.)));
	Zipline->RopeReach = 0.f;
	TestFalse(TEXT("Can be switched off"), CatchesFrom(Near));
	Zipline->RopeReach = 60.f;

	Movement->Velocity = FVector(700., 0., -200.);
	if (!TestTrue(TEXT("Catches the rope"), Zipline->StartTraversal(Character))) return false;
	TestTrue(TEXT("Keeps the speed along the rope"), FMath::IsNearlyEqual(Character->GetVelocity().Size(), 700. * Rail.Direction.X - 200. * Rail.Direction.Z, 1.));
	const double StartX = Character->GetActorLocation().X;
	Scene.Tick(0.5, [&] { Character->AddMovementInput(Character->GetActorForwardVector()); });
	TestTrue(TEXT("Rides on from this place"), Character->GetActorLocation().X > StartX + 300.);
	TestTrue(TEXT("Pulled up to the rope"), FMath::Abs((Character->GetActorLocation() - Rail.Start) .Z - Rail.Direction.Z * Rail.GetAlong(Character->GetActorLocation())) < 2.);
	TestTrue(TEXT("Movement keys give no acceleration, so no walking animation"), Movement->GetCurrentAcceleration().IsNearlyZero());
	return true;
}

/** Death switches movement and capsule collision off (CH_Allien.DeathMC). The body must still come down. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalDeadBodyTest, "Lom.Traversal.World.DeadBody", LomTraversalTest::Flags)
bool FLomTraversalDeadBodyTest::RunTest(const FString& Parameters)
{
	LomTraversalTest::FScene Scene;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Cube"), Cube)) return false;
	AStaticMeshActor* Floor = Scene.World->SpawnActor<AStaticMeshActor>(FVector(0., 0., -50.), FRotator::ZeroRotator);
	Floor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);
	Floor->GetStaticMeshComponent()->SetWorldScale3D(FVector(20., 20., 1.));
	Floor->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));

	ALomLadder* Ladder = Scene.World->SpawnActor<ALomLadder>();
	ALomCharacter* Character = Scene.AddCharacter(FVector(50., 0., 350.));
	const double HalfHeight = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	if (!TestTrue(TEXT("On the ladder"), Ladder->StartTraversal(Character))) return false;
	Scene.Tick(0.3);
	const double Before = Character->GetActorLocation().Z;

	// Same order as DeathMC: movement goes off while the character is still attached.
	Character->GetCharacterMovement()->StopMovementImmediately();
	Character->GetCharacterMovement()->DisableMovement();
	Character->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	TestNull(TEXT("Death releases the ladder"), LomTraversalTest::GetTraversal(Character)->GetTarget());
	Scene.Tick(0.5);
	TestTrue(TEXT("Disabled but alive (caught): stays"), FMath::IsNearlyEqual(Character->GetActorLocation().Z, Before, 1.));

	const FGameplayTag Death = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Death"));
	Character->GetAbilitySystemComponent()->AddLooseGameplayTag(Death);
	Scene.Tick(0.2);
	const double Falling = Character->GetActorLocation().Z;
	TestTrue(TEXT("Falls, not teleports"), Falling < Before - 5. && Falling > HalfHeight + 50.);
	Scene.Tick(1.5);
	TestTrue(TEXT("Lies on the floor"), FMath::IsNearlyEqual(Character->GetActorLocation().Z, HalfHeight, 3.));

	// Revived and killed in the air once more.
	Character->GetAbilitySystemComponent()->RemoveLooseGameplayTag(Death);
	Scene.Tick(0.1);
	Character->SetActorLocation(FVector(300., 0., 400.));
	Character->GetAbilitySystemComponent()->AddLooseGameplayTag(Death);
	Scene.Tick(2.);
	TestTrue(TEXT("Falls the second time too"), FMath::IsNearlyEqual(Character->GetActorLocation().Z, HalfHeight, 3.));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalLadderAccessTest, "Lom.Traversal.World.LadderAccess", LomTraversalTest::Flags)
bool FLomTraversalLadderAccessTest::RunTest(const FString& Parameters)
{
	LomTraversalTest::FScene Scene;
	ALomLadder* Ladder = Scene.World->SpawnActor<ALomLadder>();
	ALomCharacter* Character = Scene.AddCharacter(FVector(120., 0., 100.));
	const double HalfHeight = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const auto CanUseFrom = [&](double X, double Feet)
	{
		Character->SetActorLocation(FVector(X, 0., Feet + HalfHeight));
		return Ladder->CanUse(Character);
	};

	TestTrue(TEXT("In front, on the floor"), CanUseFrom(120., 0.));
	TestFalse(TEXT("Behind, on the floor"), CanUseFrom(-80., 0.));
	TestFalse(TEXT("The server refuses from behind too"), Ladder->StartTraversal(Character));
	TestFalse(TEXT("Behind, halfway up"), CanUseFrom(-80., 200.));
	TestTrue(TEXT("From the platform"), CanUseFrom(-80., Ladder->Height));

	TestTrue(TEXT("Bottom at the limit"), CanUseFrom(100., -95.));
	TestFalse(TEXT("Bottom too high"), CanUseFrom(100., -105.));
	TestFalse(TEXT("The server refuses a high ladder too"), Ladder->StartTraversal(Character));
	Ladder->MaxBottomHeight = 150.f;
	TestTrue(TEXT("The limit is adjustable"), CanUseFrom(100., -105.));

	TestTrue(TEXT("Starts in front"), CanUseFrom(120., 0.) && Ladder->StartTraversal(Character));
	TestFalse(TEXT("No hint while climbing"), Ladder->CanUse(Character));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalItemHitTest, "Lom.Traversal.World.ItemHit", LomTraversalTest::Flags)
bool FLomTraversalItemHitTest::RunTest(const FString& Parameters)
{
	LomTraversalTest::FScene Scene;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Cube"), Cube)) return false;
	ALomLadder* Ladder = Scene.World->SpawnActor<ALomLadder>();
	ALomCharacter* Character = Scene.AddCharacter(FVector(50., 0., 200.));
	ULomTraversalComponent* Traversal = LomTraversalTest::GetTraversal(Character);

	// Same collision as a pickup prepared for telekinesis: the Pawn channel is ignored.
	const auto Throw = [&](const FVector& From, const FVector& Velocity)
	{
		AStaticMeshActor* Item = Scene.World->SpawnActor<AStaticMeshActor>(From, FRotator::ZeroRotator);
		UStaticMeshComponent* Mesh = Item->GetStaticMeshComponent();
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(Cube);
		Mesh->SetWorldScale3D(FVector(0.2));
		Mesh->SetCollisionProfileName(TEXT("PhysicsActor"));
		Mesh->SetCollisionObjectType(ECC_WorldDynamic);
		Mesh->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		Mesh->SetSimulatePhysics(true);
		Mesh->SetEnableGravity(false);
		Mesh->SetPhysicsLinearVelocity(Velocity);
		Scene.Tick(1.);
		const FVector End = Item->GetActorLocation();
		Item->Destroy();
		return End;
	};

	if (!TestTrue(TEXT("Starts"), Ladder->StartTraversal(Character))) return false;
	Scene.Tick(0.3);
	Throw(FVector(300., 0., 200.), FVector(-Traversal->KnockOffItemSpeed * 0.75, 0., 0.));
	TestTrue(TEXT("A slow item does not knock off"), Traversal->IsOnLadder());
	Throw(FVector(300., 150., 200.), FVector(-800., 0., 0.));
	TestTrue(TEXT("A miss does not knock off"), Traversal->IsOnLadder());
	Throw(FVector(120., 0., 200.), FVector(800., 0., 0.));
	TestTrue(TEXT("An item flying away does not knock off"), Traversal->IsOnLadder());
	const FVector End = Throw(FVector(300., 0., 200.), FVector(-800., 0., 0.));
	TestTrue(TEXT("The item did fly"), End.X < 0.);
	TestFalse(TEXT("A thrown item knocks off"), Traversal->IsOnLadder());
	TestNull(TEXT("Target cleared by the item"), Traversal->GetTarget());
	return true;
}

/** The real Blueprints: bans from GE_J_Traversal, release by damage, and both hooked up to the player. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTraversalAssetsTest, "Lom.Traversal.World.Assets", LomTraversalTest::Flags)
bool FLomTraversalAssetsTest::RunTest(const FString& Parameters)
{
	UClass* LadderClass = LoadClass<ALomLadder>(nullptr, TEXT("/Game/Jelly/Items/Traversal/B_J_Ladder.B_J_Ladder_C"));
	UClass* ZiplineClass = LoadClass<ALomZipline>(nullptr, TEXT("/Game/Jelly/Items/Traversal/B_J_Zipline.B_J_Zipline_C"));
	UClass* ComponentClass = LoadClass<ULomTraversalComponent>(nullptr, TEXT("/Game/Jelly/Items/Traversal/BPC_J_Traversal.BPC_J_Traversal_C"));
	UClass* PlayerClass = LoadClass<ALomCharacter>(nullptr, TEXT("/Game/Jelly/Character/CH_Allien.CH_Allien_C"));
	if (!TestNotNull(TEXT("Ladder"), LadderClass) || !TestNotNull(TEXT("Zipline"), ZiplineClass)
		|| !TestNotNull(TEXT("Component"), ComponentClass) || !TestNotNull(TEXT("Player"), PlayerClass))
	{
		return false;
	}
	bool bOnPlayer = false;
	AActor::ForEachComponentOfActorClassDefault(PlayerClass, ComponentClass, [&](const UActorComponent* Component)
	{
		// The copy on the player must follow the defaults of BPC_J_Traversal, not keep its own old values.
		const ULomTraversalComponent* Own = CastChecked<ULomTraversalComponent>(Component);
		const ULomTraversalComponent* Defaults = GetDefault<ULomTraversalComponent>(ComponentClass);
		TestTrue(TEXT("The player uses the default effect and key"), Own->TraversalEffect == Defaults->TraversalEffect && Own->ReleaseAction == Defaults->ReleaseAction);
		TestTrue(TEXT("The player uses the default animations"), Own->LadderAnimation == Defaults->LadderAnimation && Own->ZiplineAnimation == Defaults->ZiplineAnimation);
		TestTrue(TEXT("The player uses the default sounds"), Own->AttachSound == Defaults->AttachSound && Own->ReleaseSound == Defaults->ReleaseSound
			&& Own->ClimbSound == Defaults->ClimbSound && Own->SlideSound == Defaults->SlideSound);
		bOnPlayer = true;
		return false;
	});
	TestTrue(TEXT("The player has the component"), bOnPlayer);

	LomTraversalTest::FScene Scene;
	ALomCharacter* Character = Scene.AddCharacter(FVector(50., 0., 200.));
	LomTraversalTest::GetTraversal(Character)->DestroyComponent();
	ULomTraversalComponent* Traversal = NewObject<ULomTraversalComponent>(Character, ComponentClass);
	Character->AddInstanceComponent(Traversal);
	Traversal->RegisterComponent();
	TestNotNull(TEXT("Release key"), Traversal->ReleaseAction.Get());
	TestNotNull(TEXT("Ladder animation"), Traversal->LadderAnimation.Get());
	TestNotNull(TEXT("Zipline animation"), Traversal->ZiplineAnimation.Get());
	TestTrue(TEXT("Sounds"), Traversal->AttachSound && Traversal->ReleaseSound && Traversal->ClimbSound && Traversal->SlideSound);

	UAbilitySystemComponent* ASC = Character->GetAbilitySystemComponent();
	ASC->SetNumericAttributeBase(UHealthAttributeSet::GetHealthMaxAttribute(), 100.f);
	ASC->SetNumericAttributeBase(UHealthAttributeSet::GetHealthAttribute(), 100.f);
	const auto Blocked = [&](const TCHAR* Tag)
	{
		return ASC->AreAbilityTagsBlocked(FGameplayTagContainer(FGameplayTag::RequestGameplayTag(Tag)));
	};
	const TCHAR* Banned[] = { TEXT("Jelly.Ability.Telekinetic"), TEXT("Jelly.Ability.Invisible"), TEXT("Jelly.Ability.Interact"),
		TEXT("Jelly.Gadgets"), TEXT("Jelly.Gadgets.Snap"), TEXT("Jelly.Gadgets.Thermal") };

	ALomLadder* Ladder = Scene.World->SpawnActor<ALomLadder>(LadderClass);
	if (!TestTrue(TEXT("Starts on the real ladder"), Ladder->StartTraversal(Character))) return false;
	for (const TCHAR* Tag : Banned) TestTrue(FString::Printf(TEXT("%s is banned"), Tag), Blocked(Tag));

	UGameplayEffect* Damage = NewObject<UGameplayEffect>();
	Damage->DurationPolicy = EGameplayEffectDurationType::Instant;
	FGameplayModifierInfo& Modifier = Damage->Modifiers.AddDefaulted_GetRef();
	Modifier.Attribute = UHealthAttributeSet::GetHealthAttribute();
	Modifier.ModifierOp = EGameplayModOp::Additive;
	Modifier.ModifierMagnitude = FScalableFloat(-5.f);
	ASC->ApplyGameplayEffectToSelf(Damage, 1.f, ASC->MakeEffectContext());
	TestFalse(TEXT("Damage releases the ladder"), Traversal->IsOnLadder());
	TestNull(TEXT("Target cleared by damage"), Traversal->GetTarget());
	for (const TCHAR* Tag : Banned) TestFalse(FString::Printf(TEXT("%s is allowed again"), Tag), Blocked(Tag));
	return true;
}

#endif
