#include "AI/LomAISpawner.h"

#include "AI/LomAIHabitat.h"
#include "AI/LomAICharacter.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "NavigationSystem.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogLomAISpawner, Log, All);

ALomAISpawner::ALomAISpawner()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("SpawnOrigin")));
#if WITH_EDITORONLY_DATA
	if (UArrowComponent* Facing = CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("SpawnDirection")))
	{
		Facing->SetupAttachment(RootComponent);
		Facing->SetHiddenInGame(true);
		Facing->ArrowColor = FColor(255, 180, 50);
	}
	RadiusPreview = CreateEditorOnlyDefaultSubobject<USphereComponent>(TEXT("SpawnRadiusPreview"));
	if (RadiusPreview)
	{
		RadiusPreview->SetupAttachment(RootComponent);
		RadiusPreview->SetAbsolute(false, false, true);
		RadiusPreview->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		RadiusPreview->SetGenerateOverlapEvents(false);
		RadiusPreview->SetCanEverAffectNavigation(false);
		RadiusPreview->SetHiddenInGame(true);
		RadiusPreview->ShapeColor = FColor(255, 180, 50);
	}
#endif
}

void ALomAISpawner::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
#if WITH_EDITORONLY_DATA
	if (RadiusPreview)
	{
		RadiusPreview->SetSphereRadius(FMath::Max(0.f, SpawnRadius), false);
		RadiusPreview->SetVisibility(bDrawSpawnArea && SpawnMode == ELomAISpawnMode::Radius);
	}
#endif
}

bool ALomAISpawner::CanRun() const
{
	// A non-replicated level actor can have local authority on a client.
	return !bEndingPlay && !bClearing && HasAuthority() && GetWorld() && GetNetMode() != NM_Client;
}

void ALomAISpawner::BeginPlay()
{
	Super::BeginPlay();
	if (bSpawnOnBeginPlay && CanRun())
	{
		ActivateSpawner();
	}
}

void ALomAISpawner::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	bEndingPlay = true;
	DeactivateSpawner();
	for (APawn* Pawn : Population)
	{
		if (IsValid(Pawn))
		{
			Pawn->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleDestroyed);
			if (EndPlayReason == EEndPlayReason::Destroyed || EndPlayReason == EEndPlayReason::RemovedFromWorld)
			{
				Pawn->Destroy();
			}
		}
	}
	Population.Reset();
	Super::EndPlay(EndPlayReason);
}

int32 ALomAISpawner::Capacity() const
{
	return FMath::Clamp(MaxCount, 0, 512);
}

bool ALomAISpawner::Prepare()
{
	if (!CanRun() || bSpawning)
	{
		return false;
	}
	if (!NPCClass || NPCClass->HasAnyClassFlags(CLASS_Abstract) ||
		(SpawnMode == ELomAISpawnMode::Habitat && !IsValid(Habitat)) ||
		(SpawnMode == ELomAISpawnMode::Points && SpawnPoints.IsEmpty()))
	{
		UE_LOG(LogLomAISpawner, Warning, TEXT("%s: check NPCClass, Habitat or SpawnPoints for the selected mode"), *GetName());
		return false;
	}
	if (TargetCount < 0)
	{
		Random.Initialize(RandomSeed != 0 ? RandomSeed : FMath::Rand());
		TargetCount = Random.RandRange(FMath::Clamp(MinCount, 0, Capacity()), Capacity());
	}
	bActive = true;
	return true;
}

void ALomAISpawner::ActivateSpawner()
{
	if (!bActive)
	{
		SpawnPopulation();
	}
}

void ALomAISpawner::DeactivateSpawner()
{
	bActive = false;
	Pending.Reset();
	NextSpawnTime = 0.;
	if (GetWorld())
	{
		GetWorldTimerManager().ClearTimer(SpawnTimer);
	}
}

