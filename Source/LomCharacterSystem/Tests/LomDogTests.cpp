#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomDogAIController.h"
#include "AI/LomDogCharacter.h"
#include "AI/LomActivityAnimInstance.h"
#include "AI/LomAnimalNavigation.h"
#include "AI/LomAIVoiceComponent.h"
#include "AI/LomIdleProfile.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "UObject/UnrealType.h"
#include "Engine/SkeletalMesh.h"
#include "StateTree.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "AbilitySystem/LomAbilitySet.h"
#include "Abilities/GameplayAbility.h"
#include "AI/LomDogPackSubsystem.h"
#include "AI/StateTree/LomStateTreeTask_DogPatrol.h"
#include "AI/StateTree/LomStateTreeTask_DogChase.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Components/SplineComponent.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDogSleepTest, "Lom.AI.Dog.ActivitySenses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDogSleepTest::RunTest(const FString& Parameters)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Dog sensing world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	auto* AI = World->SpawnActor<ALomDogAIController>();
	auto* Player = World->SpawnActor<APawn>();
	if (!AI || !Player) return false;
	auto* Dog = World->SpawnActorDeferred<ALomDogCharacter>(ALomDogCharacter::StaticClass(), FTransform::Identity,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("Dog for the activity callback"), Dog)) return false;
	Dog->AutoPossessAI = EAutoPossessAI::Disabled;
	Dog->FinishSpawning(FTransform::Identity);
	AI->Dog = Dog;
	ON_SCOPE_EXIT
	{
		AI->Dog = nullptr;
		AI->Destroy();
		Dog->Destroy();
	};
	const auto Sleep = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Idle.Sleep"));
	AI->Contacts.FindOrAdd(Player).bVisible = true;
	AI->RefreshSenses(Sleep);
	TestTrue(TEXT("Sleep gives better short range hearing"), AI->HearingGain() > 1.f && AI->SleepHearingRadius < 900.f);
	TestFalse(TEXT("Sleep removes old confirmation"), AI->Contacts.FindChecked(Player).bVisible);
	AI->RefreshSenses(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Idle.Sniff")));
	TestEqual(TEXT("Sniff restores normal gain"), AI->HearingGain(), 1.f);
	AI->Mode = ELomDogMode::Patrol;
	AI->RefreshSenses(Sleep);
	TestEqual(TEXT("Leaving calm overrides interrupted sleep"), AI->HearingGain(), 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDogContactTest, "Lom.AI.Dog.ContactAndRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDogContactTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Contact world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	auto* DogClass = LoadClass<ALomDogCharacter>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Dog/BP_J_Dog.BP_J_Dog_C"));
	if (!TestNotNull(TEXT("Dog Blueprint"), DogClass)) return false;
	auto* AI = World->SpawnActor<ALomDogAIController>();
	auto* Player = World->SpawnActor<ACharacter>(FVector(400., 0., 0.), FRotator::ZeroRotator);
	auto* Dog = World->SpawnActorDeferred<ALomDogCharacter>(DogClass, FTransform::Identity,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!AI || !Player || !Dog) return false;
	Dog->AutoPossessAI = EAutoPossessAI::Disabled;
	Dog->FinishSpawning(FTransform::Identity);
	AI->Dog = Dog;
	auto* Pack = World->GetSubsystem<ULomDogPackSubsystem>();
	ON_SCOPE_EXIT
	{
		if (Pack) Pack->Leave(AI);
		AI->Dog = nullptr;
		AI->Destroy();
		Dog->Destroy();
		Player->Destroy();
	};
	if (!TestNotNull(TEXT("Pack subsystem"), Pack)) return false;
	Pack->Join(AI);
	Player->Tags.Add(TEXT("Jelly.AI.Faction.Player"));
	AI->Mode = ELomDogMode::Pursue;
	AI->SeePlayer(Player, true);
	auto* M = AI->Contacts.Find(Player);
	if (!TestNotNull(TEXT("Sight contact"), M)) return false;
	const double Start = M->VisibleSince;
	Player->bIsCrouched = true;
	AI->UpdateContacts(Start + AI->Confirmation);
	TestFalse(TEXT("Crouch delays recognition at unchanged range"), M->bConfirmed);
	AI->UpdateContacts(Start + AI->CrouchedConfirmation);
	TestTrue(TEXT("Crouched target can be recognized"), M->bConfirmed);
	AI->SeePlayer(Player, false);
	TestFalse(TEXT("Loss clears confirmation"), M->bConfirmed);
	Player->bIsCrouched = false;
	AI->SeePlayer(Player, true);
	AI->UpdateContacts(M->VisibleSince + AI->Confirmation);
	TestTrue(TEXT("Standing confirmation"), M->bConfirmed);
	Player->bIsCrouched = true;
	AI->UpdateContacts(M->VisibleSince + AI->Confirmation + .1);
	TestTrue(TEXT("Crouching cannot clear established contact"), M->bConfirmed);
	AI->AssignTarget(Player, 0, true);
	const double Deadline = AI->DamageDeadline;
	AI->Target.Reset();
	TestTrue(TEXT("Rebid still expires after a missed attack"), AI->DamageWindowExpired(Player, Deadline));
	FLomDogBranchData Data;
	Data.AIController = AI;
	FLomStateTreeTask_DogPursue().Update(*AI, Data, Deadline);
	TestTrue(TEXT("Failed attacks exhaust the window before the next lunge"), !AI->Target.IsValid() && M->IgnoreUntil > Deadline);
	AI->AssignTarget(Player, 0, false);
	TestFalse(TEXT("Flank has no damage requirement"), AI->DamageWindowExpired(Player, Deadline + 50.));
	const FVector First = M->LastPoint;
	Player->SetActorLocation(FVector(640., 0., 0.));
	AI->UpdateContacts(Deadline + 47.);
	TestEqual(TEXT("StateTree cannot see an unfiltered position"), M->LastPoint, First);
	AI->SeePlayer(Player, true);
	const FVector Last = M->LastPoint;
	TestTrue(TEXT("A new sight sample updates the trail without reconfirmation"),
		M->bConfirmed && !Last.Equals(First) && M->Trail.Num() == 2);
	Player->SetActorLocation(FVector(2000., 0., 0.));
	AI->UpdateContacts(Deadline + 48.);
	TestEqual(TEXT("No hidden movement leaks before the loss callback"), M->LastPoint, Last);
	TestEqual(TEXT("Trail ends at last approved point"), M->Trail.Last(), Last);
	AI->SeePlayer(Player, false);
	Player->SetActorLocation(FVector(55., 0., 0.));
	AI->UpdateContacts(Deadline + 51.);
	TestEqual(TEXT("Concealed movement cannot update the attack point"), M->LastPoint, Last);
	TestFalse(TEXT("A hidden target cannot start a grab"), AI->IsInGrabRange());
	AI->SearchOrigin = Last;
	AI->LostTrail = {Last - FVector(400., 0., 0.), Last - FVector(200., 0., 0.), Last};
	Data.BuildSearchPoints(*AI, true);
	if (TestEqual(TEXT("Deduplicated trail"), Data.SearchPoints.Num(), 3))
	{
		TestEqual(TEXT("Search begins at last sighting"), Data.SearchPoints[0], Last);
		TestEqual(TEXT("Oldest sample comes last"), Data.SearchPoints.Last(), AI->LostTrail[0]);
	}
	Data.BuildSearchPoints(*AI, false);
	TestEqual(TEXT("Sound investigation does not inherit a trail"), Data.SearchPoints.Num(), 1);
	return true;
}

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
	Result = ULomDogPackSubsystem::Match({{0,0,291.9,false,20.},{0,1,277.43,false},
		{1,0,293.8,false},{1,1,270.26,false,20.}});
	TestTrue(TEXT("Close bids keep both incumbents"), Result.Num()==2 && Result.FindRef(0)==0 && Result.FindRef(1)==1);
	Result = ULomDogPackSubsystem::Match({{0,1,120,false},{0,0,100,false,20.}});
	TestTrue(TEXT("Exact margin still retains target"), Result.Num()==1 && Result.FindRef(0)==0);
	Result = ULomDogPackSubsystem::Match({{0,0,100,false,20.},{0,1,121,false},{1,1,72,false,20.},{1,0,50,false}});
	TestTrue(TEXT("Strong challenger can cause a swap"), Result.Num()==2 && Result.FindRef(0)==1 && Result.FindRef(1)==0);
	Result = ULomDogPackSubsystem::Match({{0,0,900,false,20.},{1,0,10,false},{0,1,1,false}});
	TestTrue(TEXT("Retention cannot prevent coverage of a free player"), Result.Num()==2 && Result.FindRef(0)==1);
	Result = ULomDogPackSubsystem::Match({{0,0,900,false,0.,true},{0,1,10,false},{1,1,300,false,20.},{1,0,20,false}});
	TestTrue(TEXT("Fourth choice can displace an uncommitted lead"), Result.Num()==2 && Result.FindRef(0)==1);
	Result = ULomDogPackSubsystem::Match({{0,0,900,false,0.,true},{0,1,10,false},{1,1,0,true}});
	TestTrue(TEXT("A locked victim is not a free alternative"), Result.Num()==2 && Result.FindRef(0)==0 && Result.FindRef(1)==1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDogRotationTest, "Lom.AI.Dog.TargetRotation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDogRotationTest::RunTest(const FString& Parameters)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Target selection world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	auto* AI = World->SpawnActor<ALomDogAIController>();
	auto* Near = World->SpawnActor<ACharacter>(FVector(200.,0.,0.), FRotator::ZeroRotator);
	auto* Far = World->SpawnActor<ACharacter>(FVector(3000.,0.,0.), FRotator::ZeroRotator);
	auto* Dog = World->SpawnActorDeferred<ALomDogCharacter>(ALomDogCharacter::StaticClass(), FTransform::Identity,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!AI || !Near || !Far || !Dog) return false;
	Dog->AutoPossessAI = EAutoPossessAI::Disabled;
	Dog->FinishSpawning(FTransform::Identity);
	AI->Dog = Dog;
	auto* Pack = World->GetSubsystem<ULomDogPackSubsystem>();
	ON_SCOPE_EXIT
	{
		if (Pack) Pack->Leave(AI);
		AI->Dog = nullptr;
		AI->Destroy();
		Dog->Destroy();
		Near->Destroy();
		Far->Destroy();
	};
	if (!TestNotNull(TEXT("Pack"), Pack)) return false;
	Pack->Join(AI);
	AI->Mode = ELomDogMode::Pursue;
	for (auto* Player : {Near, Far})
	{
		Player->Tags.Add(TEXT("Jelly.AI.Faction.Player"));
		AI->SeePlayer(Player, true);
	}
	AI->UpdateContacts(World->GetTimeSeconds() + AI->Confirmation + .1);
	auto Choose = [AI, Pack]()
	{
		bool bLead = false;
		int32 Rank = 0;
		APawn* Player = Pack->Select(*AI, bLead, Rank);
		if (Player && bLead && !AI->Committed()) AI->AssignTarget(Player, Rank, true);
		return bLead ? Player : nullptr;
	};
	for (int32 Attempt = 1; Attempt <= 3; ++Attempt)
	{
		AI->Target.Reset();
		AI->Mode = ELomDogMode::Intercept;
		AI->AssignTarget(Near, 0, false);
		if (!TestTrue(TEXT("Promotion counts once, covering does not"), Choose() == Near)) return false;
		AI->Mode = ELomDogMode::Pursue;
		for (int32 Tick = 0; Tick < 8; ++Tick)
			if (!TestTrue(TEXT("Refreshing an assignment is not a new choice"), Choose() == Near)) return false;
	}
	AI->Mode = ELomDogMode::Maul;
	TestTrue(TEXT("Third committed attack is protected"), Choose() == Near);
	AI->Mode = ELomDogMode::Pursue;
	AI->Target.Reset();
	TestTrue(TEXT("Fourth choice must rotate"), Choose() == Far);
	TestTrue(TEXT("High previous score cannot undo rotation on the next update"), Choose() == Far);
	AI->SeePlayer(Far, false);
	TestTrue(TEXT("Loss immediately frees the old player"), Choose() == Near);
	for (int32 Attempt = 0; Attempt < 4; ++Attempt)
	{
		AI->Target.Reset();
		TestTrue(TEXT("One confirmed candidate remains eligible"), Choose() == Near);
	}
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
	auto* DogClass = LoadClass<ALomDogCharacter>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Dog/BP_J_Dog.BP_J_Dog_C"));
	if (!TestNotNull(TEXT("Dog Blueprint"), DogClass)) return false;
	auto Spawn = [&](float X, UClass* ActorClass)
	{
		const FTransform Pose(FVector(X, 0., 0.));
		auto* Actor = World->SpawnActorDeferred<ALomAICharacter>(ActorClass, Pose,
			nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Actor) return Actor;
		Actor->AutoPossessAI = EAutoPossessAI::Disabled;
		Actor->FinishSpawning(Pose);
		if (!Actor->HasActorBegunPlay()) Actor->DispatchBeginPlay();
		return Actor;
	};
	Fixture->Owner = Spawn(0.f, DogClass);
	Fixture->Player = Spawn(90.f, ALomAICharacter::StaticClass());
	if (!TestNotNull(TEXT("Bite owner"), Fixture->Owner) || !TestNotNull(TEXT("Victim"), Fixture->Player)) return false;
	auto* ASC = Fixture->Owner->GetAbilitySystemComponent();
	auto* VictimASC = Fixture->Player->GetAbilitySystemComponent();
	// Only the dummy victim is initialized here. The dog must use its shipped AbilitySet.
	VictimASC->SetNumericAttributeBase(UHealthAttributeSet::GetHealthMaxAttribute(), 100.f);
	VictimASC->SetNumericAttributeBase(UHealthAttributeSet::GetHealthAttribute(), 100.f);
	const float MaxHealth = ASC->GetNumericAttribute(UHealthAttributeSet::GetHealthMaxAttribute());
	if (!TestTrue(TEXT("Spawned dog has a positive health pool"), MaxHealth > 0.f) ||
		!TestEqual(TEXT("Dog starts at full health"), ASC->GetNumericAttribute(UHealthAttributeSet::GetHealthAttribute()), MaxHealth))
		return false;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomDogLightImpactTest, "Lom.AI.Dog.LightImpact",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomDogLightImpactTest::RunTest(const FString& Parameters)
{
	auto* Instance = NewObject<UGameInstance>(GEngine);
	Instance->InitializeStandalone();
	auto* World = Instance->GetWorld();
	ON_SCOPE_EXIT
	{
		Instance->Shutdown();
		if (World)
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};
	if (!World) return false;
	World->InitializeActorsForPlay(FURL());
	auto* DogClass = LoadClass<ALomDogCharacter>(nullptr, TEXT("/Game/Jelly/AI/Enemies/Dog/BP_J_Dog.BP_J_Dog_C"));
	auto* ItemClass = LoadClass<AActor>(nullptr, TEXT("/Game/Jelly/Items/Base/B_Pickupable.B_Pickupable_C"));
	auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestTrue(TEXT("Impact fixtures"), DogClass && ItemClass && Cube)) return false;
	auto* Dog = World->SpawnActorDeferred<ALomDogCharacter>(DogClass, FTransform::Identity,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Dog) return false;
	AActor* Item = nullptr;
	ON_SCOPE_EXIT
	{
		if (IsValid(Item)) Item->Destroy();
		if (auto* Controller = Dog->GetController()) Controller->Destroy();
		Dog->RouteEndPlay(EEndPlayReason::Destroyed);
		Dog->Destroy();
	};
	Dog->AutoPossessAI = EAutoPossessAI::Disabled;
	Dog->FinishSpawning(FTransform::Identity);
	if (!Dog->HasActorBegunPlay()) Dog->DispatchBeginPlay();
	Dog->SpawnDefaultController();
	auto* AI = Cast<ALomDogAIController>(Dog->GetController());
	if (!TestNotNull(TEXT("Dog controller"), AI)) return false;
	if (!AI->HasActorBegunPlay()) AI->DispatchBeginPlay();
	auto* Mesh = Dog->GetMesh();
	auto* Capsule = Dog->GetCapsuleComponent();
	TestTrue(TEXT("Pawn capsule still blocks physics"), Capsule->GetCollisionObjectType() == ECC_Pawn &&
		Capsule->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics);
	TestTrue(TEXT("Mesh receives non-blocking physics contacts"), Mesh->GetCollisionObjectType() == ECC_WorldDynamic &&
		Mesh->GetCollisionEnabled() == ECollisionEnabled::QueryAndProbe);

	// Exercise the hit delegates on the shipped actors. The pickup is unbound in this
	// world, so its CanGrab flag represents the legacy grip without starting a TK session.
	Item = World->SpawnActor<AActor>(ItemClass, FVector(500., 0., 0.), FRotator::ZeroRotator);
	auto* Part = Item ? Cast<UStaticMeshComponent>(Item->GetRootComponent()) : nullptr;
	auto* CanGrab = FindFProperty<FBoolProperty>(ItemClass, TEXT("CanGrab"));
	if (!TestTrue(TEXT("Pickup mesh and grab flag"), Part && CanGrab)) return false;
	Part->SetStaticMesh(Cube);
	Part->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	Part->SetSimulatePhysics(true);
	if (!TestTrue(TEXT("Simulated pickup"), Part->IsSimulatingPhysics())) return false;
	auto Hit = [&](UPrimitiveComponent* Receiver)
	{
		Receiver->OnComponentHit.Broadcast(Receiver, Item, Part, FVector::ZeroVector, FHitResult());
	};
	const uint32 Before = AI->SearchRevision;
	CanGrab->SetPropertyValue_InContainer(Item, true);
	Part->SetPhysicsLinearVelocity(FVector(20., 0., 0.));
	Hit(Mesh);
	TestEqual(TEXT("Slow contact ignored"), AI->SearchRevision, Before);
	Part->SetPhysicsLinearVelocity(FVector(700., 0., 0.));
	CanGrab->SetPropertyValue_InContainer(Item, false);
	Hit(Mesh);
	TestEqual(TEXT("Held pickup ignored"), AI->SearchRevision, Before);
	CanGrab->SetPropertyValue_InContainer(Item, true);
	Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	Hit(Mesh);
	TestEqual(TEXT("Blocking pickup bypasses probe"), AI->SearchRevision, Before);
	Hit(Capsule);
	TestEqual(TEXT("Blocking pickup uses capsule"), AI->SearchRevision, Before + 1u);
	Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	Hit(Mesh);
	Hit(Mesh);
	TestEqual(TEXT("Two bone notifications, one light impact"), AI->SearchRevision, Before + 2u);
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
