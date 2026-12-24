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
	TestTrue(TEXT("Compiled StateTree"), AI->BehaviorTreeAsset && AI->BehaviorTreeAsset->IsReadyToRun());
	for (const TCHAR* Phase : {TEXT("Idle"), TEXT("Guard"), TEXT("Agitated"), TEXT("Escape")})
	{
		const auto* Cue = Pig->Voice->FindCue(FGameplayTag::RequestGameplayTag(FName(FString(TEXT("Jelly.AI.Voice.")) + Phase)));
		if (TestNotNull(Phase, Cue)) TestEqual(TEXT("Idle is quiet"), Cue->bEmitGameplayNoise, FString(Phase) != TEXT("Idle"));
	}
	auto* Profile = LoadObject<ULomIdleProfile>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Pig/Data/DA_PigIdle.DA_PigIdle"));
	if (!TestNotNull(TEXT("Idle profile"), Profile)) return false;
	TestTrue(TEXT("Idle and SO choices"), !Profile->Options.IsEmpty() && Profile->SmartObjectWeight > 0.f);
	return true;
}
#endif
