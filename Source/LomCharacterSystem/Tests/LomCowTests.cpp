#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomCowAIController.h"
#include "AI/LomCowCharacter.h"
#include "AI/LomActivityAnimInstance.h"
#include "AI/LomAnimalNavigation.h"
#include "AI/LomAIVoiceComponent.h"
#include "AI/LomIdleProfile.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "StateTree.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomCowReactionTest, "Lom.AI.Cow.Reaction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomCowReactionTest::RunTest(const FString& Parameters)
{
	FLomCowReaction Cow;
	TestFalse(TEXT("Initially calm"), Cow.bAgitated);
	TestTrue(TEXT("First contact starts a reaction"), Cow.Stimulate(1., 7.f));
	TestFalse(TEXT("Repeat keeps the same reaction"), Cow.Stimulate(5., 7.f));
	TestFalse(TEXT("Original deadline cannot end it"), Cow.TryCalm(8., false));
	TestFalse(TEXT("Touch prevents calming"), Cow.TryCalm(12., true));
	TestTrue(TEXT("Calm after separation"), Cow.TryCalm(12.2, false));
	TestFalse(TEXT("No second completion"), Cow.TryCalm(15., false));
	TestTrue(TEXT("Next independent episode"), Cow.Stimulate(16., 7.f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomCowAssetsTest, "Lom.AI.Cow.Configuration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomCowAssetsTest::RunTest(const FString& Parameters)
{
	auto* Class = LoadClass<ALomCowCharacter>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Cow/BP_J_Cow.BP_J_Cow_C"));
	if (!TestNotNull(TEXT("Cow"), Class)) return false;
	auto* Cow = Class->GetDefaultObject<ALomCowCharacter>();
	auto* Mesh = Cow->GetMesh();
	if (!TestNotNull(TEXT("Cow mesh"), Mesh->GetSkeletalMeshAsset())) return false;
	TestTrue(TEXT("AnimBP receives behavior"), Mesh->GetAnimClass() && Mesh->GetAnimClass()->IsChildOf(ULomActivityAnimInstance::StaticClass()));
	const auto* AI = Cow->AIControllerClass ? Cast<ALomCowAIController>(Cow->AIControllerClass->GetDefaultObject()) : nullptr;
	if (!TestNotNull(TEXT("Controller"), AI)) return false;
	TestTrue(TEXT("Compiled StateTree"), AI->CowTree && AI->CowTree->IsReadyToRun());
	TestTrue(TEXT("Indoor exclusion filter"), AI->GetDefaultNavigationFilterClass() == ULomOutdoorAnimalFilter::StaticClass());
	const auto* Idle = Cow->Voice->FindCue(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Idle")));
	const auto* Alert = Cow->Voice->FindCue(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Agitated")));
	TestTrue(TEXT("Only agitation raises a noise"), Idle && !Idle->bEmitGameplayNoise && Alert && Alert->bEmitGameplayNoise);
	const auto* Profile = LoadObject<ULomIdleProfile>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Cow/Data/DA_CowIdle.DA_CowIdle"));
	if (!TestNotNull(TEXT("Idle profile"), Profile)) return false;
	TestTrue(TEXT("Cow slots"), Profile->UserTags.HasTagExact(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Users.Cow"))));
	TestTrue(TEXT("Local and Smart Object choices"), !Profile->Options.IsEmpty() && Profile->SmartObjectWeight > 0.f && Profile->Preferences.Num() == 4);
	for (const auto& Option : Profile->Options)
		TestNotNull(TEXT("Compatible local animation"), FLomActivityClip::FindForSkeleton(Option.Animations, Mesh->GetSkeletalMeshAsset()->GetSkeleton()));
	return true;
}
#endif
