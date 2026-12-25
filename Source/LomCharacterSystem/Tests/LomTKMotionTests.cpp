#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Telekinesis/LomTKMotionProbe.h"
#include "Telekinesis/LomTelekinesisBody.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMotionGripOffset, "Lom.Telekinesis.Motion.GripOffset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMotionGripOffset::RunTest(const FString& Parameters)
{
	FVector Velocity(100., 0., 0.);
	const auto Advance = [&](FVector Fixed, FVector Error, bool bSettling, double Lead = 10.)
	{
		return FLomMotionSmoother::LeadGripOffset(Fixed, Error, Lead, 0.02, bSettling, Velocity);
	};
	const FVector Distant(50., 0., 0.);
	const double First = Advance({}, Distant, false).X;
	TestTrue(TEXT("Immediate motion"), First > 1.8 && First <= 2.);
	TestEqual(TEXT("Spring velocity is left alone"), Velocity.X, 100.);
	Velocity = FVector::ZeroVector;
	const double Near = Advance({5., 0., 0.}, Distant, false).X / 5.;
	const double Far = Advance({20., 0., 0.}, Distant, false).X / 20.;
	TestTrue(TEXT("Pull back grows with the lead"), Near > 0.9 && Far < Near && Far > 0.5);
	const double Step = Advance({15.2, 0., 0.}, Distant, false).X - Advance({15., 0., 0.}, Distant, false).X;
	TestTrue(TEXT("No hard limit inside the working range"), Step > 0.1 && Step < 0.2);
	TestTrue(TEXT("Safety limit"), Advance({40., 40., 0.}, Distant, false).Size() <= 25. + UE_DOUBLE_KINDA_SMALL_NUMBER);
	Velocity = FVector(300., 0., 0.);
	const double Forward = Advance({}, {1., 8., 0.}, true).X;
	TestTrue(TEXT("Do not spend lateral error as forward travel"), Forward > 0.9 && Forward <= 1.);
	TestEqual(TEXT("Reconciled velocity"), Velocity.X, 50.);
	TestTrue(TEXT("No outward step after crossing the aim"), Advance({}, {-1., 2., 0.}, true).IsNearlyZero());
	TestTrue(TEXT("Outward momentum cleared"), Velocity.IsNearlyZero());
	Velocity = Distant;
	TestTrue(TEXT("No lead allowed"), Advance(Distant, Distant, false, 0.).IsNearlyZero());
	TestTrue(TEXT("No hidden momentum"), Velocity.IsNearlyZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMotionStep, "Lom.Telekinesis.Motion.Step",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMotionStep::RunTest(const FString& Parameters)
{
	using namespace LomTKMotion;
	FProbe Probe;
	Probe.Begin(EPhase::Step, 10., FVector::ZeroVector, FVector(-3., 0., 0.));
	const auto Add = [&Probe](double Time, double Raw, double Display)
	{
		Probe.Sample(10. + Time, FTransform(FVector(205. - Raw, 0., 0.)), FTransform(FVector(210. - Display, 0., 0.)),
			FVector(Time == 0. ? 200. : 100., Time * 50., 0.));
	};
	Add(0., 0., 0.);
	Add(0.08, 20., 0.);
	Add(0.20, 80., 30.);
	Add(0.30, 110., 50.);
	Add(0.40, 70., 60.);
	FResult Result;
	if (!TestTrue(TEXT("Valid step"), Probe.Measure(Result))) return false;
	TestTrue(TEXT("Projected input displacement"), FMath::IsNearlyEqual(Result.StepCm, 100.));
	TestTrue(TEXT("Interpolated t50"), FMath::IsNearlyEqual(Result.Physics.T50Ms, 140.));
	TestTrue(TEXT("First t90 survives rebound"), FMath::IsNearlyEqual(Result.Physics.T90Ms, 200. + 100. / 3.));
	TestTrue(TEXT("Overshoot"), FMath::IsNearlyEqual(Result.Physics.PeakPct, 110.));
	TestEqual(TEXT("Passing through the band is not settling"), Result.Physics.Settle5Ms, -1.);
	TestTrue(TEXT("Peak displacement is independent of speed"), FMath::IsNearlyEqual(Result.Physics.MaxStepCm, 60.));
	TestTrue(TEXT("Reversing from +300 to -400 counts as 700"), FMath::IsNearlyEqual(Result.Physics.P95DeltaVCmPerSec, 700.));
	TestTrue(TEXT("Velocity uses each interval"), FMath::IsNearlyEqual(Result.Physics.PeakSpeedCmPerSec, 500.));
	TestTrue(TEXT("Independent visual origin"), FMath::IsNearlyEqual(Result.Visual.T50Ms, 300.));
	TestEqual(TEXT("A 60% response never reached 90%"), Result.Visual.T90Ms, -1.);
	TestTrue(TEXT("Same-frame separation"), FMath::IsNearlyEqual(Result.MaxGapCm, 65.));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMotionSettling, "Lom.Telekinesis.Motion.Settling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMotionSettling::RunTest(const FString& Parameters)
{
	using namespace LomTKMotion;
	FProbe Probe;
	Probe.Begin(EPhase::Step, 0., FVector::ZeroVector, FVector::ForwardVector);
	const auto Add = [&Probe](double Time, double Raw, double Display)
	{
		Probe.Sample(Time, FTransform(FVector(Raw, 0., 0.)), FTransform(FVector(Display, 0., 0.)),
			FVector(Time == 0. ? 0. : 100., 0., 0.));
	};
	Add(0., 0., 0.);
	Add(0.10, 100., 90.);
	Add(0.20, 110., 100.);
	Add(0.30, 100., 100.);
	Add(0.40, 100., 100.);
	FResult Result;
	if (!TestTrue(TEXT("Rebound step"), Probe.Measure(Result))) return false;
	TestEqual(TEXT("Only 150 ms observed since re-entry"), Result.Physics.Settle5Ms, -1.);
	TestTrue(TEXT("Entry from below"), FMath::IsNearlyEqual(Result.Visual.Settle5Ms, 150.));
	Add(0.45, 100., 100.);
	if (!TestTrue(TEXT("Long enough after rebound"), Probe.Measure(Result))) return false;
	TestTrue(TEXT("Last entry from above"), FMath::IsNearlyEqual(Result.Physics.Settle5Ms, 250.));
	Add(0.70, 94., 100.);
	if (!TestTrue(TEXT("Late excursion"), Probe.Measure(Result))) return false;
	TestEqual(TEXT("Leaving the band cancels settling"), Result.Physics.Settle5Ms, -1.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMotionJitter, "Lom.Telekinesis.Motion.Jitter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMotionJitter::RunTest(const FString& Parameters)
{
	using namespace LomTKMotion;
	FProbe Probe;
	Probe.Begin(EPhase::Sweep, 0., FVector::ZeroVector, FVector::ForwardVector);
	// Twenty velocity differences. The single spike must not become the 95th percentile.
	for (int32 I = 0; I <= 21; ++I)
	{
		const FVector Aim(10. * I, 0., 0.);
		const FVector Raw = Aim + FVector(0., (I % 2) * 2., I == 21 ? 30. : 0.);
		Probe.Sample(I * 0.1, FTransform(Raw), FTransform(Aim), Aim);
	}
	FResult Result;
	if (!TestTrue(TEXT("Sweep with lateral jitter"), Probe.Measure(Result))) return false;
	TestTrue(TEXT("P95 sees lateral reversals"), FMath::IsNearlyEqual(Result.Physics.P95DeltaVCmPerSec, 40.));
	TestTrue(TEXT("Maximum still catches the spike"), Result.Physics.MaxStepCm > 30.);
	TestTrue(TEXT("Steady visual velocity"), FMath::IsNearlyZero(Result.Visual.P95DeltaVCmPerSec));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMotionRest, "Lom.Telekinesis.Motion.Rest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMotionRest::RunTest(const FString& Parameters)
{
	using namespace LomTKMotion;
	FProbe Probe;
	Probe.Begin(EPhase::Rest, 0., FVector(10., 0., 0.), FVector::ZeroVector);
	const auto Add = [&Probe](double Time, double Angle, double VisualZ, double AimZ)
	{
		Probe.Sample(Time, FTransform(FQuat(FVector::UpVector, FMath::DegreesToRadians(Angle)), FVector::ZeroVector),
			FTransform(FVector(0., 0., VisualZ)), FVector(0., 0., AimZ));
	};
	Add(0., 180., 0., 0.);
	Add(0.1, 179., -2., 0.5);
	Add(0.2, -179., 1., -0.5);
	FResult Result;
	if (!TestTrue(TEXT("Valid rest"), Probe.Measure(Result))) return false;
	const double Chord = 20. * FMath::Sin(FMath::DegreesToRadians(1.));
	TestTrue(TEXT("Rotation moves an off-centre point"), FMath::IsNearlyEqual(Result.Physics.SpanCm, Chord, 1.e-5));
	TestTrue(TEXT("Shortest arc across the wrap"), FMath::IsNearlyEqual(Result.Physics.AngleSpanDeg, 2., 1.e-5));
	TestTrue(TEXT("Angular velocity in degrees per second"), FMath::IsNearlyEqual(Result.Physics.PeakSpinDegPerSec, 20., 1.e-5));
	TestTrue(TEXT("Actual peak-to-peak span"), FMath::IsNearlyEqual(Result.Visual.SpanCm, 3.));
	TestEqual(TEXT("Vertical travel in the visible mesh"), Result.Visual.VerticalSpanCm, 3.);
	TestEqual(TEXT("Horizontal rotation has no vertical drift"), Result.Physics.VerticalSpanCm, 0.);
	TestTrue(TEXT("Mean speed includes return travel"), FMath::IsNearlyEqual(Result.Visual.MeanSpeedCmPerSec, 25.));
	TestTrue(TEXT("Camera jitter is separate"), FMath::IsNearlyEqual(Result.AimSpanCm, 1.));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMotionSweep, "Lom.Telekinesis.Motion.Sweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMotionSweep::RunTest(const FString& Parameters)
{
	using namespace LomTKMotion;
	for (int32 Hz : {12, 60, 120})
	{
		FProbe Probe;
		Probe.Begin(EPhase::Sweep, 100., FVector::ZeroVector, FVector::RightVector);
		for (int32 I = 0; I <= Hz * 4; ++I)
		{
			const double Time = (I + (I % 2 ? 0.2 : 0.)) / Hz;
			const auto Signal = [](double T, double Amplitude)
			{
				return FVector(0., 90000. + Amplitude * FMath::Sin(UE_DOUBLE_PI * T), 0.);
			};
			Probe.Sample(100. + Time, FTransform(Signal(Time - 0.110, 60.)),
				FTransform(Signal(Time - 0.235, 45.)), Signal(Time, 75.));
		}
		FResult Result;
		if (!TestTrue(FString::Printf(TEXT("Valid sweep at %d Hz"), Hz), Probe.Measure(Result))) return false;
		TestTrue(TEXT("Delay of physical point"), FMath::IsNearlyEqual(Result.Physics.LagMs, 110., 5.));
		TestTrue(TEXT("Delay of visible point"), FMath::IsNearlyEqual(Result.Visual.LagMs, 235., 5.));
		TestTrue(TEXT("Amplitude change preserves correlation"),
			Result.Physics.Correlation > 0.999 && Result.Visual.Correlation > 0.999);
		TestTrue(TEXT("Visible range is independent of input"), FMath::IsNearlyEqual(Result.Visual.SpanCm, 90., 2.));
		bool bReversed = false;
		TestTrue(TEXT("Manual motion with a direction change"), Probe.MeasureManual(Result, bReversed) && bReversed);
		TestTrue(TEXT("Manual visible delay"), FMath::IsNearlyEqual(Result.Visual.LagMs, 235., 5.));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKMotionValidity, "Lom.Telekinesis.Motion.Validity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKMotionValidity::RunTest(const FString& Parameters)
{
	using namespace LomTKMotion;
	FProbe Probe;
	FResult Result;
	const FTransform Still = FTransform::Identity;
	Probe.Begin(EPhase::Step, 0., FVector::ZeroVector, FVector::ForwardVector);
	for (double Time : {0., 0.1, 0.2}) Probe.Sample(Time, Still, Still, FVector::ZeroVector);
	TestFalse(TEXT("No step in the input"), Probe.Measure(Result));
	Probe.Begin(EPhase::Rest, 0., FVector::ZeroVector, FVector::ZeroVector);
	for (double Time : {0., 0.1, 0.2}) Probe.Sample(Time, Still, Still);
	TestTrue(TEXT("Stationary data is valid at rest"), Probe.Measure(Result));
	TestEqual(TEXT("Absent aim differs from zero jitter"), Result.AimSpanCm, -1.);
	Probe.Sample(0.2, Still, Still);
	TestFalse(TEXT("Duplicate time"), Probe.Measure(Result));
	Probe.Begin(EPhase::Sweep, 0., FVector::ZeroVector, FVector::ForwardVector);
	for (int32 I = 0; I <= 40; ++I) Probe.Sample(I / 20., Still, Still, FVector(I, 0., 0.));
	TestTrue(TEXT("Unresponsive body is a measurable outcome"), Probe.Measure(Result));
	TestEqual(TEXT("No correlation is not zero lag"), Result.Visual.LagMs, -1.);
	bool bReversed = true;
	TestTrue(TEXT("One-way manual motion has no reliable lag"), Probe.MeasureManual(Result, bReversed) && !bReversed);
	Probe.Sample(std::numeric_limits<double>::infinity(), Still, Still, FVector::ZeroVector);
	TestFalse(TEXT("Invalid clock"), Probe.Measure(Result));
	return true;
}

#endif
