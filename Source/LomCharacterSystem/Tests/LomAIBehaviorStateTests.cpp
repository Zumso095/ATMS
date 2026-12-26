#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomAICharacter.h"
#include "AI/LomActivityAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAIBehaviorTest, "Lom.AI.Behavior.Animation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAIBehaviorTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Behavior test world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	auto* User = World->SpawnActorDeferred<ALomAICharacter>(ALomAICharacter::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("Test pawn"), User)) return false;
	ON_SCOPE_EXIT { if (IsValid(User)) User->Destroy(); };
	User->AutoPossessAI = EAutoPossessAI::Disabled;
	User->FinishSpawning(FTransform::Identity);
	TestTrue(TEXT("Character replicates"), User->GetIsReplicated());
	const auto* Property = User->GetClass()->FindPropertyByName(TEXT("BehaviorState"));
	TestTrue(TEXT("Behavior is replicated to clients"), Property && Property->HasAnyPropertyFlags(CPF_Net));
	auto* Anim = NewObject<ULomActivityAnimInstance>(User->GetMesh());
	Anim->NativeInitializeAnimation();
	const auto Idle = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Idle"));
	const auto Guard = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Guard"));
	const auto Escape = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Escape"));
	TestEqual(TEXT("Reject unrelated tags"), User->EnterBehavior(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Idle"))), 0u);
	User->EnterBehavior(Idle);
	Anim->NativeUpdateAnimation(1.f);
	TestTrue(TEXT("Idle reaches animation"), Anim->BehaviorState == Idle);
	const uint32 Watch = User->EnterBehavior(Guard);
	Anim->NativeUpdateAnimation(Anim->BehaviorBlendTime * 0.5f);
	TestTrue(TEXT("Guard blends in"), FMath::IsNearlyEqual(Anim->GuardAlpha, 0.5f));
	const uint32 Flee = User->EnterBehavior(Escape);
	User->ExitBehavior(Watch);
	Anim->NativeUpdateAnimation(1.f);
	TestTrue(TEXT("Late exit preserves escape"), Anim->BehaviorState == Escape && Anim->GuardAlpha == 0.f && Anim->EscapeAlpha == 1.f);
	User->ExitBehavior(Flee);
	Anim->NativeUpdateAnimation(1.f);
	TestTrue(TEXT("Stopping behavior restores locomotion"), !Anim->BehaviorState.IsValid() && Anim->EscapeAlpha == 0.f);
	return true;
}
#endif
