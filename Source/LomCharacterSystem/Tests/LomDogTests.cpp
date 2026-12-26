#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomDogAIController.h"
#include "AI/LomDogCharacter.h"
#include "AI/LomActivityAnimInstance.h"
#include "AI/LomAnimalNavigation.h"
#include "AI/LomAIVoiceComponent.h"
#include "AI/LomIdleProfile.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "StateTree.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "AbilitySystem/LomAbilitySet.h"
#include "Abilities/GameplayAbility.h"
#include "AI/LomDogPackSubsystem.h"
#include "AI/StateTree/LomStateTreeTask_DogPatrol.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Components/SplineComponent.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomPatrolSplineTest, "Lom.AI.Dog.PatrolSpline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomPatrolSplineTest::RunTest(const FString& Parameters)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Patrol test world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	auto* Home = World->SpawnActor<ALomAIHabitat>();
	auto* Class = LoadClass<AActor>(nullptr, TEXT("/Game/Jelly/AI/PatroolPointSpanwer/BP_J_Patrool_Spline.BP_J_Patrool_Spline_C"));
	if (!TestNotNull(TEXT("Hunter patrol class"), Class) || !Home) return false;
	FLomPatrolProgress A, B;
	FVector Goal;
	const FVector Feet(400., 70., 0.);
	TestFalse(TEXT("No route uses legacy patrol"), Home->NextPatrolPoint(Feet, A, Goal));
	Home->PatrolSpline = World->SpawnActor<AActor>(Class);
	if (!TestNotNull(TEXT("Placed route"), Home->PatrolSpline.Get())) return false;
	auto* Curve = Home->PatrolSpline->FindComponentByClass<USplineComponent>();
	if (!TestNotNull(TEXT("Hunter actor exposes spline"), Curve)) return false;
	// Only change the transient instance in this isolated test world.
	Curve->SetClosedLoop(false);
	Curve->SetSplinePoints({FVector::ZeroVector, FVector(1000.,0.,0.)}, ESplineCoordinateSpace::World);
	Home->PatrolStep = 350.f;
	TestTrue(TEXT("Join near current position"), Home->NextPatrolPoint(Feet,A,Goal) && Goal.Equals(FVector(400.,0.,0.), 2.));
	TestTrue(TEXT("Advance by step"), Home->NextPatrolPoint(Feet,A,Goal) && FMath::IsNearlyEqual(A.Distance,750.f,2.f));
	TestTrue(TEXT("Independent walkers"), Home->NextPatrolPoint(Feet,B,Goal) && FMath::IsNearlyEqual(B.Distance,400.f,2.f));
	TestTrue(TEXT("Visit open endpoint"), Home->NextPatrolPoint(Feet,A,Goal) && Goal.Equals(FVector(1000.,0.,0.), 2.));
	TestTrue(TEXT("Reverse at endpoint"), Home->NextPatrolPoint(Feet,A,Goal) && !A.bForward && FMath::IsNearlyEqual(A.Distance,650.f,2.f));
	Curve->AddSplinePoint(FVector(500.,600.,0.), ESplineCoordinateSpace::World);
	Curve->SetClosedLoop(true);
	A.Distance = Curve->GetSplineLength() - 100.f;
	TestTrue(TEXT("Wrap closed route"), Home->NextPatrolPoint(Feet,A,Goal) && FMath::IsNearlyEqual(A.Distance,250.f,2.f));
	Curve->ClearSplinePoints();
	TestFalse(TEXT("Empty route falls back"), Home->NextPatrolPoint(Feet,A,Goal));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDogPackTest, "Lom.AI.Dog.Pack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDogPackTest::RunTest(const FString& Parameters)
{
	auto Result = ULomDogPackSubsystem::Match({{0,0,90,false},{1,0,20,false},{0,1,10,false}});
	TestTrue(TEXT("Flexible dog yields"), Result.Num()==2 && Result.FindRef(0)==1 && Result.FindRef(1)==0);
	Result = ULomDogPackSubsystem::Match({{0,0,0,true},{1,0,100,false}});
	TestTrue(TEXT("Committed dog retains player"), Result.Num()==1 && Result.Contains(0));
	Result = ULomDogPackSubsystem::Match({{1,0,100,false},{2,0,10,false}});
	TestTrue(TEXT("Next dog takes over"), Result.Num()==1 && Result.Contains(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDogHoldTest, "Lom.AI.Dog.Hold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The latent command outlives RunTest. Keep the world until the last check and
// destroy the bite owner while its ASC can still unregister from that world.
struct FLomDogHoldFixture
{
	UWorld* World = nullptr;
	ALomAICharacter* Owner = nullptr;
	ALomAICharacter* Player = nullptr;

	~FLomDogHoldFixture()
	{
		if (!World) return;
		if (IsValid(Owner)) Owner->Destroy();
		if (IsValid(Player)) Player->Destroy();
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	}
};

// TimerManager promotes pending timers at the end of a frame and ticks only once per frame.
class FLomDogCheckRelease final : public IAutomationLatentCommand
{
public:
	FLomDogCheckRelease(FAutomationTestBase* InTest, TSharedRef<FLomDogHoldFixture> InFixture)
		: Test(InTest), Fixture(MoveTemp(InFixture))
	{
		HealthAfterContact = Fixture->Player->GetAbilitySystemComponent()->GetNumericAttribute(UHealthAttributeSet::GetHealthAttribute());
	}

	virtual bool Update() override
	{
		if (Frame == GFrameCounter) return false;
		Frame = GFrameCounter;
		UWorld* World = Fixture->World;
		auto* Player = Fixture->Player;
		if (!IsValid(Fixture->Owner) || !IsValid(Player))
		{
			Test->AddError(TEXT("Bite test actors were destroyed before the release check"));
			return true;
		}
		auto* Move = Player->GetCharacterMovement();
		auto* ASC = Fixture->Owner->GetAbilitySystemComponent();
		const auto Held = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.BiteHeld"));
		const auto Cooldown = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Cooldown.Bite"));
		if (!bCheckedLock)
		{
			World->GetTimerManager().Tick(4.99f);
			Test->TestTrue(TEXT("Still held just before five seconds"), Player->GetAbilitySystemComponent()->HasMatchingGameplayTag(Held) && Move->MovementMode == MOVE_None);
			Test->TestFalse(TEXT("No cooldown during hold"), ASC->HasMatchingGameplayTag(Cooldown));
			Test->TestTrue(TEXT("Periodic damage"), Player->GetAbilitySystemComponent()->GetNumericAttribute(UHealthAttributeSet::GetHealthAttribute()) < HealthAfterContact);
			bCheckedLock = true;
			return false;
		}
		World->GetTimerManager().Tick(0.02f);
		Test->TestFalse(TEXT("Ability ended on release"), ASC->HasMatchingGameplayTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Ability.Bite"))));
		Test->TestFalse(TEXT("No hold after five seconds"), Player->GetAbilitySystemComponent()->HasMatchingGameplayTag(Held));
		Test->TestTrue(TEXT("Previous movement restored"), Move->MovementMode == MOVE_Flying);
		Move->SetMovementMode(MOVE_Falling);
		ASC->CancelAllAbilities();
		Test->TestTrue(TEXT("Release idempotent"), Move->MovementMode == MOVE_Falling);
		Test->TestTrue(TEXT("Cooldown enforced"), ASC->HasMatchingGameplayTag(Cooldown));
		Fixture->Owner->RouteEndPlay(EEndPlayReason::Destroyed);
		Test->TestFalse(TEXT("ASC ended before world teardown"), ASC->HasBegunPlay());
		return true;
	}
private:
	FAutomationTestBase* Test;
	TSharedRef<FLomDogHoldFixture> Fixture;
	uint64 Frame = GFrameCounter;
	bool bCheckedLock = false;
	float HealthAfterContact = 0.f;
};

bool FLomDogHoldTest::RunTest(const FString& Parameters)
{
	auto Fixture = MakeShared<FLomDogHoldFixture>();
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	Fixture->World = World;
	if (!TestNotNull(TEXT("World"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	auto* Set = LoadObject<ULomAbilitySet>(nullptr, TEXT("/Game/Jelly/AI/Abilities/AbilitySet_J_Dog.AbilitySet_J_Dog"));
	if (!TestNotNull(TEXT("Dog AbilitySet"), Set)) return false;
	auto Spawn = [&](float X, bool bGiveBite)
	{
		const FTransform Pose(FVector(X, 0., 0.));
		auto* Actor = World->SpawnActorDeferred<ALomAICharacter>(ALomAICharacter::StaticClass(), Pose,
			nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Actor) return Actor;
		Actor->AutoPossessAI = EAutoPossessAI::Disabled;
		if (bGiveBite) Actor->AbilitySet = Set;
		Actor->FinishSpawning(Pose);
		if (!Actor->HasActorBegunPlay()) Actor->DispatchBeginPlay();
		auto* ASC = Actor->GetAbilitySystemComponent();
		ASC->SetNumericAttributeBase(UHealthAttributeSet::GetHealthMaxAttribute(), 100.f);
		ASC->SetNumericAttributeBase(UHealthAttributeSet::GetHealthAttribute(), 100.f);
		return Actor;
	};
	Fixture->Owner = Spawn(0.f, true);
	Fixture->Player = Spawn(90.f, false);
	if (!TestNotNull(TEXT("Bite owner"), Fixture->Owner) || !TestNotNull(TEXT("Victim"), Fixture->Player)) return false;
	auto* ASC = Fixture->Owner->GetAbilitySystemComponent();
	auto* VictimASC = Fixture->Player->GetAbilitySystemComponent();
	TestTrue(TEXT("ASC began play"), ASC->HasBegunPlay());
	auto* Move = Fixture->Player->GetCharacterMovement();
	Move->SetMovementMode(MOVE_Flying);
	FGameplayEventData Event;
	Event.EventTag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Events.Bite"));
	Event.Instigator = Fixture->Owner;
	Event.Target = Fixture->Player;
	const auto Held = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.BiteHeld"));
	const auto Cooldown = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Cooldown.Bite"));
	const auto Ask = [&] { return ASC->HandleGameplayEvent(Event.EventTag, &Event); };
	TestEqual(TEXT("Blueprint ability handles event"), Ask(), 1);
	TestTrue(TEXT("Movement locked"), Move->MovementMode == MOVE_None && VictimASC->HasMatchingGameplayTag(Held));
	TestEqual(TEXT("Contact damage"), VictimASC->GetNumericAttribute(UHealthAttributeSet::GetHealthAttribute()), 95.f);
	TestEqual(TEXT("Second grab denied"), Ask(), 0);
	const FGameplayTagContainer AbilityTags(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Ability.Bite")));
	ASC->CancelAbilities(&AbilityTags);
	TestTrue(TEXT("GAS cancellation releases immediately"), !VictimASC->HasMatchingGameplayTag(Held) && Move->MovementMode == MOVE_Flying);
	TestTrue(TEXT("Cancellation starts cooldown"), ASC->HasMatchingGameplayTag(Cooldown));
	TestEqual(TEXT("Cooldown prevents activation"), Ask(), 0);
	ASC->RemoveActiveEffectsWithGrantedTags(FGameplayTagContainer(Cooldown));
	const auto Knock = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Knock"));
	ASC->AddLooseGameplayTag(Knock);
	TestEqual(TEXT("Knock blocks activation"), Ask(), 0);
	ASC->RemoveLooseGameplayTag(Knock);
	if (!TestEqual(TEXT("Reactivation after cooldown"), Ask(), 1)) return false;
	ASC->AddLooseGameplayTag(Knock);
	TestTrue(TEXT("Knock cancels an active hold"), !VictimASC->HasMatchingGameplayTag(Held) && Move->MovementMode == MOVE_Flying);
	ASC->RemoveLooseGameplayTag(Knock);
	ASC->RemoveActiveEffectsWithGrantedTags(FGameplayTagContainer(Cooldown));
	if (!TestEqual(TEXT("Hold after stun"), Ask(), 1)) return false;
	const auto Dead = FGameplayTag::RequestGameplayTag(TEXT("Character.Dead"));
	ASC->AddLooseGameplayTag(Dead);
	TestTrue(TEXT("Attacker death releases player"), !VictimASC->HasMatchingGameplayTag(Held) && Move->MovementMode == MOVE_Flying);
	ASC->RemoveLooseGameplayTag(Dead);
	ASC->RemoveActiveEffectsWithGrantedTags(FGameplayTagContainer(Cooldown));
	if (!TestEqual(TEXT("Timed hold"), Ask(), 1)) return false;
	World->GetTimerManager().Tick(0.f);
	ADD_LATENT_AUTOMATION_COMMAND(FLomDogCheckRelease(this, Fixture));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDogAssetsTest, "Lom.AI.Dog.Configuration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDogAssetsTest::RunTest(const FString& Parameters)
{
	auto* Class = LoadClass<ALomDogCharacter>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Dog/BP_J_Dog.BP_J_Dog_C"));
	if (!TestNotNull(TEXT("Dog"), Class)) return false;
	auto* Dog = Class->GetDefaultObject<ALomDogCharacter>();
	TestFalse(TEXT("Two choices do not force a switch"), ALomDogAIController::RotateTarget(2, 2));
	TestTrue(TEXT("Three choices exclude the previous target"), ALomDogAIController::RotateTarget(3, 2));
	TestFalse(TEXT("A lone player stays eligible"), ALomDogAIController::RotateTarget(3, 1));
	TestEqual(TEXT("Unassigned dog retains its original pack"), ALomDogAIController::ResolvePack(*Dog), Dog->Pack);
	auto* Mesh = Dog->GetMesh();
	if (!TestNotNull(TEXT("Dog mesh"), Mesh->GetSkeletalMeshAsset())) return false;
	TestTrue(TEXT("AnimBP receives behavior"), Mesh->GetAnimClass() && Mesh->GetAnimClass()->IsChildOf(ULomActivityAnimInstance::StaticClass()));
	const auto* AI = Dog->AIControllerClass ? Cast<ALomDogAIController>(Dog->AIControllerClass->GetDefaultObject()) : nullptr;
	if (!TestNotNull(TEXT("Controller"), AI)) return false;
	TestTrue(TEXT("Shared Blueprint bite"), Dog->AbilitySet && Dog->AbilitySet->Abilities.ContainsByPredicate(
		[](const FGrantedAbilityItem& Item){ return Item.AbilityClass && Item.AbilityClass->GetName() == TEXT("GA_Bite_C"); }));
	const auto* Tree = LoadObject<UStateTree>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Dog/StateTree/ST_Dog.ST_Dog"));
	TestTrue(TEXT("Compiled StateTree"), Tree && Tree->IsReadyToRun());
	TestTrue(TEXT("Indoor exclusion filter"), AI->GetDefaultNavigationFilterClass() == ULomOutdoorAnimalFilter::StaticClass());
	const auto* Idle = Dog->Voice->FindCue(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Whine")));
	const auto* Alert = Dog->Voice->FindCue(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Warn")));
	TestTrue(TEXT("Warning raises noise, whine does not"), Idle && !Idle->bEmitGameplayNoise && Alert && Alert->bEmitGameplayNoise);
	const auto* Profile = LoadObject<ULomIdleProfile>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Dog/Data/DA_DogIdle.DA_DogIdle"));
	if (!TestNotNull(TEXT("Idle profile"), Profile)) return false;
	TestTrue(TEXT("Dog slots"), Profile->UserTags.HasTagExact(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Users.Dog"))));
	TestTrue(TEXT("Local and Smart Object choices"), !Profile->Options.IsEmpty() && Profile->SmartObjectWeight > 0.f && Profile->Preferences.Num() == 3);
	for (const auto& Option : Profile->Options)
		TestNotNull(TEXT("Compatible local animation"), FLomActivityClip::FindForSkeleton(Option.Animations, Mesh->GetSkeletalMeshAsset()->GetSkeleton()));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDogGuardTest, "Lom.AI.Dog.GuardAndSearch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDogGuardTest::RunTest(const FString& Parameters)
{
	double Deadline = 120.;
	TestFalse(TEXT("Player still inside after timeout"), FLomStateTreeTask_DogPatrol::PostQuiet(125., false, 120.f, Deadline));
	TestFalse(TEXT("Leaving the post cannot immediately end Guard"), FLomStateTreeTask_DogPatrol::PostQuiet(126., true, 120.f, Deadline));
	TestTrue(TEXT("Two quiet minutes"), FLomStateTreeTask_DogPatrol::PostQuiet(245., true, 120.f, Deadline));
	FLomDogBranchData Data;
	Data.Destination = FVector(1000., 0., 0.);
	TestFalse(TEXT("Failed approach is not arrival"), Data.Reached(Data.Destination, 100.));
	Data.MoveResult = EStateTreeRunStatus::Succeeded;
	TestFalse(TEXT("Partial path far from sound"), Data.Reached(FVector::ZeroVector, 100.));
	TestTrue(TEXT("Reached the sound"), Data.Reached(Data.Destination, 100.));
	const TArray<FLomDogBid> Bids = {{0,0,80.,false},{1,0,10.,true},{0,1,30.,false}};
	const auto Allocation = ULomDogPackSubsystem::Match(Bids);
	TestEqual(TEXT("Only winning bids can direct an unseen flank"), ULomDogPackSubsystem::SharedPlayer(Allocation, Bids), 1);
	TestEqual(TEXT("No assignment means no shared target"), ULomDogPackSubsystem::SharedPlayer({}, Bids), INDEX_NONE);
	return true;
}

#endif
