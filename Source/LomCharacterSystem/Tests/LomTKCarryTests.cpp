#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "Telekinesis/LomRagdollTestNPC.h"
#include "Telekinesis/LomTKCarryRules.h"
#include "Telekinesis/LomTelekinesisBody.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCarryThresholds, "Lom.Telekinesis.Carry.Thresholds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCarryThresholds::RunTest(const FString& Parameters)
{
	using LomTKCarryRules::RequiredGrabbers;
	TestEqual(TEXT("Light cube"), RequiredGrabbers(15.f), 1);
	TestEqual(TEXT("Measured Chaos mass for the 80 kg beam"), RequiredGrabbers(80.00000763f), 2);
	TestEqual(TEXT("One additional gram exceeds capacity"), RequiredGrabbers(80.001f), 3);
	for (int32 Count : {1, 2, 3, 4, 12, 100})
	{
		const float Limit = 40.f * Count;
		TestEqual(FString::Printf(TEXT("Below %d-player limit"), Count), RequiredGrabbers(Limit - 0.01f), Count);
		TestEqual(FString::Printf(TEXT("At %d-player limit"), Count), RequiredGrabbers(Limit), Count);
		TestEqual(FString::Printf(TEXT("Above %d-player limit"), Count), RequiredGrabbers(Limit + 0.01f), Count + 1);
	}
	TestEqual(TEXT("Zero mass"), RequiredGrabbers(0.f), MAX_int32);
	TestEqual(TEXT("Negative mass"), RequiredGrabbers(-1.f), MAX_int32);
	TestEqual(TEXT("Invalid mass"), RequiredGrabbers(std::numeric_limits<float>::quiet_NaN()), MAX_int32);
	TestEqual(TEXT("Infinite mass"), RequiredGrabbers(std::numeric_limits<float>::infinity()), MAX_int32);
	TestEqual(TEXT("Quorum overflow"), RequiredGrabbers(MAX_flt), MAX_int32);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCarryResponse, "Lom.Telekinesis.Carry.Response",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCarryResponse::RunTest(const FString& Parameters)
{
	using LomTKCarryRules::ResponseScale;
	const float Light = ResponseScale(1.f, 1);
	const float EightKg = ResponseScale(8.f, 1);
	const float Medium = ResponseScale(15.f, 1);
	const float Full = ResponseScale(40.f, 1);
	const float Beam = ResponseScale(80.f, 2);
	const float Assisted = ResponseScale(80.f, 3);
	const float ThreePlayers = ResponseScale(81.f, 3);
	TestEqual(TEXT("Light load has full response"), Light, 1.f);
	TestEqual(TEXT("Extra grips cannot exceed full response"), ResponseScale(1.f, 3), 1.f);
	TestTrue(TEXT("8 kg responds at 76-82% of 1 kg"), EightKg >= 0.76f * Light && EightKg <= 0.82f * Light);
	TestTrue(TEXT("Increasing the load slows the response"), Light > EightKg && EightKg > Medium && Medium > Full);
	TestTrue(TEXT("Capacity retains a controllable response"), Full >= 0.58f && Full <= 0.63f);
	TestEqual(TEXT("Same load per player gives the same response"), Beam, Full);
	TestTrue(TEXT("A third player helps"), Beam < Assisted && Assisted < Medium);
	TestTrue(TEXT("81 kg shared by three responds like 27 kg each"), Full < ThreePlayers
		&& ThreePlayers < Assisted && ThreePlayers == ResponseScale(27.f, 1));
	TestEqual(TEXT("No active grips"), ResponseScale(1.f, 0), 0.f);
	TestEqual(TEXT("Negative grip count"), ResponseScale(1.f, -1), 0.f);
	TestEqual(TEXT("Zero mass"), ResponseScale(0.f, 1), 0.f);
	TestEqual(TEXT("Negative mass"), ResponseScale(-1.f, 1), 0.f);
	TestEqual(TEXT("Invalid mass"), ResponseScale(std::numeric_limits<float>::quiet_NaN(), 1), 0.f);
	TestEqual(TEXT("Infinite mass"), ResponseScale(std::numeric_limits<float>::infinity(), 1), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCarryStepResponse, "Lom.Telekinesis.Carry.StepResponse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCarryStepResponse::RunTest(const FString& Parameters)
{
	// Isolate the response curve with a 150 cm horizontal step at 60 Hz.
	// No Chaos contacts, target blending, replicated motion or display filtering.
	struct FResult
	{
		float PeakAcceleration = 0.f;
		int32 StepsTo90 = 0;
	};
	const auto Measure = [](float MassKg, int32 Grips)
	{
		constexpr float Dt = 1.f / 60.f;
		constexpr float Distance = 150.f;
		const float Scale = LomTKCarryRules::ResponseScale(MassKg, Grips);
		const float Stiffness = 100.f * FMath::Square(Scale);
		const float Damping = 16.f * Scale;
		const float Gain = 1.f / (1.f + Dt * (Damping + Stiffness * Dt));
		float Position = 0.f;
		float Speed = 0.f;
		FResult Result;
		for (int32 Step = 1; Step <= 120; ++Step)
		{
			const float Target = FMath::Min(Distance, Step * Dt * 600.f * Scale);
			const float Acceleration = Gain * (Stiffness * (Target - Position) - Damping * Speed);
			Result.PeakAcceleration = FMath::Max(Result.PeakAcceleration, Acceleration);
			Speed += Acceleration * Dt;
			Position += Speed * Dt;
			if (Position >= 0.9f * Distance)
			{
				Result.StepsTo90 = Step;
				break;
			}
		}
		return Result;
	};
	const FResult Light = Measure(1.f, 1);
	const FResult EightKg = Measure(8.f, 1);
	const FResult Medium = Measure(15.f, 1);
	const FResult Full = Measure(40.f, 1);
	const FResult Beam = Measure(80.f, 2);
	TestTrue(TEXT("8 kg reduces peak acceleration by at least 25%"), EightKg.PeakAcceleration <= 0.75f * Light.PeakAcceleration);
	TestTrue(TEXT("8 kg takes at least 20% longer to reach 90%"), EightKg.StepsTo90 >= 1.2f * Light.StepsTo90);
	TestTrue(TEXT("Heavier loads accelerate less"), EightKg.PeakAcceleration > Medium.PeakAcceleration
		&& Medium.PeakAcceleration > Full.PeakAcceleration && Full.PeakAcceleration > 0.f);
	TestTrue(TEXT("Heavier loads take longer to reach 90%"), Light.StepsTo90 > 0
		&& EightKg.StepsTo90 < Medium.StepsTo90 && Medium.StepsTo90 < Full.StepsTo90);
	TestEqual(TEXT("Shared beam reaches 90% at the same time as 40 kg solo"), Beam.StepsTo90, Full.StepsTo90);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCarrySoftSpring, "Lom.Telekinesis.Carry.SoftSpring",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCarrySoftSpring::RunTest(const FString& Parameters)
{
	using namespace LomTKCarryRules;
	for (const float Dt : {1.f / 120.f, 1.f / 60.f, 1.f / 30.f})
	{
		const auto Run = [Dt](EPullModel Model, float MassKg, double& Peak, double& Late, double& Lag)
		{
			const auto Pull = MakePullResponse(MassKg, 1, 0.f, Dt, 100.f, 16.f, Model);
			FVector Position = FVector::ZeroVector, Velocity = FVector::ZeroVector;
			Peak = Late = 0.;
			for (float Time = 0.f; Time < 3.f; Time += Dt)
			{
				Velocity += Pull.Acceleration(FVector(100., 0., 0.) - Position, Velocity) * Dt;
				Position += Velocity * Dt;
				Peak = FMath::Max(Peak, Position.X);
				if (Time > 1.5f) Late = FMath::Max(Late, FMath::Abs(Position.X - 100.));
			}
			Position = Velocity = FVector::ZeroVector;
			FVector Aim = FVector::ZeroVector;
			for (float Time = 0.f; Time < 3.f; Time += Dt)
			{
				Aim.X += 120. * Dt;
				Velocity += Pull.Acceleration(Aim - Position, Velocity) * Dt;
				Position += Velocity * Dt;
			}
			Lag = Aim.X - Position.X;
		};
		double Peak, Late, Lag, HardPeak, HardLate, HardLag, HeavyPeak, HeavyLate, HeavyLag;
		Run(EPullModel::Soft, 1.f, Peak, Late, Lag);
		Run(EPullModel::TK10, 1.f, HardPeak, HardLate, HardLag);
		Run(EPullModel::Soft, 40.f, HeavyPeak, HeavyLate, HeavyLag);
		AddInfo(FString::Printf(TEXT("dt=%.1fms soft peak=%.1f late=%.2f lag=%.1f | hard %.1f %.2f %.1f | 40kg %.1f %.2f %.1f"),
			Dt * 1000., Peak, Late, Lag, HardPeak, HardLate, HardLag, HeavyPeak, HeavyLate, HeavyLag));
		TestTrue(TEXT("Swings a little past the target"), Peak > 101. && Peak < 135.);
		TestTrue(TEXT("Swings more than the hard spring"), Peak > HardPeak);
		TestTrue(TEXT("Comes to rest"), Late < 1. && HeavyLate < 5.);
		TestTrue(TEXT("Follows a moving target about as closely"), Lag < 1.5 * HardLag);
		TestTrue(TEXT("A heavy item trails further"), HeavyLag > Lag);
	}
	const auto Soft = MakePullResponse(1.f, 1, 0.f, 1.f / 60.f, 100.f, 16.f, EPullModel::Soft);
	const auto Hard = MakePullResponse(1.f, 1, 0.f, 1.f / 60.f, 100.f, 16.f, EPullModel::TK10);
	TestTrue(TEXT("Less stiff"), Soft.Stiffness < 0.6f * Hard.Stiffness);
	TestEqual(TEXT("Same limit on acceleration"), Soft.MaxAcceleration, Hard.MaxAcceleration);
	const auto Centred = Soft.ResolveForces(FVector(30., 0., 0.), FVector::ZeroVector, FVector::ZeroVector,
		FVector(0., 0., 980.), 8.f, -1., 210000.f);
	TestTrue(TEXT("No torque when carried by the centre"), Centred.AtAnchor.IsNearlyZero() && Centred.AtCenter.X > 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKPullLimits, "Lom.Telekinesis.Carry.PullLimits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKPullLimits::RunTest(const FString& Parameters)
{
	using namespace LomTKCarryRules;
	constexpr float Dt = 1.f / 60.f;
	const FPullResponse Light = MakePullResponse(1.f, 1, 10.f, Dt, 100.f, 16.f);
	const FPullResponse Box = MakePullResponse(8.f, 1, 10.f, Dt, 100.f, 16.f);
	TestEqual(TEXT("Compensate actual mesh damping"), Light.DampingCompensation, 10.f);
	TestEqual(TEXT("No compensation without mesh damping"),
		MakePullResponse(8.f, 1, 0.f, Dt, 100.f, 16.f).DampingCompensation, 0.f);
	const FPullResponse HighDrag = MakePullResponse(8.f, 1, 40.f, Dt, 100.f, 16.f);
	TestEqual(TEXT("Never compensate more than anchor damping"), HighDrag.DampingCompensation, HighDrag.Damping);
	TestTrue(TEXT("Heavier loads mildly reduce target speed"), Box.SpeedScale > 0.8f && Box.SpeedScale < Light.SpeedScale);
	const FVector Error(150, 150, 0);
	const FVector Pull = Box.Acceleration(Error, FVector::ZeroVector);
	TestTrue(TEXT("Limit diagonal pull by total magnitude"),
		FMath::IsNearlyEqual(Pull.Size(), static_cast<double>(Box.MaxAcceleration), 0.01));
	TestTrue(TEXT("Heavier load limits acceleration"), Box.MaxAcceleration < 0.75f * Light.MaxAcceleration);
	TestTrue(TEXT("Sharing 16 kg gives the same limit as 8 kg solo"),
		MakePullResponse(16.f, 2, 10.f, Dt, 100.f, 16.f).Acceleration(Error, FVector::ZeroVector).Equals(Pull));
	const auto Inactive = [&](const FPullResponse& Response)
	{
		return Response.SpeedScale == 0.f && Response.DampingCompensation == 0.f
			&& Response.Acceleration(Error, FVector::ForwardVector).IsZero();
	};
	const float Invalid = std::numeric_limits<float>::quiet_NaN();
	const float Infinity = std::numeric_limits<float>::infinity();
	TestTrue(TEXT("Invalid mass"), Inactive(MakePullResponse(Invalid, 1, 10.f, Dt, 100.f, 16.f)));
	TestTrue(TEXT("Missing grips"), Inactive(MakePullResponse(8.f, 0, 10.f, Dt, 100.f, 16.f)));
	TestTrue(TEXT("Negative drag"), Inactive(MakePullResponse(8.f, 1, -1.f, Dt, 100.f, 16.f)));
	TestTrue(TEXT("Invalid drag"), Inactive(MakePullResponse(8.f, 1, Invalid, Dt, 100.f, 16.f)));
	TestTrue(TEXT("Paused simulation"), Inactive(MakePullResponse(8.f, 1, 10.f, 0.f, 100.f, 16.f)));
	TestTrue(TEXT("Invalid timestep"), Inactive(MakePullResponse(8.f, 1, 10.f, Infinity, 100.f, 16.f)));
	TestTrue(TEXT("Invalid stiffness"), Inactive(MakePullResponse(8.f, 1, 10.f, Dt, Infinity, 16.f)));
	TestTrue(TEXT("Invalid anchor damping"), Inactive(MakePullResponse(8.f, 1, 10.f, Dt, 100.f, Invalid)));
	FVector InvalidVector = FVector::ZeroVector;
	InvalidVector.X = Invalid;
	TestTrue(TEXT("Invalid target"), Box.Acceleration(InvalidVector, FVector::ZeroVector).IsZero());
	TestTrue(TEXT("Invalid velocity"), Box.Acceleration(Error, InvalidVector).IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKPullTracking, "Lom.Telekinesis.Carry.PullTracking",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKPullTracking::RunTest(const FString& Parameters)
{
	using namespace LomTKCarryRules;
	// One horizontal axis through the centre of mass. Model linear drag explicitly,
	// independent of gravity, contacts, target packets and client presentation.
	struct FResult
	{
		double PeakAcceleration = 0.;
		int32 StepsTo90 = 0;
		double StepOvershootCm = 0.;
		double LagCm = 0.;
		double OvershootCm = 0.;
		double StopErrorCm = 0.;
		double StopSpeed = 0.;
	};
	const auto Measure = [](float MassKg, int32 Hz, EPullModel Model)
	{
		constexpr float Drag = 10.f;
		const float Dt = 1.f / Hz;
		const auto Pull = MakePullResponse(MassKg, 1, Drag, Dt, 100.f, 16.f, Model);
		const auto Advance = [&](double Target, double& Position, double& Speed)
		{
			const FVector Error(Target - Position, 0, 0);
			const FVector Velocity(Speed, 0, 0);
			double Acceleration;
			if (Model == EPullModel::TK10)
			{
				const auto Forces = Pull.ResolveForces(Error, Velocity, Velocity, FVector(0, 0, 980), MassKg, 0., 210000.f);
				Acceleration = (Forces.AtAnchor.X + Forces.AtCenter.X) / MassKg - Drag * Speed;
			}
			else
			{
				Acceleration = Pull.Acceleration(Error, Velocity).X + (Pull.DampingCompensation - Drag) * Speed;
			}
			Speed += Acceleration * Dt;
			Position += Speed * Dt;
			return Acceleration;
		};

		FResult Result;
		double Position = 0., Speed = 0.;
		for (int32 Step = 1; Step <= Hz; ++Step)
		{
			const double Target = FMath::Min(150., Step * Dt * 600. * Pull.SpeedScale);
			Result.PeakAcceleration = FMath::Max(Result.PeakAcceleration, Advance(Target, Position, Speed));
			if (Position >= 135. && !Result.StepsTo90) Result.StepsTo90 = Step;
			Result.StepOvershootCm = FMath::Max(Result.StepOvershootCm, Position - 150.);
		}

		// Track 100 cm/s for two seconds, then hold the final point for one second.
		Position = Speed = 0.;
		for (int32 Step = 1; Step <= 2 * Hz; ++Step) Advance(Step * 100. / Hz, Position, Speed);
		Result.LagCm = 200. - Position;
		for (int32 Step = 1; Step <= Hz; ++Step)
		{
			Advance(200., Position, Speed);
			Result.OvershootCm = FMath::Max(Result.OvershootCm, Position - 200.);
		}
		Result.StopErrorCm = FMath::Abs(Position - 200.);
		Result.StopSpeed = FMath::Abs(Speed);
		return Result;
	};
	for (int32 Hz : {60, 12})
	{
		const FResult Light = Measure(1.f, Hz, EPullModel::TK09);
		const FResult Box = Measure(8.f, Hz, EPullModel::TK09);
		const FString Rate = FString::Printf(TEXT("%d Hz "), Hz);
		TestTrue(Rate + TEXT("8 kg accelerates more slowly"), Box.PeakAcceleration > 0.
			&& Box.PeakAcceleration < 0.85 * Light.PeakAcceleration);
		TestTrue(Rate + TEXT("8 kg reaches 90% later"), Light.StepsTo90 > 0 && Box.StepsTo90 > Light.StepsTo90);
		TestTrue(Rate + TEXT("Both track without excessive lag"), Light.LagCm > 0. && Light.LagCm < Box.LagCm
			&& Box.LagCm < (Hz == 60 ? 20. : 30.));
		TestTrue(Rate + TEXT("No large overshoot"), Light.OvershootCm < 2. && Box.OvershootCm < 2.);
		TestTrue(Rate + TEXT("Both settle within one second"), Light.StopErrorCm < 1. && Box.StopErrorCm < 1.
			&& Light.StopSpeed < 4. && Box.StopSpeed < 4.);
	}
	for (int32 Hz : {60, 30, 12})
	{
		double PreviousPeak = 0.;
		double PreviousLag = 0.;
		for (float Mass : {1.f, 5.f, 8.f, 20.f, 40.f})
		{
			const FResult Prior = Measure(Mass, Hz, EPullModel::TK09);
			const FResult Current = Measure(Mass, Hz, EPullModel::TK10);
			const FString Case = FString::Printf(TEXT("%d Hz %.0f kg "), Hz, Mass);
			TestTrue(Case + TEXT("TK10 closes a 150 cm step sooner"), Current.StepsTo90 > 0
				&& (Prior.StepsTo90 == 0 || Current.StepsTo90 < Prior.StepsTo90));
			TestTrue(Case + TEXT("At least 20% less tracking lag"), Current.LagCm > 0. && Current.LagCm < 0.8 * Prior.LagCm);
			TestTrue(Case + TEXT("No large overshoot or residual drift"), Current.StepOvershootCm < 2.
				&& Current.OvershootCm < 1. && Current.StopErrorCm < 0.1 && Current.StopSpeed < 1.);
			TestTrue(Case + TEXT("Heavier loads accelerate less and follow more slowly"),
				(PreviousPeak == 0. || Current.PeakAcceleration < PreviousPeak) && Current.LagCm > PreviousLag);
			PreviousPeak = Current.PeakAcceleration;
			PreviousLag = Current.LagCm;
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKOffCenterHold, "Lom.Telekinesis.Carry.OffCenterHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKOffCenterHold::RunTest(const FString& Parameters)
{
	using namespace LomTKCarryRules;
	const FVector Lift(0, 0, 980);
	const FVector Zero = FVector::ZeroVector;
	constexpr float Limit = 210000.f;
	for (int32 Hz : {60, 30, 12})
	{
		const float Dt = 1.f / Hz;
		for (float Mass : {5.f, 20.f})
		{
			const auto Pull = MakePullResponse(Mass, 1, 10.f, Dt, 100.f, 16.f, EPullModel::TK10);
			for (double Leverage : {1.5, 4.5, 30.})
			{
				const auto Idle = Pull.ResolveForces(Zero, Zero, Zero, Lift, Mass, Leverage, Limit);
				TestTrue(TEXT("No torque or net acceleration at rest"),
					Idle.AtAnchor.IsZero() && Idle.AtCenter.Equals(Lift * Mass));
				const auto Move = Pull.ResolveForces(FVector(5, 0, 0), Zero, Zero, Lift, Mass, Leverage, Limit);
				TestTrue(TEXT("Off-centre pull still rotates the mesh"), Move.AtAnchor.X > 0.);
				TestTrue(TEXT("Reducing torque preserves full translational force"),
					FMath::IsNearlyEqual(Move.AtAnchor.X + Move.AtCenter.X, 5. * Pull.Stiffness * Mass, 0.001));

				// One tangential axis, with the point velocity split into translation and spin.
				// Start five cm away and hold the same target. Measure the entire second second.
				double Offset = 5., Speed = 0., Spin = 0., Residual = 0.;
				for (int32 Step = 0; Step < 2 * Hz; ++Step)
				{
					const auto Forces = Pull.ResolveForces(FVector(-Offset, 0, 0), FVector(Speed + Spin, 0, 0),
						FVector(Speed, 0, 0), Lift, Mass, Leverage, Limit);
					Speed += ((Forces.AtAnchor.X + Forces.AtCenter.X) / Mass - 10. * Speed) * Dt;
					Spin = (Spin + Forces.AtAnchor.X / Mass * Leverage * Dt) * FMath::Exp(-18. * Dt);
					Offset += (Speed + Spin) * Dt;
					if (Step >= Hz) Residual = FMath::Max(Residual, FMath::Abs(Offset));
				}
				TestTrue(TEXT("Off-centre hold settles without persistent jitter"), FMath::IsFinite(Offset) && Residual < 0.05);
			}
		}
	}

	const auto Solo = MakePullResponse(40.f, 1, 10.f, 1.f / 60.f, 100.f, 16.f, EPullModel::TK10);
	const auto Pair = MakePullResponse(80.f, 2, 10.f, 1.f / 60.f, 100.f, 16.f, EPullModel::TK10);
	const auto Shared = Pair.ResolveForces(Zero, Zero, Zero, Lift, 40.f, 1.5, Limit);
	TestTrue(TEXT("Two grips support the body once"), (Shared.AtCenter * 2.).Equals(Lift * 80.));
	TestEqual(TEXT("Equal mass per player keeps equal response"), Solo.Stiffness, Pair.Stiffness);
	const FVector Fast(900, 0, 0);
	const auto Braking = Pair.ResolveForces(Zero, Fast, Fast, Lift, 40.f, 4.5, Limit);
	TestTrue(TEXT("Braking respects per-grip budget and preserves support"),
		Braking.AtAnchor.Size() + Braking.AtCenter.Size() <= Limit + 0.01 && Braking.AtCenter.Z == Lift.Z * 40.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMotionSmootherTest, "Lom.Telekinesis.Carry.MotionSmoother",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMotionSmootherTest::RunTest(const FString& Parameters)
{
	constexpr float Dt = 1.f / 60.f;
	constexpr double Radius = 20.;
	constexpr double MaxOffset = 4.;
	constexpr double TauMs = 55.;
	FLomMotionSmoother Smoother;
	const FTransform Start = FTransform::Identity;
	const FTransform Target(FQuat(FVector::UpVector, 0.35), FVector(12, 0, 0));
	const FTransform Visual = Smoother.Step(Start, Target, FVector::ZeroVector, FVector::ZeroVector,
		Radius, MaxOffset, TauMs, 1., Dt, false);
	const double Distance = FVector::Dist(Visual.GetLocation(), Target.GetLocation());
	const double Angle = Visual.GetRotation().AngularDistance(Target.GetRotation());
	TestTrue(TEXT("Correction advances part way to the target"), Visual.GetLocation().X > 0.
		&& Visual.GetLocation().X < Target.GetLocation().X);
	TestTrue(TEXT("Rotation is smoothed too"), Angle > 0. && Angle < 0.35);
	TestTrue(TEXT("Translation and rotation share one error budget"), Distance + Radius * Angle <= MaxOffset + 1.e-4);

	// Exact angular velocity in radians per second should account for the entire turn.
	const FVector Spin(0, 0, 3.);
	const FTransform Turn(FQuat(FVector::UpVector, Spin.Z * Dt), FVector::ZeroVector);
	const FTransform Follow = Smoother.Step(Start, Turn, FVector::ZeroVector, Spin,
		Radius, MaxOffset, TauMs, 1., Dt, false);
	TestTrue(TEXT("A steady turn needs no correction"), Follow.Equals(Turn, 1.e-6));

	// Replay the same small sample to make residual linear and angular velocity observable.
	const FTransform Sample(FQuat(FVector::UpVector, 0.06), FVector(2, 0, 0));
	const FVector Speed(60, 0, 0);
	const auto Probe = [&]()
	{
		return Smoother.Step(Start, Sample, Speed, Spin, Radius, MaxOffset, TauMs, 1., Dt, true);
	};
	Smoother.Reset();
	const FTransform Fresh = Probe();
	const FTransform Warm = Probe();
	TestTrue(TEXT("Velocity filter accumulates linear history"), Warm.GetLocation().X > Fresh.GetLocation().X);
	TestTrue(TEXT("Velocity filter accumulates angular history"),
		Warm.GetRotation().AngularDistance(Sample.GetRotation()) < Fresh.GetRotation().AngularDistance(Sample.GetRotation()));
	Smoother.Reset();
	TestTrue(TEXT("Explicit reset clears both velocities"), Probe().Equals(Fresh, 1.e-6));

	const auto CheckBreak = [&](const TCHAR* Label, const FTransform& NewTarget, float StepSeconds)
	{
		const FTransform After = Smoother.Step(Start, NewTarget, Speed, Spin, Radius, MaxOffset, TauMs, 1., StepSeconds, true);
		TestTrue(FString::Printf(TEXT("%s returns physical pose"), Label), After.Equals(NewTarget, 1.e-6));
		TestTrue(FString::Printf(TEXT("%s clears both velocities"), Label), Probe().Equals(Fresh, 1.e-6));
	};
	CheckBreak(TEXT("100 ms pause"), Sample, 0.1f);
	CheckBreak(TEXT("50 cm jump"), FTransform(FVector(50, 0, 0)), Dt);
	CheckBreak(TEXT("Large rotation alone"), FTransform(FQuat(FVector::UpVector, 2.6), FVector::ZeroVector), Dt);
	CheckBreak(TEXT("Matching poses"), Start, Dt);

	FLomMotionSmoother Reference;
	const double Alpha = 1. - FMath::Exp(-Dt / 0.045);
	const FTransform Control = Reference.Step(Start, Sample, Speed, Spin, Radius, MaxOffset, 45., 1., Dt, true, true);
	TestTrue(TEXT("TK06 filters velocity before positional correction"),
		FMath::IsNearlyEqual(Control.GetLocation().X, 2. * Alpha + Speed.X * Dt * Alpha * (1. - Alpha), 1.e-6));
	TestFalse(TEXT("Small TK06 sample is inside the error budget"), Reference.WasLimited());
	Reference.Step(Start, Target, Speed, Spin, Radius, MaxOffset, 45., 1., Dt, true, true);
	TestTrue(TEXT("Large TK06 correction is limited"), Reference.WasLimited());
	Reference.Reset();
	TestFalse(TEXT("Reset clears the previous limit flag"), Reference.WasLimited());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCarryStrain, "Lom.Telekinesis.Carry.Strain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCarryStrain::RunTest(const FString& Parameters)
{
	using namespace LomTKCarryRules;
	constexpr double Gravity = 980.;
	const double Limit = StrainForceLimit(-Gravity);
	TestTrue(TEXT("One player pulls"), Limit > 0.);
	TestTrue(TEXT("An incomplete team never lifts"), Limit < CapacityKgPerPlayer * Gravity);
	TestTrue(TEXT("The pull is bounded"),
		StrainForce(FVector(0, 0, 1000), FVector(0, 0, -5000), 60., 1.f / 60.f, Limit).Size() <= Limit * 1.0001);
	TestTrue(TEXT("A blocked body feels the full pull"), FMath::IsNearlyEqual(
		StrainForce(FVector(0, 0, 100), FVector::ZeroVector, 12., 1.f / 30.f, Limit).Z, Limit, 1.));
	TestTrue(TEXT("Invalid mass"), StrainForce(FVector::UpVector, FVector::ZeroVector, 0., 1.f / 60.f, Limit).IsZero());
	for (const float Dt : {1.f / 120.f, 1.f / 60.f, 1.f / 20.f})
	{
		// The light end of a body must settle at the target at any frame rate.
		double Position = 0., Velocity = 0., Peak = 0.;
		for (float Time = 0.f; Time < 3.f; Time += Dt)
		{
			Velocity += StrainForce(FVector(30. - Position, 0, 0), FVector(Velocity, 0, 0), 3., Dt, Limit).X / 3. * Dt;
			Position += Velocity * Dt;
			Peak = FMath::Max(Peak, Position);
		}
		TestTrue(FString::Printf(TEXT("Settles at %.0f Hz"), 1.f / Dt), FMath::Abs(Position - 30.) < .5 && Peak < 40.);
	}

	struct FMotion { double Low = 0., Edge = 0., Shift = 0., Center = 0.; };
	// A 100 cm crate on a real floor, held at the near top edge and pulled up and sideways.
	const auto Pull = [this](float MassKg, int32 Holders, const FVector& Offset)
	{
		FMotion Out;
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->InitializeActorsForPlay(FURL());
		World->GetWorldSettings()->NotifyBeginPlay();
		ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
		auto* Floor = World->SpawnActor<AStaticMeshActor>(FVector(0, 0, -50), FRotator::ZeroRotator);
		Floor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
		Floor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		Floor->SetActorScale3D(FVector(40, 40, 1));
		const FTransform Spawn(FVector(0, 0, 51));
		auto* Body = World->SpawnActorDeferred<ALomTelekinesisBody>(ALomTelekinesisBody::StaticClass(),
			Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		Body->ConfigureTrial(true, false);
		Body->FinishSpawning(Spawn);
		Body->GetMesh()->SetWorldScale3D(FVector(1, 1, 1));
		Body->GetMesh()->SetMassOverrideInKg(NAME_None, MassKg);
		constexpr float Dt = 1.f / 60.f;
		for (int32 I = 0; I < 60; ++I) { ++GFrameCounter; World->Tick(LEVELTICK_All, Dt); }
		const FVector Rest = Body->GetActorLocation();
		TArray<APawn*> Players;
		TArray<FVector> Goals;
		for (int32 I = 0; I < Holders; ++I)
		{
			auto* Pawn = World->SpawnActor<APawn>(FVector(-150, 0, 60), FRotator::ZeroRotator);
			World->SpawnActor<APlayerController>()->Possess(Pawn);
			const FVector Anchor = Rest + FVector(-49, (I - .5 * (Holders - 1)) * 40, 45);
			TestTrue(TEXT("Grip accepted"), Body->TryGrip(Pawn, 1, Anchor, Anchor + Offset));
			Players.Add(Pawn);
			Goals.Add(Anchor + Offset);
		}
		for (int32 I = 0; I < 120; ++I)
		{
			for (int32 P = 0; P < Holders; ++P) Body->UpdateGrip(Players[P], 1, Goals[P]);
			++GFrameCounter;
			World->Tick(LEVELTICK_All, Dt);
			const FBox Box = Body->GetMesh()->Bounds.GetBox();
			Out.Low = FMath::Max(Out.Low, Box.Min.Z);
			Out.Edge = FMath::Max(Out.Edge, Body->GetGripLocation(0).Z - Rest.Z - 45.);
			Out.Center = FMath::Max(Out.Center, Body->GetActorLocation().Z - Rest.Z);
			Out.Shift = FMath::Max(Out.Shift, FVector::Dist2D(Body->GetActorLocation(), Rest));
		}
		AddInfo(FString::Printf(TEXT("%.0f kg, %d holders: lowest point %.1f cm, edge %.1f, centre %.1f, shift %.1f"),
			MassKg, Holders, Out.Low, Out.Edge, Out.Center, Out.Shift));
		return Out;
	};
	// The held edge moves on an arc over the far one, so pull up and over.
	const FVector Up(60, 0, 120), Side(-150, 0, 30);
	const FMotion Light = Pull(50.f, 1, Up), Medium = Pull(70.f, 1, Up), Heavy = Pull(200.f, 1, Up);
	const FMotion Pair = Pull(50.f, 2, Up), PairHeavy = Pull(110.f, 2, Up);
	const FMotion Drag = Pull(50.f, 1, Side), DragHeavy = Pull(200.f, 1, Side);
	for (const FMotion& Solo : {Light, Medium, Heavy, PairHeavy, Drag, DragHeavy})
		TestTrue(TEXT("Too few players never take the body off the floor"), Solo.Low < 3.);
	TestTrue(TEXT("One player raises the edge of 50 kg"), Light.Edge > 10.);
	TestTrue(TEXT("One player raises the edge of 70 kg"), Medium.Edge > 5.);
	TestTrue(TEXT("200 kg barely reacts"), Heavy.Edge < 2. && DragHeavy.Shift < 5.);
	TestTrue(TEXT("One player drags 50 kg"), Drag.Shift > 15.);
	TestTrue(TEXT("Two players lift 50 kg"), Pair.Low > 30.);
	TestTrue(TEXT("Two of three raise the edge of 110 kg"), PairHeavy.Edge > 5.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCarryWeightFeel, "Lom.Telekinesis.Carry.WeightFeel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCarryWeightFeel::RunTest(const FString& Parameters)
{
	using namespace LomTKCarryRules;
	constexpr float Drag = 10.f;
	struct FRun { double To90 = 99.; double Peak = 0.; double Late = 0.; double Lag = 0.; };
	// One axis through the centre of mass with the mesh drag of the items: a 100 cm step, then a 200 cm/s walk.
	const auto Run = [](float MassKg, int32 Players, float Dt, EPullModel Model)
	{
		const auto Pull = MakePullResponse(MassKg, Players, Drag, Dt, 100.f, 16.f, Model, 1.f);
		const double Speed = Pull.TargetSpeed(600.f);
		double Position = 0., Velocity = 0., Target = 0.;
		const auto Advance = [&](double Aim)
		{
			Target += FMath::Clamp(Aim - Target, -Speed * Dt, Speed * Dt);
			Velocity += (Pull.Acceleration(FVector(Target - Position, 0, 0), FVector(Velocity, 0, 0)).X
				+ (Pull.DampingCompensation - Drag) * Velocity) * Dt;
			Position += Velocity * Dt;
		};
		FRun Result;
		for (int32 I = 1; I * Dt < 6.; ++I)
		{
			Advance(100.);
			if (Position >= 90. && Result.To90 > 90.) Result.To90 = I * Dt;
			Result.Peak = FMath::Max(Result.Peak, Position);
			if (I * Dt > 5.) Result.Late = FMath::Max(Result.Late, FMath::Abs(Position - 100.));
		}
		Position = Velocity = Target = 0.;
		double Aim = 0.;
		for (int32 I = 1; I * Dt < 4.; ++I)
		{
			Aim += 200. * Dt;
			Advance(Aim);
			Result.Lag = FMath::Max(Result.Lag, Aim - Position);
		}
		return Result;
	};
	for (const EPullModel Model : {EPullModel::TK10, EPullModel::Soft})
	{
		const bool bSoft = Model == EPullModel::Soft;
		for (const float Dt : {1.f / 120.f, 1.f / 60.f, 1.f / 30.f})
		{
			const FString Case = FString::Printf(TEXT("%s %.0f Hz "), bSoft ? TEXT("soft") : TEXT("hard"), 1.f / Dt);
			double Previous = 0.;
			for (float Mass : {1.f, 5.f, 20.f, 40.f, 80.f})
			{
				const FRun Solo = Run(Mass, 1, Dt, Model), Pair = Run(Mass, 2, Dt, Model);
				AddInfo(FString::Printf(TEXT("%s%.0f kg: solo %.2f s peak %.1f lag %.0f | pair %.2f s lag %.0f"), *Case, Mass,
					Solo.To90, Solo.Peak, Solo.Lag, Pair.To90, Pair.Lag));
				TestTrue(Case + TEXT("Every weight arrives, later than a lighter one"), Solo.To90 < 1.5 && Solo.To90 > Previous);
				TestTrue(Case + TEXT("No large overshoot"), Solo.Peak < (bSoft ? 118. : 103.));
				TestTrue(Case + TEXT("Comes to rest"), Solo.Late < 2.);
				TestTrue(Case + TEXT("Follows a walking player"), Solo.Lag < 150.);
				if (Mass >= 5.f) TestTrue(Case + TEXT("A partner makes it quicker"), Pair.To90 < 0.93 * Solo.To90 && Pair.Lag < Solo.Lag);
				if (Mass >= 40.f) TestTrue(Case + TEXT("Much quicker when it is heavy"), Pair.To90 < 0.75 * Solo.To90);
				Previous = Solo.To90;
			}
		}
		constexpr float Dt = 1.f / 60.f;
		const auto Make = [Model](float Mass, int32 Players, float Feel) { return MakePullResponse(Mass, Players, Drag, Dt, 100.f, 16.f, Model, Feel); };
		const auto Same = [](const FPullResponse& A, const FPullResponse& B)
		{
			return A.Stiffness == B.Stiffness && A.Damping == B.Damping && A.MaxAcceleration == B.MaxAcceleration
				&& A.SpeedScale == B.SpeedScale && A.DampingCompensation == B.DampingCompensation
				&& A.SpeedLimit == B.SpeedLimit && A.SettleSeconds == B.SettleSeconds;
		};
		const auto Light = Make(1.f, 1, 1.f), OldLight = Make(1.f, 1, 0.f);
		TestTrue(TEXT("1 kg keeps its response"), Light.Stiffness == OldLight.Stiffness && Light.Damping == OldLight.Damping
			&& Light.MaxAcceleration == OldLight.MaxAcceleration && Light.TargetSpeed(600.f) == OldLight.TargetSpeed(600.f));
		TestTrue(TEXT("Zero is the old response"), Same(Make(39.f, 1, 0.f), MakePullResponse(39.f, 1, Drag, Dt, 100.f, 16.f, Model)));
		TestTrue(TEXT("Only the share of the mass counts"), Same(Make(80.f, 2, 1.f), Make(40.f, 1, 1.f)));
		for (int32 Players : {1, 2, 3, 4})
			TestTrue(TEXT("The strength of the holders adds up"), FMath::IsNearlyEqual(
				Make(200.f, Players, 1.f).MaxAcceleration * 200., Players * 1000. * ComfortKgPerPlayer, 1.));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKSharedStrength, "Lom.Telekinesis.Carry.SharedStrength",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKSharedStrength::RunTest(const FString& Parameters)
{
	auto* Feel = IConsoleManager::Get().FindConsoleVariable(TEXT("Lom.TK.WeightFeel"));
	if (!TestNotNull(TEXT("Setting"), Feel)) return false;
	const float Saved = Feel->GetFloat();
	ON_SCOPE_EXIT { Feel->Set(Saved, ECVF_SetByCode); };
	for (const bool bShared : {true, false})
	{
		Feel->Set(bShared ? 1.f : 0.f, ECVF_SetByCode);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		if (!TestNotNull(TEXT("World"), World)) return false;
		ON_SCOPE_EXIT { World->DestroyWorld(false); };
		const FTransform Spawn(FVector(300, 0, 100));
		auto* Item = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Spawn);
		auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (!TestTrue(TEXT("Item"), Item && Cube)) return false;
		auto* Mesh = Item->GetStaticMeshComponent();
		Item->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(Cube);
		Mesh->SetCollisionProfileName(TEXT("PhysicsActor"));
		Mesh->SetSimulatePhysics(true);
		Item->SetReplicates(true);
		Item->SetReplicateMovement(true);
		if (!Item->HasActorBegunPlay()) Item->DispatchBeginPlay();
		FLomTKPhysicsProfile Profile;
		Profile.MassKg = 80.f;
		Profile.LinearDamping = 10.f;
		Profile.AngularDamping = 18.f;
		auto* Body = World->SpawnActorDeferred<ALomTelekinesisBody>(ALomTelekinesisBody::StaticClass(),
			Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!TestTrue(TEXT("Bound"), Body && Body->BindExternalPickup(Item, Profile, Profile, true))) return false;
		Body->FinishSpawning(Spawn);
		if (!Body->IsActorInitialized()) Body->PostInitializeComponents();
		if (!Body->HasActorBegunPlay()) Body->DispatchBeginPlay();
		if (!TestTrue(TEXT("Uses the item's mesh"), Body->GetMesh() == Mesh)) return false;
		APawn* Players[2] = {};
		for (APawn*& Player : Players)
		{
			Player = World->SpawnActor<APawn>();
			auto* Controller = World->SpawnActor<APlayerController>();
			if (!Player || !Controller) return false;
			Controller->Possess(Player);
		}
		const FVector Center = Item->GetActorLocation();
		const auto Grip = [&](int32 I) { return Body->TryGrip(Players[I], 1, Center + FVector(0, I * 40 - 20, 0), Center + FVector(0, 0, 100)); };
		const auto Step = [Body]() { Body->Tick(1.f / 60.f); };
		TestTrue(TEXT("First player"), Grip(0));
		Step();
		TestEqual(TEXT("One player lifts 80 kg only with shared strength"), Body->GetLastForceCount(), bShared ? 1 : 0);
		TestEqual(TEXT("Otherwise the player only strains"), Body->GetLastStrainCount(), bShared ? 0 : 1);
		TestEqual(TEXT("Minimum"), Body->GetMinGrabbers(), bShared ? 1 : 2);
		TestEqual(TEXT("Visibly overloaded"), Body->IsOverloaded(), bShared);
		// The rule stays fixed until everyone has let go.
		Feel->Set(bShared ? 0.f : 1.f, ECVF_SetByCode);
		TestTrue(TEXT("Second player"), Grip(1));
		Step();
		TestEqual(TEXT("Two players lift it either way"), Body->GetLastForceCount(), 2);
		TestEqual(TEXT("The rule does not change during a hold"), Body->GetMinGrabbers(), bShared ? 1 : 2);
		Body->ReleaseGrip(Players[1], 1);
		Step();
		TestEqual(TEXT("A partner letting go drops it only with the old rule"), Body->GetLastForceCount(), bShared ? 1 : 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKPointPull, "Lom.Telekinesis.Carry.PointPull",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKPointPull::RunTest(const FString& Parameters)
{
	using namespace LomTKCarryRules;
	struct FItem { const TCHAR* Name; double Width; double Height; float MassKg; FVector2D Arm; };
	const FItem Items[] = {
		{TEXT("small box"), 10., 10., 1.f, {5., 1.}},
		{TEXT("box"), 40., 40., 5.f, {20., 10.}},
		{TEXT("large box"), 80., 80., 70.f, {40., 20.}},
		{TEXT("plank"), 330., 10., 5.f, {160., 5.}},
	};
	// A box in the vertical plane, grabbed at its side and held in place for five seconds.
	for (const FItem& Item : Items)
	{
		for (const float Dt : {1.f / 60.f, 1.f / 30.f})
		{
			const FString Case = FString::Printf(TEXT("%s %.0f Hz: "), Item.Name, 1.f / Dt);
			const double Inertia = Item.MassKg * (FMath::Square(Item.Width) + FMath::Square(Item.Height)) / 12.;
			const auto Pull = MakePullResponse(Item.MassKg, 1, 10.f, Dt, 100.f, 16.f, EPullModel::TK10, 1.f);
			const auto Run = [&](bool bHang)
			{
				const auto Grip = MakeHangingGrip(FVector(Item.Arm.X, 0., Item.Arm.Y), FVector(Inertia), Item.MassKg, 980., Dt);
				const double Drag = FMath::Max(0., 1. - (bHang ? HangingAngularDamping : 18.) * Dt);
				FVector Center(-Item.Arm.X, 0., -Item.Arm.Y), Velocity = FVector::ZeroVector;
				double Angle = 0., Spin = 0., Furthest = 0.;
				FVector2D Arm = Item.Arm;
				for (int32 I = 0; I * Dt < 5.; ++I)
				{
					Arm = Item.Arm.GetRotated(FMath::RadiansToDegrees(Angle));
					const FVector Point = Center + FVector(Arm.X, 0., Arm.Y);
					const FVector PointVelocity = Velocity + FVector(-Spin * Arm.Y, 0., Spin * Arm.X);
					const auto Forces = Pull.ResolveForces(-Point, PointVelocity, Velocity, FVector(0., 0., 980.),
						Item.MassKg, Grip.Leverage, 9000.f * Item.MassKg, bHang ? Grip.Share : 0.);
					Velocity += ((Forces.AtAnchor + Forces.AtCenter) / Item.MassKg - FVector(0., 0., 980.)) * Dt;
					Velocity *= 1. - 10. * Dt;
					Center += Velocity * Dt;
					Spin = (Spin + (Arm.X * Forces.AtAnchor.Z - Arm.Y * Forces.AtAnchor.X) / Inertia * Dt) * Drag;
					Angle += Spin * Dt;
					Furthest = FMath::Max(Furthest, Point.Size());
				}
				AddInfo(FString::Printf(TEXT("%shang=%d off vertical %.1f deg, spin %.3f, furthest %.1f cm"), *Case, bHang,
					FMath::RadiansToDegrees(FMath::Atan2(Arm.X, Arm.Y)), Spin, Furthest));
				TestTrue(Case + TEXT("The held point stays near the target"), Furthest < 35.);
				TestTrue(Case + TEXT("Comes to rest"), FMath::Abs(Spin) < 0.05);
				return FMath::Abs(FMath::RadiansToDegrees(FMath::Atan2(Arm.X, Arm.Y)));
			};
			TestTrue(Case + TEXT("Hangs below the held point"), Run(true) < 3.);
			TestTrue(Case + TEXT("Otherwise keeps its orientation"), Run(false) > 55.);
		}
	}
	const FVector Lift(0., 0., 980.);
	const auto Response = MakePullResponse(20.f, 2, 10.f, 1.f / 60.f, 100.f, 16.f, EPullModel::TK10, 1.f);
	const auto Hung = Response.ResolveForces(FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector, Lift, 10.f, 3., 210000.f, 1.);
	TestTrue(TEXT("Each player carries a share of the weight at the held point"), Hung.AtAnchor.Equals(Lift * 10.) && Hung.AtCenter.IsNearlyZero());
	const auto Thin = MakeHangingGrip(FVector(15., 1., 0.), FVector(0.3, 75., 75.), 1., 980., 1.f / 30.f);
	TestTrue(TEXT("A thin item swings no faster than the timestep allows"), Thin.Share > 0. && Thin.Share < 0.2);
	TestTrue(TEXT("Invalid input hangs nothing"), MakeHangingGrip(FVector(5.), FVector::ZeroVector, 1., 980., 0.016f).Share == 0.);

	// The rule reaches an item that is already held, and leaves with the last grip untouched.
	auto* Setting = IConsoleManager::Get().FindConsoleVariable(TEXT("Lom.TK.PointPull"));
	if (!TestNotNull(TEXT("Setting"), Setting)) return false;
	const int32 Saved = Setting->GetInt();
	ON_SCOPE_EXIT { Setting->Set(Saved, ECVF_SetByConsole); };
	const auto Cheat = [this](bool bOn)
	{
		FString Reply;
		TestTrue(TEXT("Cheat"), ALomRagdollTestNPC::RunCheat(nullptr, TEXT("tkpoint"), FString(), bOn, {}, {}, Reply) && !Reply.IsEmpty());
	};
	Cheat(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform Spawn(FVector(300, 0, 100));
	auto* Item = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Spawn);
	auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestTrue(TEXT("Item"), Item && Cube)) return false;
	auto* Mesh = Item->GetStaticMeshComponent();
	Item->SetMobility(EComponentMobility::Movable);
	Mesh->SetStaticMesh(Cube);
	Mesh->SetCollisionProfileName(TEXT("PhysicsActor"));
	Mesh->SetSimulatePhysics(true);
	Item->SetReplicates(true);
	Item->SetReplicateMovement(true);
	if (!Item->HasActorBegunPlay()) Item->DispatchBeginPlay();
	FLomTKPhysicsProfile Rest, Held;
	Rest.MassKg = Held.MassKg = 10.f;
	Rest.LinearDamping = 2.f;
	Rest.AngularDamping = 5.f;
	Held.LinearDamping = 10.f;
	Held.AngularDamping = 18.f;
	auto* Body = World->SpawnActorDeferred<ALomTelekinesisBody>(ALomTelekinesisBody::StaticClass(),
		Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestTrue(TEXT("Bound"), Body && Body->BindExternalPickup(Item, Rest, Held, true))) return false;
	Body->FinishSpawning(Spawn);
	if (!Body->IsActorInitialized()) Body->PostInitializeComponents();
	if (!Body->HasActorBegunPlay()) Body->DispatchBeginPlay();
	auto* Player = World->SpawnActor<APawn>();
	auto* Controller = World->SpawnActor<APlayerController>();
	if (!Player || !Controller) return false;
	Controller->Possess(Player);
	const FVector Side = Item->GetActorLocation() + FVector(0, 40, 0);
	TestTrue(TEXT("Grip"), Body->TryGrip(Player, 1, Side, Side));
	TestTrue(TEXT("Switched off"), !Body->HangsFromGrips() && Mesh->GetAngularDamping() == 18.f);
	Cheat(true);
	Body->Tick(1.f / 60.f);
	TestTrue(TEXT("Applies to a held item"), Body->HangsFromGrips() && Mesh->GetAngularDamping() == HangingAngularDamping);
	Cheat(false);
	Body->Tick(1.f / 60.f);
	TestTrue(TEXT("And back"), !Body->HangsFromGrips() && Mesh->GetAngularDamping() == 18.f);
	Cheat(true);
	Body->Tick(1.f / 60.f);
	const auto Hangs = [&](bool bExpected)
	{
		return Body->HangsFromGrips() == bExpected && Mesh->GetAngularDamping() == (bExpected ? HangingAngularDamping : 18.f);
	};
	TestTrue(TEXT("Hangs before a turn"), Hangs(true));
	Body->UpdateGrip(Player, 1, Side, FVector2D(40., 0.));
	Body->Tick(1.f / 60.f);
	TestTrue(TEXT("A manual turn ends the hanging"), Hangs(false));
	auto* Partner = World->SpawnActor<APawn>();
	auto* PartnerController = World->SpawnActor<APlayerController>();
	if (!Partner || !PartnerController) return false;
	PartnerController->Possess(Partner);
	const FVector Other = Item->GetActorLocation() - FVector(0, 40, 0);
	TestTrue(TEXT("Partner"), Body->TryGrip(Partner, 1, Other, Other));
	Body->ReleaseGrip(Player, 1);
	Body->Tick(1.f / 60.f);
	TestTrue(TEXT("The turn is kept while anyone still holds the item"), Hangs(false));
	Body->ReleaseGrip(Partner, 1);
	TestTrue(TEXT("Second hold"), Body->TryGrip(Player, 2, Side, Side));
	Body->Tick(1.f / 60.f);
	TestTrue(TEXT("The next hold hangs again"), Hangs(true));
	Body->ReleaseGrip(Player, 2);
	TestEqual(TEXT("A released item rests with its own damping"), Mesh->GetAngularDamping(), 5.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKCarryMassChange, "Lom.Telekinesis.Carry.MassChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKCarryMassChange::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	const FTransform Spawn(FVector(300, 0, 100));
	auto* Body = World->SpawnActorDeferred<ALomTelekinesisBody>(ALomTelekinesisBody::StaticClass(),
		Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("Beam"), Body)) return false;
	Body->ConfigureTrial(true, false);
	Body->FinishSpawning(Spawn);
	if (!Body->IsActorInitialized()) Body->PostInitializeComponents();
	const FVector Center = Body->GetActorLocation();
	APawn* Players[3] = {};
	for (int32 I = 0; I < 3; ++I)
	{
		Players[I] = World->SpawnActor<APawn>();
		auto* Controller = World->SpawnActor<APlayerController>();
		if (!Players[I] || !Controller)
		{
			AddError(TEXT("Could not spawn participant"));
			return false;
		}
		Controller->Possess(Players[I]);
	}
	const auto Step = [Body]() { Body->Tick(1.f / 60.f); };
	const auto Grip = [&](int32 I)
	{
		const FVector Anchor = Center + FVector(0, (I - 1) * 90, 0);
		return Body->TryGrip(Players[I], 1, Anchor, Anchor + FVector(150, 0, 100));
	};
	const auto Vote = [&](int32 I) { return Body->RequestThrow(Players[I], 1, FVector::ForwardVector); };

	TestTrue(TEXT("First anchor"), Grip(0));
	TestFalse(TEXT("One pawn cannot supply two grips"), Grip(0));
	Step();
	TestEqual(TEXT("One cannot carry 80 kg"), Body->GetLastForceCount(), 0);
	TestFalse(TEXT("No solo vote"), Vote(0));
	TestTrue(TEXT("Second anchor"), Grip(1));
	Step();
	TestEqual(TEXT("Two can lift 80 kg"), Body->GetLastForceCount(), 2);
	TestTrue(TEXT("First vote"), Vote(0));
	TestEqual(TEXT("One vote pending at 80 kg"), Body->GetPendingThrowCount(), 1);
	Body->GetMesh()->SetMassOverrideInKg(NAME_None, 60.f);
	Step();
	TestEqual(TEXT("60 kg still requires two players"), Body->GetMinGrabbers(), 2);
	TestEqual(TEXT("Both players keep pulling at 60 kg"), Body->GetLastForceCount(), 2);
	TestEqual(TEXT("Changing load cancels votes even at the same minimum"), Body->GetPendingThrowCount(), 0);
	TestEqual(TEXT("No impulse after changing load"), Body->GetThrowCount(), 0);
	TestTrue(TEXT("The same player may vote again at 60 kg"), Vote(0));
	TestEqual(TEXT("Only the fresh 60 kg vote is pending"), Body->GetPendingThrowCount(), 1);
	Body->GetMesh()->SetMassOverrideInKg(NAME_None, 40.f);
	Step();
	TestEqual(TEXT("Lower minimum detected before throw"), Body->GetMinGrabbers(), 1);
	TestEqual(TEXT("Lower minimum cannot complete an old vote"), Body->GetThrowCount(), 0);
	TestEqual(TEXT("Votes cleared on decrease"), Body->GetPendingThrowCount(), 0);

	TestTrue(TEXT("Fresh vote at 40 kg"), Vote(0));
	Body->GetMesh()->SetMassOverrideInKg(NAME_None, 81.f);
	Body->RefreshCarryRequirements();
	TestEqual(TEXT("Higher minimum published"), Body->GetMinGrabbers(), 3);
	TestEqual(TEXT("Votes cleared on increase"), Body->GetPendingThrowCount(), 0);
	Step();
	TestEqual(TEXT("Both anchors kept"), Body->GetGripCount(), 2);
	TestEqual(TEXT("Two cannot carry 81 kg"), Body->GetLastForceCount(), 0);
	TestEqual(TEXT("No impulse on increase"), Body->GetThrowCount(), 0);
	TestTrue(TEXT("Third anchor"), Grip(2));
	Step();
	TestEqual(TEXT("Three forces"), Body->GetLastForceCount(), 3);
	TestTrue(TEXT("First of three votes"), Vote(0));
	TestTrue(TEXT("Second of three votes"), Vote(1));
	Step();
	TestEqual(TEXT("Two cannot throw 81 kg"), Body->GetThrowCount(), 0);
	Body->ReleaseGrip(Players[2], 1);
	Step();
	TestEqual(TEXT("Loss stops carrying"), Body->GetLastForceCount(), 0);
	TestEqual(TEXT("Loss cancels votes"), Body->GetPendingThrowCount(), 0);
	TestTrue(TEXT("Third player returns"), Body->TryGrip(Players[2], 2, Center, Center));
	Step();
	TestEqual(TEXT("Three forces restored"), Body->GetLastForceCount(), 3);
	TestEqual(TEXT("No votes restored"), Body->GetPendingThrowCount(), 0);
	return true;
}

#endif
