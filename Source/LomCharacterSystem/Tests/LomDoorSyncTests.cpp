#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "../Private/LomDoorSyncComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDoorAngle, "Lom.Door.Angle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDoorAngle::RunTest(const FString& Parameters)
{
	for (const float Yaw : {0.f, 90.f, 179.f, -135.f})
	{
		const FQuat Closed = FRotator(0.f, Yaw, 0.f).Quaternion();
		for (const float Angle : {-90.f, -20.f, 0.f, 8.f, 90.f})
			TestEqual(FString::Printf(TEXT("Yaw %.0f angle %.0f"), Yaw, Angle),
				LomDoorSwing::Angle(Closed, LomDoorSwing::Rotation(Closed, Angle)), Angle, 0.01f);
	}
	const FTransform Closed(FRotator(0.f, 90.f, 0.f), FVector(100., 50., 0.), FVector(1., 2., 1.));
	const FVector Hinge(-3.1, 0., 0.);
	TestTrue(TEXT("Closed pose is untouched"), LomDoorSwing::Pose(Closed, Hinge, 0.f).Equals(Closed, 0.001));
	for (const float Angle : {-90.f, 45.f, 90.f})
		TestTrue(TEXT("The hinge stays in place"), LomDoorSwing::Pose(Closed, Hinge, Angle).TransformPositionNoScale(Hinge)
			.Equals(Closed.TransformPositionNoScale(Hinge), 0.001));
	const FLomDoorSwing Swing = FLomDoorSwing::Pack(-87.654f, 123.45f, true);
	TestEqual(TEXT("Packed angle"), Swing.GetAngle(), -87.654f, 0.006f);
	TestEqual(TEXT("Packed speed"), Swing.GetSpeed(), 123.45f, 0.06f);
	TestTrue(TEXT("A resting door does not send updates"),
		FLomDoorSwing::Pack(10.f, 0.f, true) == FLomDoorSwing::Pack(10.001f, 0.01f, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDoorCorrection, "Lom.Door.Correction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDoorCorrection::RunTest(const FString& Parameters)
{
	for (const float Dt : {1.f / 120.f, 1.f / 60.f, 1.f / 30.f})
	{
		float Angle = 40.f, Speed = 150.f, Lowest = Angle;
		for (float Time = 0.f; Time < 1.5f; Time += Dt)
		{
			Speed = LomDoorSwing::CorrectedSpeed(Speed, 0.f - Angle, 0.f, Dt, false);
			Angle += Speed * Dt;
			Lowest = FMath::Min(Lowest, Angle);
		}
		TestTrue(TEXT("Released door joins the server"), FMath::Abs(Angle) < 1.5f);
		TestTrue(TEXT("Without swinging far past it"), Lowest > -6.f);
	}
	constexpr float Dt = 1.f / 60.f;
	TestTrue(TEXT("The pushing player leads"), LomDoorSwing::CorrectedSpeed(120.f, -5.f, 0.f, Dt, true) > 110.f);
	TestTrue(TEXT("A large lead is pulled back harder"),
		LomDoorSwing::CorrectedSpeed(120.f, -40.f, 0.f, Dt, true) < LomDoorSwing::CorrectedSpeed(120.f, -5.f, 0.f, Dt, true) - 20.f);
	TestEqual(TEXT("No time, no change"), LomDoorSwing::CorrectedSpeed(50.f, 10.f, 0.f, 0.f, true), 50.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDoorHolders, "Lom.Door.Holders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDoorHolders::RunTest(const FString& Parameters)
{
	auto* Component = NewObject<ULomDoorSyncComponent>();
	auto* First = GetMutableDefault<AActor>();
	auto* Second = GetMutableDefault<APawn>();
	TestTrue(TEXT("First"), Component->SetHolder(First, true));
	TestTrue(TEXT("Second"), Component->SetHolder(Second, true));
	TestTrue(TEXT("Repeated start counts once"), Component->SetHolder(Second, true));
	TestTrue(TEXT("Still held by the first"), Component->SetHolder(Second, false));
	TestFalse(TEXT("Free"), Component->SetHolder(First, false));
	TestFalse(TEXT("Missing player"), Component->SetHolder(nullptr, true));
	return true;
}

#endif
