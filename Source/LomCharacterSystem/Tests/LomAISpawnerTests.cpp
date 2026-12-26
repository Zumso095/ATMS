#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/LomAIHabitat.h"
#include "AI/LomAISpawner.h"
#include "AI/LomDogCharacter.h"
#include "AI/LomDogAIController.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Misc/ScopeExit.h"
#include "TimerManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAISpawnerTest, "Lom.AI.Spawner.PopulationAndPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAISpawnerTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Isolated world"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	ALomAISpawner* Spawner = World->SpawnActor<ALomAISpawner>();
	ALomAIHabitat* Zone = World->SpawnActor<ALomAIHabitat>();
	if (!TestNotNull(TEXT("Spawner"), Spawner) || !TestNotNull(TEXT("Zone"), Zone))
	{
		return false;
	}
	Spawner->bSpawnOnBeginPlay = false;
	Spawner->DispatchBeginPlay();
	Spawner->SetActorLocationAndRotation(FVector(200., 300., 50.), FRotator(0., 90., 0.));
	Spawner->NPCClass = ACharacter::StaticClass();
	Spawner->RandomSeed = 42;
	Spawner->MinCount = 3;
	Spawner->MaxCount = 3;
	Spawner->ActivateSpawner();
	Spawner->SpawnPopulation();
	TestEqual(TEXT("Repeated fill does not reserve twice"), Spawner->Pending.Num(), 3);
	TestNull(TEXT("A single spawn cannot steal a queued slot"), Spawner->SpawnSingle());
	Spawner->DeactivateSpawner();
	TestTrue(TEXT("Cancel pending population"), Spawner->Pending.IsEmpty());
	TestFalse(TEXT("Cancel spawn timer"), World->GetTimerManager().IsTimerActive(Spawner->SpawnTimer));

	FVector P;
	Spawner->SpawnMode = ELomAISpawnMode::Exact;
	TestTrue(TEXT("Exact origin"), Spawner->GetCandidate(0, 0, P) && P.Equals(Spawner->GetActorLocation()));
	TestFalse(TEXT("No duplicate exact candidate"), Spawner->GetCandidate(1, 0, P));
	Spawner->SpawnMode = ELomAISpawnMode::Points;
	TestFalse(TEXT("Missing points rejected"), Spawner->GetCandidate(0, 0, P));
	Spawner->SpawnPoints = {FVector(100., 0., 0.), FVector(-100., 0., 0.)};
	TestTrue(TEXT("Local point respects yaw"), Spawner->GetCandidate(0, 0, P) && P.Equals(FVector(200., 400., 50.), 0.01));
	TestFalse(TEXT("Each point sampled at most once"), Spawner->GetCandidate(2, 0, P));
	Spawner->SpawnMode = ELomAISpawnMode::Radius;
	for (int32 Index = 0; Index < 32; ++Index)
	{
		TestTrue(TEXT("Radius bound"), Spawner->GetCandidate(Index, 0, P) &&
			FVector::Dist(P, Spawner->GetActorLocation()) <= Spawner->SpawnRadius);
	}
	Spawner->SpawnMode = ELomAISpawnMode::Habitat;
	TestFalse(TEXT("No silent fallback for missing habitat"), Spawner->GetCandidate(0, 0, P));
	Zone->SetActorLocationAndRotation(FVector(1000., -750., 150.), FRotator(0., 34., 0.));
	Spawner->Habitat = Zone;
	for (int32 Index = 0; Index < 32; ++Index)
	{
		TestTrue(TEXT("Inside rotated volume"), Spawner->GetCandidate(Index, 0, P) && Zone->Contains(P));
	}

	ACharacter* First = World->SpawnActor<ACharacter>();
	ACharacter* Second = World->SpawnActor<ACharacter>(FVector(500., 0., 0.), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("First pawn"), First) || !TestNotNull(TEXT("Second pawn"), Second))
	{
		return false;
	}
	First->DispatchBeginPlay();
	Second->DispatchBeginPlay();
	Spawner->Track(First);
	Spawner->Track(Second);
	TestFalse(TEXT("Reject crowded placement"), Spawner->IsSpaced(First->GetActorLocation()));
	Spawner->bRespawnEnabled = true;
	Spawner->MaxRespawns = 1;
	Spawner->ActivateSpawner();
	TestEqual(TEXT("Fill only vacant slot"), Spawner->Pending.Num(), 1);
	First->Destroy();
	TestEqual(TEXT("First destruction delivered"), Spawner->Population.Num(), 1);
	TestEqual(TEXT("First loss schedules its replacement"), Spawner->Pending.Num(), 2);
	Second->Destroy();
	TestTrue(TEXT("Second destruction delivered"), Spawner->Population.IsEmpty());
	TestEqual(TEXT("Destroyed pawns removed"), Spawner->GetAliveCount(), 0);
	TestEqual(TEXT("Two losses reserve only one replacement"), Spawner->Pending.Num(), 2);
	Spawner->DespawnAll();
	TestTrue(TEXT("Despawn cancels replacements"), !Spawner->bActive && Spawner->Pending.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAISpawnerPlacementTest, "Lom.AI.Spawner.AnimalPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAISpawnerPlacementTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Placement test world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	auto* Floor = World->SpawnActor<AActor>();
	auto* Box = NewObject<UBoxComponent>(Floor);
	Floor->SetRootComponent(Box);
	Box->InitBoxExtent(FVector(1000., 1000., 50.));
	Box->SetCollisionProfileName(TEXT("BlockAll"));
	Box->SetWorldLocation(FVector(0., 0., -50.));
	Box->RegisterComponent();
	auto* Spawner = World->SpawnActor<ALomAISpawner>();
	if (!TestNotNull(TEXT("Animal spawner"), Spawner)) return false;
	Spawner->bSpawnOnBeginPlay = false;
	const FVector Ground(0., 0., -0.5);
	auto* Zone = World->SpawnActor<ALomAIHabitat>();
	if (!TestNotNull(TEXT("Dog territory"), Zone)) return false;
	Zone->SetActorLocationAndRotation(FVector(100.,200.,0.), FRotator(0.,90.,0.));
	Zone->PatrolRoute.Add(FVector(150.,0.,0.));
	TestTrue(TEXT("Rotated patrol point"), Zone->ToWorldPoint(Zone->PatrolRoute[0]).Equals(FVector(100.,350.,0.), .01));
	TestEqual(TEXT("Zero radius preserves default"), Zone->ResolvePatrolRadius(3200.f), 3200.f);
	Zone->PatrolRadius = 1700.f;
	TestEqual(TEXT("Patrol override"), Zone->ResolvePatrolRadius(3200.f), 1700.f);
	for (const TCHAR* Path : {
		TEXT("/Game/Jelly/AI/Enemies/Dog/BP_J_Dog.BP_J_Dog_C"),
		TEXT("/Game/Jelly/AI/Enemies/Pig/BP_J_Pig.BP_J_Pig_C"),
		TEXT("/Game/Jelly/AI/Enemies/Chicken/BP_J_Chicken.BP_J_Chicken_C")})
	{
		auto* Class = LoadClass<ACharacter>(nullptr, Path);
		if (!TestNotNull(Path, Class)) return false;
		Spawner->NPCClass = Class;
		const bool bDog = Class->IsChildOf(ALomDogCharacter::StaticClass());
		Spawner->Habitat = bDog ? Zone : nullptr;
		Spawner->GroupId = bDog ? FName(TEXT("Yard")) : NAME_None;
		const auto* Defaults = Class->GetDefaultObject<ACharacter>();
		const float Height = ALomAISpawner::GetSpawnHalfHeight(*Defaults);
		const FTransform Pose(Ground + FVector::UpVector * (Height + 2.f));
		auto* Animal = Cast<ACharacter>(Spawner->BeginSpawnAt(Pose));
		if (!TestNotNull(*FString::Printf(TEXT("Free floor: %s"), Path), Animal)) continue;
		// Exercise construction and collision without starting a brain or gameplay listeners.
		Animal->AutoPossessAI = EAutoPossessAI::Disabled;
		if (bDog)
		{
			const auto* Data = FLomAIHabitatData::Find(Animal);
			TestTrue(TEXT("Territory before construction"), Data && Data->Zone.Get() == Zone);
			TestEqual(TEXT("Pack before possession"), ALomDogAIController::ResolvePack(*CastChecked<ALomDogCharacter>(Animal)), Spawner->GroupId);
		}
		Animal->FinishSpawning(Pose);
		if (!TestTrue(TEXT("Survives construction"), IsValid(Animal))) continue;
		if (bDog)
		{
			ULomAIHabitatLibrary::ConfigureHabitat(Animal, nullptr, 1100.f, 105.f, false);
			const auto* Home = FLomAIHabitatData::Find(Animal);
			TestTrue(TEXT("Reconfiguration keeps assigned habitat and sets species speed"),
				Home && Home->Zone.Get() == Zone && Home->WalkSpeed == 105.f);
			TestEqual(TEXT("Group survives home initialization"), ALomDogAIController::ResolvePack(*CastChecked<ALomDogCharacter>(Animal)), Spawner->GroupId);
		}
		const double Feet = Animal->GetActorLocation().Z - Animal->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		TestTrue(TEXT("Feet just above the floor"), Feet > 0. && Feet <= 2.);
		TestTrue(TEXT("Capsule blocks floor"), World->OverlapBlockingTestByProfile(
			Ground, FQuat::Identity, TEXT("Pawn"), Animal->GetCapsuleComponent()->GetCollisionShape(),
			FCollisionQueryParams(SCENE_QUERY_STAT(AnimalFloor), false, Animal)));
		Animal->Destroy();
		if (bDog)
		{
			Spawner->Habitat = nullptr;
			auto* Replacement = Cast<ALomDogCharacter>(Spawner->BeginSpawnAt(Pose));
			if (!TestNotNull(TEXT("Replacement without zone"), Replacement)) return false;
			Replacement->AutoPossessAI = EAutoPossessAI::Disabled;
			Replacement->FinishSpawning(Pose);
			TestEqual(TEXT("Replacement retains group without habitat"), ALomDogAIController::ResolvePack(*Replacement), Spawner->GroupId);
			Replacement->Destroy();
		}
	}
	return true;
}
#endif
