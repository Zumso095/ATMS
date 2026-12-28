#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomCowAIController.h"
#include "AI/LomCowCharacter.h"
#include "AI/StateTree/LomStateTreeTask_CowAgitated.h"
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
	FLomCowAgitatedData Cow;
	Cow.EnteredAt = 1.;
	TestEqual(TEXT("Full duration after entry"), Cow.Deadline(0., 7.f), 8.);
	TestFalse(TEXT("Repeat postpones settling"), Cow.CanSettle(8., 5., 7.f, false));
	TestFalse(TEXT("Delay starts again when a player leaves the zone"), Cow.CanSettle(11., 8., 7.f, false));
	TestFalse(TEXT("Touch prevents calming"), Cow.CanSettle(12., 5., 7.f, true));
	TestTrue(TEXT("Calm after separation"), Cow.CanSettle(12.2, 5., 7.f, false));
	Cow.EnteredAt = 16.;
	TestFalse(TEXT("New entry ignores old deadline"), Cow.CanSettle(17., 5., 7.f, false));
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
	TestTrue(TEXT("Cow has a concern zone"), AI->GetGuardRadius() > 0.f);
	const auto* Tree = LoadObject<UStateTree>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Cow/StateTree/ST_Cow.ST_Cow"));
	TestTrue(TEXT("Compiled StateTree"), Tree && Tree->IsReadyToRun());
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
