#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/StateTree/LomStateTreeTask_Escape.h"
#include "AI/StateTree/LomStateTreeTask_ReturnToHabitat.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomReturnRouteTest, "Lom.AI.Navigation.ReturnRoute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomReturnRouteTest::RunTest(const FString& Parameters)
{
	const TArray<FVector> Path = { FVector::ZeroVector, FVector(0., 100., 0.), FVector(0., 100., 0.), FVector(400., 100., 0.) };
	using FData = FLomReturnToHabitatInstanceData;
	TestEqual(TEXT("Direct mode"), FData::PointAlongRoute(Path, 0.f), Path.Last());
	TestEqual(TEXT("Before corner"), FData::PointAlongRoute(Path, 60.f), FVector(0., 60., 0.));
	TestEqual(TEXT("Corner with repeated vertex"), FData::PointAlongRoute(Path, 100.f), Path[1]);
	TestEqual(TEXT("Follow detour around fence"), FData::PointAlongRoute(Path, 250.f), FVector(150., 100., 0.));
	TestEqual(TEXT("Last short leg"), FData::PointAlongRoute(Path, 600.f), Path.Last());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomEscapeRouteTest, "Lom.AI.Navigation.EscapeRoute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomEscapeRouteTest::RunTest(const FString& Parameters)
{
	const FVector Threat(0., 0., 70.);
	const FVector Start(200., 0., 0.);
	const FVector End(900., 0., 0.);
	const TArray<FVector> Straight = {Start, End};
	const TArray<FVector> Around = {Start, FVector(200., 300., 0.), End};
	const TArray<FVector> Unsafe = {Start, FVector(-100., 0., 0.), End};
	const TArray<FVector> Closer = {Start, FVector(90., 0., 0.)};
	using FData = FLomEscapeInstanceData;
	const FVector Clear = FVector::ZeroVector;
	TestTrue(TEXT("Prefer a short path away"), FData::ScoreRoute(Straight, Threat, Clear) > FData::ScoreRoute(Around, Threat, Clear));
	TestEqual(TEXT("Reject crossing threat between vertices"), FData::ScoreRoute(Unsafe, Threat, Clear), -DBL_MAX);
	TestEqual(TEXT("Reject loss of distance"), FData::ScoreRoute(Closer, Threat, Clear), -DBL_MAX);
	TestEqual(TEXT("Skip blocked first segment"), FData::ScoreRoute(Straight, Threat, FVector::ForwardVector), -DBL_MAX);
	TestTrue(TEXT("Keep lateral detour"), FData::ScoreRoute(Around, Threat, FVector::ForwardVector) > 0.);
	TestTrue(TEXT("Escape direct contact"), FData::ScoreRoute(Straight, Start, Clear) > 0.);
	return true;
}
#endif