void ALomAISpawner::SpawnPopulation()
{
	if (!Prepare())
	{
		return;
	}
	const int32 Missing = TargetCount - GetAliveCount() - Pending.Num();
	for (int32 Index = 0; Index < Missing; ++Index)
	{
		Pending.Add(FPendingSpawn{GetWorld()->GetTimeSeconds(), false});
	}
	Schedule();
}

APawn* ALomAISpawner::SpawnSingle()
{
	if (!Prepare() || GetAliveCount() + Pending.Num() >= Capacity())
	{
		return nullptr;
	}
	return TrySpawn(false);
}

void ALomAISpawner::DespawnAll()
{
	if (!CanRun())
	{
		return;
	}
	TGuardValue<bool> Guard(bClearing, true);
	DeactivateSpawner();
	// Destruction callbacks remove their pawn from Population.
	const auto Existing = Population;
	for (APawn* Pawn : Existing)
	{
		if (IsValid(Pawn))
		{
			Pawn->Destroy();
		}
	}
	TargetCount = -1;
}

int32 ALomAISpawner::GetAliveCount() const
{
	int32 Count = 0;
	for (const APawn* Pawn : Population)
	{
		Count += IsValid(Pawn) && !Pawn->IsActorBeingDestroyed();
	}
	return Count;
}

void ALomAISpawner::Schedule()
{
	if (!bActive || Pending.IsEmpty() || !CanRun())
	{
		return;
	}
	Pending.Sort([](const FPendingSpawn& A, const FPendingSpawn& B) { return A.Due > B.Due; });
	const double At = FMath::Max(NextSpawnTime, Pending.Last().Due);
	const float Delay = FMath::Max(0.001f, float(At - GetWorld()->GetTimeSeconds()));
	GetWorldTimerManager().SetTimer(SpawnTimer, this, &ThisClass::ProcessNext, Delay, false);
}

void ALomAISpawner::ProcessNext()
{
	if (!bActive || !CanRun() || Pending.IsEmpty())
	{
		return;
	}
	FPendingSpawn Job = Pending.Pop();
	const double Now = GetWorld()->GetTimeSeconds();
	NextSpawnTime = Now + FMath::Max(0.f, SpawnInterval);
	if (GetAliveCount() < Capacity() && !TrySpawn(Job.bRespawn) && bActive)
	{
		// Navigation may still be building at BeginPlay. Bound both the work and the retry count.
		if (++Job.Retries <= 3)
		{
			Job.Due = Now + Job.Retries;
			Pending.Add(Job);
		}
		else
		{
			UE_LOG(LogLomAISpawner, Warning, TEXT("%s [%s]: slot unfilled after 4 attempts. Last attempt: %s"),
				*GetName(), *GetNameSafe(NPCClass.Get()), *LastSpawnFailure);
		}
	}
	Schedule();
}

bool ALomAISpawner::GetCandidate(int32 Attempt, int32 FirstPoint, FVector& Out) const
{
	switch (SpawnMode)
	{
	case ELomAISpawnMode::Habitat:
		if (IsValid(Habitat))
		{
			const FVector E = Habitat->Bounds->GetUnscaledBoxExtent();
			const double X = Random.FRandRange(-1.f, 1.f) * E.X;
			const double Y = Random.FRandRange(-1.f, 1.f) * E.Y;
			Out = Habitat->Bounds->GetComponentTransform().TransformPosition(FVector(X, Y, 0.));
			return true;
		}
		return false;
	case ELomAISpawnMode::Radius:
	{
		const float Angle = Random.FRand() * UE_TWO_PI;
		const float Distance = FMath::Sqrt(Random.FRand()) * FMath::Max(0.f, SpawnRadius);
		Out = GetActorLocation() + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * Distance;
		return true;
	}
	case ELomAISpawnMode::Points:
		if (!SpawnPoints.IsValidIndex(Attempt))
		{
			return false;
		}
		Out = GetActorTransform().TransformPosition(SpawnPoints[(FirstPoint + Attempt) % SpawnPoints.Num()]);
		return true;
	case ELomAISpawnMode::Exact:
		Out = GetActorLocation();
		return Attempt == 0;
	default:
		return false;
	}
}

