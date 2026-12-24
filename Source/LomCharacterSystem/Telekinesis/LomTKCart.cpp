#include "Telekinesis/LomTKCart.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Telekinesis/LomTK01GameMode.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/Package.h"

namespace LomTKCart
{
	static bool IsArena(UWorld* World)
	{
		return IsValid(World) && World->IsGameWorld() && !World->bIsTearingDown
			&& World->GetAuthGameMode<ALomTK01GameMode>()
			&& World->GetPackage()->GetName() == FString(TEXT("/Game/Prototypes/TK01/"))
				+ World->StreamingLevelsPrefix + TEXT("L_TK01");
	}
}

ALomTKCart::ALomTKCart()
{
	bReplicates = true;
	SetReplicateMovement(true);
	SetNetUpdateFrequency(60.f);
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	auto Box = [this](FName Name, FVector Center, FVector Size)
	{
		auto* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Part->SetupAttachment(GetRootComponent());
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Cube.Object);
		Part->SetRelativeLocation(Center);
		Part->SetRelativeScale3D(Size / 100.);
		Part->SetCollisionProfileName(TEXT("BlockAllDynamic"));
		Part->SetCanEverAffectNavigation(false);
	};
	// Local Z zero is the upper surface of the deck.
	Box(TEXT("Deck"), {0, 0, -6}, {180, 140, 12});
	Box(TEXT("Left"), {0, -66, 12}, {180, 8, 24});
	Box(TEXT("Right"), {0, 66, 12}, {180, 8, 24});
	Box(TEXT("Front"), {86, 0, 12}, {8, 124, 24});
	Box(TEXT("Back"), {-86, 0, 12}, {8, 124, 24});
}

void ALomTKCart::BeginPlay()
{
	Super::BeginPlay();
	SetActorTickEnabled(HasAuthority() && LomTKCart::IsArena(GetWorld()));
}

UWorld* ALomTKCart::FindArena()
{
	UWorld* Server = nullptr;
	if (GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (!LomTKCart::IsArena(Context.World())) continue;
			if (Server) return nullptr;
			Server = Context.World();
		}
	}
	return Server;
}

ALomTKCart* ALomTKCart::SpawnLoaded(UWorld* World)
{
	if (!LomTKCart::IsArena(World)) return nullptr;
	for (TActorIterator<ALomTKCart> It(World); It; ++It) return nullptr;
	const FVector Origin(StartX, LaneY, 28.);
	if (World->OverlapBlockingTestByProfile(Origin + FVector(0, 0, 40), FQuat::Identity,
		TEXT("PhysicsActor"), FCollisionShape::MakeBox(FVector(92, 72, 54)))) return nullptr;

	auto* Cart = World->SpawnActor<ALomTKCart>(Origin, FRotator::ZeroRotator);
	if (!Cart) return nullptr;
	const FTransform Drop(Origin + FVector(0, 0, 42));
	auto* Body = World->SpawnActorDeferred<ALomTelekinesisBody>(ALomTelekinesisBody::StaticClass(),
		Drop, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (Body)
	{
		Body->ConfigureTrial(false, false);
		Body->FinishSpawning(Drop);
	}
	if (!IsValid(Body))
	{
		Cart->Destroy();
		return nullptr;
	}
	Cart->Cargo = Body;
	return Cart;
}

void ALomTKCart::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Reason == EEndPlayReason::Destroyed && HasAuthority() && Cargo.IsValid())
	{
		Cargo->Destroy();
	}
	Super::EndPlay(Reason);
}

float ALomTKCart::SpeedLimit(float MassKg)
{
	return 200.f / (1.f + FMath::Max(0.f, MassKg) / 15.f);
}

bool ALomTKCart::InTray(const FVector& LocalCenter)
{
	return FMath::Abs(LocalCenter.X) < 82. && FMath::Abs(LocalCenter.Y) < 62.
		&& LocalCenter.Z >= 0. && LocalCenter.Z < 50.;
}

void ALomTKCart::Drive(bool bOutbound)
{
	if (HasAuthority()) Destination = bOutbound ? EndX : StartX;
}

void ALomTKCart::Brake()
{
	if (!HasAuthority()) return;
	Destination = GetActorLocation().X;
	Speed = 0.f;
}

