#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomPigAIController.h"
#include "AI/LomPigCharacter.h"
#include "AI/LomActivityAnimInstance.h"
#include "AI/LomAIVoiceComponent.h"
#include "AI/LomIdleProfile.h"
#include "Components/SkeletalMeshComponent.h"
#include "StateTree.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomPigStimulusTest, "Lom.AI.Pig.Stimuli", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLomPigStimulusTest::RunTest(const FString& Parameters)
{
	FLomPigStimuli S;
	TestFalse(TEXT("One sound"), S.Hear(0., 4.f));
	TestFalse(TEXT("Two sounds"), S.Hear(1., 4.f));
	TestFalse(TEXT("Old sound expired"), S.Hear(4.5, 4.f));
	TestTrue(TEXT("Three sounds within window"), S.Hear(4.8, 4.f));
	TestFalse(TEXT("Sound count reset"), S.Hear(4.9, 4.f));
	TestFalse(TEXT("One contact only startles"), S.Hit(0., 2.5f, 3));
	TestFalse(TEXT("Late contact starts fresh"), S.Hit(4., 2.5f, 3));
	TestFalse(TEXT("Second contact extends"), S.Hit(5., 2.5f, 3));
	TestTrue(TEXT("Repeated provocation escalates"), S.Hit(6., 2.5f, 3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomPigGuardNoiseTest, "Lom.AI.Pig.GuardNoise", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLomPigGuardNoiseTest::RunTest(const FString& Parameters)
{
	using Phase = ELomPigPhase;
	FLomPigStimuli S;
	for (int32 I = 0; I < 8; ++I)
	{
		TestFalse(TEXT("Snorts cannot start Guard"), S.ReactToNoise(I * .4, 4.f, Phase::Idle, true, false));
		TestFalse(TEXT("Snorts cannot turn or prolong Guard"), S.ReactToNoise(I * .4, 4.f, Phase::Guard, true, false));
	}
	TestTrue(TEXT("Snorts leave no queued sounds"), S.Sounds.IsEmpty());
	TestFalse(TEXT("First squeal"), S.ReactToNoise(4., 4.f, Phase::Idle, false, false));
	TestFalse(TEXT("Second squeal"), S.ReactToNoise(5., 4.f, Phase::Idle, false, false));
	TestTrue(TEXT("Repeated squeals trigger Guard"), S.ReactToNoise(6., 4.f, Phase::Idle, false, false));
	TestFalse(TEXT("Player outranks squeal"), S.ReactToNoise(7., 4.f, Phase::Guard, false, true));
	TestFalse(TEXT("Player outranks other noise"), S.ReactToNoise(8., 4.f, Phase::Guard, false, true));
	TestTrue(TEXT("Ordinary sound after player leaves"), S.ReactToNoise(9., 4.f, Phase::Guard, false, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomPigAssetsTest, "Lom.AI.Pig.Configuration", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLomPigAssetsTest::RunTest(const FString& Parameters)
{
	auto* Class = LoadClass<ALomPigCharacter>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Pig/BP_J_Pig.BP_J_Pig_C"));
	if (!TestNotNull(TEXT("Pig character"), Class)) return false;
	auto* Pig = Class->GetDefaultObject<ALomPigCharacter>();
	auto* Mesh = Pig->GetMesh();
	TestNotNull(TEXT("Pig mesh"), Mesh->GetSkeletalMeshAsset());
	TestTrue(TEXT("Pig anim instance"), Mesh->GetAnimClass() && Mesh->GetAnimClass()->IsChildOf(ULomActivityAnimInstance::StaticClass()));
	auto* AI = Pig->AIControllerClass ? Cast<ALomPigAIController>(Pig->AIControllerClass->GetDefaultObject()) : nullptr;
	if (!TestNotNull(TEXT("Controller"), AI)) return false;
	const auto* Tree = LoadObject<UStateTree>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Pig/StateTree/ST_Pig.ST_Pig"));
	TestTrue(TEXT("Compiled StateTree"), Tree && Tree->IsReadyToRun());
	for (const TCHAR* Phase : {TEXT("Idle"), TEXT("Guard"), TEXT("Agitated"), TEXT("Escape")})
	{
		const auto* Cue = Pig->Voice->FindCue(FGameplayTag::RequestGameplayTag(FName(FString(TEXT("Jelly.AI.Voice.")) + Phase)));
		if (TestNotNull(Phase, Cue))
			TestEqual(TEXT("Only a squeal can alert people"), Cue->bEmitGameplayNoise,
				FString(Phase) == TEXT("Agitated") || FString(Phase) == TEXT("Escape"));
	}
	auto* Profile = LoadObject<ULomIdleProfile>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Pig/Data/DA_PigIdle.DA_PigIdle"));
	if (!TestNotNull(TEXT("Idle profile"), Profile)) return false;
	TestTrue(TEXT("Idle and SO choices"), !Profile->Options.IsEmpty() && Profile->SmartObjectWeight > 0.f);
	return true;
}
#endif