bool ALomAISpawner::IsSpaced(const FVector& Point) const
{
	const double DistSq = FMath::Square(double(FMath::Max(0.f, MinDistance)));
	for (const APawn* Pawn : Population)
	{
		if (IsValid(Pawn) && FVector::DistSquared(Point, Pawn->GetActorLocation()) < DistSq)
		{
			return false;
		}
	}
	return true;
}

float ALomAISpawner::GetSpawnHalfHeight(const APawn& Defaults)
{
	// A class default character has no registered movement component. Read the physical
	// capsule, independently of the agent used for pathfinding.
	if (const ACharacter* Character = Cast<ACharacter>(&Defaults))
	{
		return Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	}
	float Radius = 0.f;
	float Height = 0.f;
	Defaults.GetSimpleCollisionCylinder(Radius, Height);
	return FMath::Max(Height, Defaults.GetNavAgentPropertiesRef().AgentHeight * 0.5f);
}

APawn* ALomAISpawner::BeginSpawnAt(const FTransform& Transform)
{
	APawn* Pawn = GetWorld()->SpawnActorDeferred<APawn>(NPCClass, Transform, this, nullptr,
		ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding);
	// FinishSpawning may possess immediately, including on a replacement spawn.
	if (IsValid(Pawn) && (IsValid(Habitat) || !GroupId.IsNone()))
	{
		ULomAIHabitatLibrary::ConfigureHabitat(Pawn, Habitat, 650.f, 0.f, bEnableLogging);
		if (auto* Animal = Cast<ALomAICharacter>(Pawn)) Animal->HabitatData.GroupId = GroupId;
	}
	return Pawn;
}

