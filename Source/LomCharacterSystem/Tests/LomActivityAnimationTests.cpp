#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomIdleProfile.h"
#include "AI/LomActivityAnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimMontage.h"
#include "MotionWarpingComponent.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Misc/ScopeExit.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Character.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomActivityTurnTest, "Lom.AI.Animation.Turning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomActivityTurnTest::RunTest(const FString& Parameters)
{
	auto* Anim = NewObject<ULomActivityAnimInstance>(NewObject<USkeletalMeshComponent>());
	constexpr float Dt = 1.f / 60.f;
	Anim->UpdateLocomotion(0.f, 179.f, 150.f, Dt);
	TestEqual(TEXT("No pivot on first frame"), Anim->WalkAlpha, 0.f);
	Anim->UpdateLocomotion(0.f, -179.f, 150.f, Dt);
	TestTrue(TEXT("Wrap turns right smoothly"), Anim->TurnRightAlpha > 0.f && Anim->TurnRightAlpha < 0.5f &&
		Anim->TurnLeftAlpha == 0.f && Anim->WalkAlpha > 0.f && Anim->RunAlpha == 0.f);
	for (int32 I = 1; I <= 24; ++I)
	{
		Anim->UpdateLocomotion(0.f, -179.f - 2.5f * I, 150.f, Dt);
	}
	TestTrue(TEXT("Reverse at cow turn rate"), Anim->TurnRightAlpha == 0.f && Anim->TurnLeftAlpha > .95f);
	TestTrue(TEXT("Partial step when stationary"), Anim->WalkAlpha > .5f && Anim->WalkAlpha <= Anim->TurnStepWeight);
	for (int32 I = 0; I < 40; ++I)
	{
		Anim->UpdateLocomotion(0.f, -239.f + (I % 2) * .05f, 150.f, Dt);
	}
	TestTrue(TEXT("Jitter settles to idle"), Anim->TurnLeftAlpha < .001f && Anim->WalkAlpha < .001f);
	for (int32 I = 1; I <= 24; ++I)
	{
		Anim->UpdateLocomotion(Anim->RunSpeed, -239.f + I * 6.f, 360.f, Dt);
	}
	TestTrue(TEXT("Running turn keeps full stride"), Anim->TurnRightAlpha > .95f && Anim->RunAlpha == 1.f);
	Anim->UpdateLocomotion(0.f, 45.f, 360.f, Dt);
	TestTrue(TEXT("Snap resets directional weights"), Anim->TurnRightAlpha == 0.f && Anim->TurnLeftAlpha == 0.f);
	Anim->UpdateLocomotion(0.f, 85.f, 360.f, .5f);
	TestTrue(TEXT("No stale turn after gap"), Anim->TurnRightAlpha == 0.f && Anim->WalkAlpha == 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomActivityBitePoseTest, "Lom.AI.Animation.BitePose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomActivityBitePoseTest::RunTest(const FString& Parameters)
{
	auto* Anim = NewObject<ULomActivityAnimInstance>(NewObject<USkeletalMeshComponent>());
	const auto Pounce = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Attacking.Pounce"));
	const auto Maul = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Attacking.Maul"));
	const auto Escape = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Escape"));
	Anim->UpdateBehavior(Pounce, 1.f);
	TestTrue(TEXT("Lunge only"), Anim->BiteAlpha == 1.f && Anim->MaulAlpha == 0.f);
	Anim->UpdateBehavior(Maul, Anim->BehaviorBlendTime * 0.5f);
	TestTrue(TEXT("Crossfade without exposing locomotion"), Anim->BiteAlpha == 1.f &&
		Anim->MaulAlpha > 0.f && Anim->MaulAlpha < 1.f);
	Anim->UpdateBehavior(Maul, 1.f);
	Anim->UpdateBehavior(Escape, Anim->BehaviorBlendTime * 0.5f);
	TestTrue(TEXT("Release without another lunge"), Anim->MaulAlpha == 1.f && Anim->BiteAlpha < 1.f && Anim->BiteAlpha > 0.f);
	Anim->UpdateBehavior(Escape, 1.f);
	TestTrue(TEXT("Ready for next attack"), Anim->BiteAlpha == 0.f && Anim->MaulAlpha == 0.f);
	Anim->UpdateBehavior(Maul, 1.f / 60.f);
	TestTrue(TEXT("Late join during hold"), Anim->BiteAlpha > 0.f && Anim->MaulAlpha == 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomActivityAnimationTest, "Lom.AI.Idle.Animation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomActivityAnimationTest::RunTest(const FString& Parameters)
{
	auto* Profile = LoadObject<ULomIdleProfile>(nullptr,
		TEXT("/Game/Jelly/AI/Enemies/Chicken/Data/DA_ChickenIdle.DA_ChickenIdle"));
	auto* CharacterClass = LoadClass<ACharacter>(nullptr,
		TEXT("/Game/Jelly/AI/Enemies/Chicken/BP_J_Chicken.BP_J_Chicken_C"));
	if (!TestNotNull(TEXT("Profile"), Profile) || !TestNotNull(TEXT("Chicken class"), CharacterClass)) return false;
	auto* Mesh = CharacterClass->GetDefaultObject<ACharacter>()->GetMesh();
	auto* Asset = Mesh->GetSkeletalMeshAsset();
	if (!TestNotNull(TEXT("Mesh"), Asset)) return false;
	TestTrue(TEXT("Activity animation instance"), Mesh->GetAnimClass() && Mesh->GetAnimClass()->IsChildOf(ULomActivityAnimInstance::StaticClass()));
	const auto* Peck = Profile->Options.FindByPredicate([](const FLomIdleOption& Entry)
	{
		return Entry.Activity == FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Idle.Peck"));
	});
	if (!TestNotNull(TEXT("Peck"), Peck)) return false;
	const auto* Clip = FLomActivityClip::FindForSkeleton(Peck->Animations, Asset->GetSkeleton());
	if (!TestNotNull(TEXT("Matching clip"), Clip)) return false;
	TestNull(TEXT("Ignore other skeletons"), FLomActivityClip::FindForSkeleton(Peck->Animations, NewObject<USkeleton>()));
	FLomActivityClip Sample = *Clip;
	Sample.PlayRate = 2.f;
	Sample.bLoop = true;
	const float Length = Clip->Sequence->GetPlayLength();
	TestTrue(TEXT("Loop at double speed"), FMath::IsNearlyEqual(Sample.Position(0.75 * Length), 0.5f * Length));
	TestEqual(TEXT("Clock skew"), Sample.Position(-1.), 0.f);
	Sample.bLoop = false;
	TestEqual(TEXT("Hold final frame"), Sample.Position(Length), Length);

	// Isolated actor, no edits to the world or to the Blueprint defaults.
	auto* Actor = NewObject<AActor>(GetTransientPackage());
	auto* Body = NewObject<USkeletalMeshComponent>(Actor);
	Actor->AddInstanceComponent(Body);
	Body->SetSkeletalMeshAsset(Asset);
	auto* Activity = NewObject<ULomIdleActivityComponent>(Actor);
	const uint32 Old = Activity->BeginActivity(*Peck, 0.);
	const uint32 Next = Activity->BeginActivity(*Peck, 1.);
	Activity->StopActivity(Old);
	TestTrue(TEXT("Repeat restarts and survives late exit"), Old != Next && Activity->GetPlayback().Generation == Next &&
		Activity->GetPlayback().Clip.Sequence == Clip->Sequence);
	Activity->StopActivity(Next);
	TestNull(TEXT("Cancellation clears clip"), Activity->GetPlayback().Clip.Sequence.Get());
	const uint32 Expired = Activity->ShowActivity(Peck->Activity, {}, ELomActivityEnd::ExternalEvent);
	TestTrue(TEXT("Timeout fails"), Activity->Poll(Expired, 0.f) == ELomActivityResult::Failed);
	Activity->StopActivity(Expired);
	const uint32 Signal = Activity->ShowActivity(Peck->Activity, {}, ELomActivityEnd::ExternalEvent);
	TestFalse(TEXT("Ignore stale signal"), Activity->CompleteActivity(Old));
	TestTrue(TEXT("Signal accepted"), Activity->CompleteActivity(Signal));
	TestFalse(TEXT("Ignore duplicate"), Activity->CompleteActivity(Signal));
	TestTrue(TEXT("Signal completed"), Activity->Poll(Signal, 10.f) == ELomActivityResult::Succeeded);
	Activity->StopActivity(Signal);
	const uint32 Missing = Activity->ShowActivity(Peck->Activity, {}, ELomActivityEnd::MontageCompleted);
	TestTrue(TEXT("Missing montage cannot hang"), Activity->Poll(Missing, 10.f) == ELomActivityResult::Failed);
	Activity->StopActivity(Missing);

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Animation test world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	auto* User = World->SpawnActor<ACharacter>();
	auto* TestMesh = User->GetMesh();
	TestMesh->SetSkeletalMeshAsset(Asset);
	TestMesh->SetAnimInstanceClass(Mesh->GetAnimClass());
	TestMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	auto* Anim = TestMesh->GetAnimInstance();
	if (!TestNotNull(TEXT("Chicken animation graph"), Anim)) return false;
	auto* Player = NewObject<ULomIdleActivityComponent>(User);
	Player->RegisterComponent();
	const uint32 Play = Player->ShowActivity(Peck->Activity, Peck->Animations, ELomActivityEnd::MontageCompleted);
	UAnimMontage* Started = Anim->GetCurrentActiveMontage();
	TestNotNull(TEXT("Active dynamic montage"), Started);
	float Progress = 0.f;
	for (int32 Step = 0; Step < 40 && Player->Poll(Play, 1.f) == ELomActivityResult::Running; ++Step)
	{
		// A synchronous test runs inside one editor frame. Explicitly advance and dispatch the mesh.
		TestMesh->TickAnimation(0.05f, false);
		TestMesh->RefreshBoneTransforms();
		Progress = FMath::Max(Progress, Anim->Montage_GetPosition(Started));
	}
	TestTrue(TEXT("Animation advanced"), Progress > 0.f);
	TestTrue(FString::Printf(TEXT("Montage callback completed action (position %.2f, result %d)"), Progress,
		int32(Player->Poll(Play, 1.f))), Player->Poll(Play, 1.f) == ELomActivityResult::Succeeded);
	Player->StopActivity(Play);
	const uint32 Cancel = Player->ShowActivity(Peck->Activity, Peck->Animations);
	Player->StopActivity(Cancel);
	TestNull(TEXT("Interrupted montage no longer active"), Anim->GetCurrentActiveMontage());

	// Exercise the direct montage and warp target path with a transient test clip only.
	auto* RootClip = DuplicateObject<UAnimSequence>(Clip->Sequence.Get(), GetTransientPackage());
	RootClip->bEnableRootMotion = true;
	FLomActivityClip Direct;
	Direct.Montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(RootClip, TEXT("DefaultSlot"));
	const FName TargetName(TEXT("InteractionSlot"));
	Player->InteractionTarget = FTransform(FRotator(0., 45., 0.), FVector(30., 20., 0.));
	const uint32 MissingWarp = Player->ShowActivity(Peck->Activity, MakeArrayView(&Direct, 1), ELomActivityEnd::Duration, TargetName);
	TestTrue(TEXT("Missing warp configuration fails the action"), Player->Poll(MissingWarp, 1.f) == ELomActivityResult::Failed);
	TestNull(TEXT("No implicit component creation"), User->FindComponentByClass<UMotionWarpingComponent>());
	TestNull(TEXT("No unwarped montage"), Anim->GetCurrentActiveMontage());
	Player->StopActivity(MissingWarp);

	// Supply the same component that a root-motion user would configure in its Blueprint.
	auto* ConfiguredWarping = NewObject<UMotionWarpingComponent>(User);
	ConfiguredWarping->RegisterComponent();
	const uint32 WarpToken = Player->ShowActivity(Peck->Activity, MakeArrayView(&Direct, 1), ELomActivityEnd::Duration, TargetName);
	TestTrue(TEXT("Direct montage selected"), Anim->GetCurrentActiveMontage() == Direct.Montage);
	auto* Warping = User->FindComponentByClass<UMotionWarpingComponent>();
	TestTrue(TEXT("Uses configured component"), Warping == ConfiguredWarping);
	if (TestNotNull(TEXT("Warp component"), Warping))
	{
		const auto* Target = Warping->FindWarpTarget(TargetName);
		if (TestNotNull(TEXT("Warp target registered"), Target))
		{
			TestTrue(TEXT("Slot transform"), Target->GetTargetTrasform().Equals(Player->InteractionTarget.GetValue()));
		}
	}
	Player->StopActivity(WarpToken);
	if (Warping) TestNull(TEXT("Warp target removed on abort"), Warping->FindWarpTarget(TargetName));
	return true;
}
#endif