bool ALomTKCart::Unload()
{
	auto* Body = Cargo.Get();
	if (!HasAuthority() || !Body || Body->GetGripCount() || !FMath::IsNearlyZero(Speed)
		|| !InTray(GetActorTransform().InverseTransformPosition(Body->GetActorLocation()))
		|| !Body->GetMesh()->IsSimulatingPhysics() || Body->GetVelocity().Size() > 10.) return false;
	// Lift above the 24 cm rail and land to the right of the lane.
	Body->GetMesh()->AddImpulse(FVector(0, 245, 400), NAME_None, true);
	return true;
}

void ALomTKCart::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!HasAuthority() || DeltaSeconds <= 0.f) return;
	LoadKg = 0.f;
	TArray<UStaticMeshComponent*, TInlineAllocator<4>> AssistedLoads;
	for (TActorIterator<ALomTelekinesisBody> It(GetWorld()); It; ++It)
	{
		UStaticMeshComponent* Mesh = It->GetMesh();
		if (!IsValid(Mesh) || !Mesh->IsSimulatingPhysics()
			|| !InTray(GetActorTransform().InverseTransformPosition(Mesh->GetComponentLocation()))) continue;
		LoadKg += Mesh->GetMass();
		// A grip does not remove weight from the tray. Stop assisting only once
		// the players can apply their own forces, so one grip cannot bypass the limit.
		if (It->GetGripCount() < It->GetMinGrabbers()) AssistedLoads.Add(Mesh);
	}

	const double Remaining = Destination - GetActorLocation().X;
	const float Limit = SpeedLimit(LoadKg);
	constexpr float Accel = 150.f;
	const float Desired = static_cast<float>(FMath::Sign(Remaining)
		* FMath::Min<double>(Limit, FMath::Sqrt(2. * Accel * FMath::Abs(Remaining))));
	Speed = FMath::Clamp(FMath::FInterpConstantTo(Speed, Desired, DeltaSeconds, Accel), -Limit, Limit);
	double Step = Speed * DeltaSeconds;
	if (Step * Remaining >= 0. && FMath::Abs(Step) >= FMath::Abs(Remaining))
	{
		Step = Remaining;
		Speed = 0.f;
	}
	if (Step != 0.) AddActorWorldOffset(FVector(Step, 0, 0));

	// Bounded tangential assistance only. Gravity, contact and leaving the tray stay physical.
	for (UStaticMeshComponent* Mesh : AssistedLoads)
	{
		FVector Slip = FVector(Speed, 0, 0) - Mesh->GetPhysicsLinearVelocity();
		Slip.Z = 0.;
		if (Slip.SizeSquared() > 1.)
		{
			Mesh->AddForce((Slip * 8.).GetClampedToMaxSize(180.), NAME_None, true);
		}
	}
}

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
namespace LomTKCart
{
	static void Command(const TArray<FString>& Args)
	{
		UWorld* World = ALomTKCart::FindArena();
		if (!World)
		{
			UE_LOG(LogTemp, Warning, TEXT("TK01 Cart requires one authoritative L_TK01 world in this process"));
			return;
		}
		const FString Op = Args.IsEmpty() ? TEXT("spawn") : Args[0].ToLower();
		ALomTKCart* Cart = nullptr;
		for (TActorIterator<ALomTKCart> It(World); It; ++It) { Cart = *It; break; }
		if (!Cart && Op == TEXT("spawn")) Cart = ALomTKCart::SpawnLoaded(World);
		if (!Cart)
		{
			UE_LOG(LogTemp, Warning, TEXT("TK01 Cart missing or spawn obstructed. Use Lom.TK01.Cart spawn"));
			return;
		}
		if (Op == TEXT("remove")) { Cart->Destroy(); return; }
		if (Op == TEXT("go")) Cart->Drive(true);
		else if (Op == TEXT("back")) Cart->Drive(false);
		else if (Op == TEXT("stop")) Cart->Brake();
		else if (Op == TEXT("unload") && !Cart->Unload())
		{
			UE_LOG(LogTemp, Warning, TEXT("TK01 Cart unload requires stopped platform and resting unheld cube"));
		}
		UE_LOG(LogTemp, Display, TEXT("TK01 Cart x=%.1f y=%.1f speed=%.1f load=%.1f kg limit=%.1f"),
			Cart->GetActorLocation().X, Cart->GetActorLocation().Y, Cart->GetDriveSpeed(),
			Cart->GetLoadKg(), ALomTKCart::SpeedLimit(Cart->GetLoadKg()));
	}

	static FAutoConsoleCommand CartCommand(TEXT("Lom.TK01.Cart"),
		TEXT("TK01 server: spawn | go | stop | back | unload | status | remove"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Command));
}
#endif