APawn* ALomAISpawner::TrySpawn(bool bReplacement)
{
	TGuardValue<bool> Guard(bSpawning, true);
	LastSpawnFailure.Reset();
	UWorld* World = GetWorld();
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!Nav || !NPCClass)
	{
		LastSpawnFailure = !Nav ? TEXT("Navigation system unavailable") : TEXT("Missing NPC class");
		return nullptr;
	}
	const APawn* Defaults = NPCClass.GetDefaultObject();
	const FNavAgentProperties& Agent = Defaults->GetNavAgentPropertiesRef();
	const float HalfHeight = GetSpawnHalfHeight(*Defaults);
	// Agent dimensions can still be unset (-1) on the class template.
	const FNavAgentProperties* QueryAgent = Agent.IsValid() ? &Agent : nullptr;
	int32 Samples = 0, NoNav = 0, OffPoint = 0, Outside = 0, Crowded = 0, Rejected = 0, Lost = 0;
	FVector LastPoint = GetActorLocation();
	const float SearchZ = SpawnMode == ELomAISpawnMode::Habitat && IsValid(Habitat)
		? float(Habitat->Bounds->GetScaledBoxExtent().Z) : FMath::Max(150.f, HalfHeight * 2.f);
	const bool bFixed = SpawnMode == ELomAISpawnMode::Points || SpawnMode == ELomAISpawnMode::Exact;
	const FVector Extent(40., 40., SearchZ);
	const int32 First = SpawnMode == ELomAISpawnMode::Points ? Random.RandHelper(SpawnPoints.Num()) : 0;
	for (int32 Index = 0; Index < FMath::Clamp(MaxPlacementAttempts, 1, 64); ++Index)
	{
		FVector Candidate;
		if (!GetCandidate(Index, First, Candidate))
		{
			break;
		}
		FNavLocation Ground;
		++Samples;
		LastPoint = Candidate;
		if (!Nav->ProjectPointToNavigation(Candidate, Ground, Extent, QueryAgent))
		{
			++NoNav;
			continue;
		}
		if (bFixed && FVector::DistSquared2D(Candidate, Ground.Location) > 1.)
		{
			++OffPoint;
			continue;
		}
		FVector Location = Ground.Location + FVector::UpVector * (HalfHeight + 2.f);
		if (bFixed)
		{
			Location.X = Candidate.X;
			Location.Y = Candidate.Y;
		}
		LastPoint = Location;
		if ((SpawnMode == ELomAISpawnMode::Habitat && !Habitat->Contains(Location)) ||
			(SpawnMode == ELomAISpawnMode::Radius && FVector::DistSquared2D(Location, GetActorLocation()) > FMath::Square(double(SpawnRadius))))
		{
			++Outside;
			continue;
		}
		if (!IsSpaced(Location))
		{
			++Crowded;
			continue;
		}
		const FTransform Transform(FRotator(0., GetActorRotation().Yaw, 0.), Location);
		APawn* Pawn = BeginSpawnAt(Transform);
		if (!IsValid(Pawn))
		{
			++Rejected;
			continue;
		}
		Pawn->FinishSpawning(Transform);
		if (!IsValid(Pawn))
		{
			++Lost;
			continue;
		}
		if (!Pawn->GetController())
		{
			Pawn->SpawnDefaultController();
		}
		if (!IsValid(Pawn) || !Pawn->GetController() || !bActive || !CanRun())
		{
			LastSpawnFailure = !IsValid(Pawn) ? TEXT("Pawn destroyed during possession") :
				!Pawn->GetController() ? TEXT("No controller after SpawnDefaultController") : TEXT("Spawner deactivated");
			if (IsValid(Pawn))
			{
				Pawn->Destroy();
			}
			return nullptr;
		}
		if (bReplacement)
		{
			++RespawnCount;
		}
		if (bEnableLogging)
		{
			UE_LOG(LogLomAISpawner, Display, TEXT("%s: spawned %s at %s"), *GetName(), *Pawn->GetName(), *Location.ToCompactString());
		}
		Track(Pawn);
		return Pawn;
	}
	LastSpawnFailure = FString::Printf(TEXT("samples=%d noNav=%d offPoint=%d outside=%d minDistance=%d spawnRejected=%d lostOnFinish=%d halfHeight=%.1f last=%s"),
		Samples, NoNav, OffPoint, Outside, Crowded, Rejected, Lost, HalfHeight, *LastPoint.ToCompactString());
	if (bEnableLogging)
	{
		UE_LOG(LogLomAISpawner, Display, TEXT("%s [%s]: %s"), *GetName(), *GetNameSafe(NPCClass.Get()), *LastSpawnFailure);
	}
	return nullptr;
}

void ALomAISpawner::Track(APawn* Pawn)
{
	Population.Add(Pawn);
	Pawn->OnDestroyed.AddDynamic(this, &ThisClass::HandleDestroyed);
	OnNPCSpawned.Broadcast(Pawn);
}

void ALomAISpawner::HandleDestroyed(AActor* Actor)
{
	APawn* Pawn = Cast<APawn>(Actor);
	if (!Pawn || Population.RemoveSingleSwap(Pawn) == 0)
	{
		return;
	}
	if (bActive && bRespawnEnabled && CanRun())
	{
		int32 Reserved = 0;
		for (const FPendingSpawn& Job : Pending)
		{
			Reserved += Job.bRespawn;
		}
		if ((MaxRespawns <= 0 || RespawnCount + Reserved < MaxRespawns) &&
			GetAliveCount() + Pending.Num() < Capacity())
		{
			const float Min = FMath::Max(0.f, DelayMin);
			const float Delay = Random.FRandRange(Min, FMath::Max(Min, DelayMax));
			Pending.Add(FPendingSpawn{GetWorld()->GetTimeSeconds() + Delay, true});
			Schedule();
		}
	}
	const bool bLast = Population.IsEmpty();
	OnNPCDestroyed.Broadcast(Pawn);
	if (bLast && Population.IsEmpty() && !bEndingPlay)
	{
		OnPopulationDepleted.Broadcast();
	}
}
