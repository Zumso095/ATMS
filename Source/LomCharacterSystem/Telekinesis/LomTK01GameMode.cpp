#include "Telekinesis/LomTK01GameMode.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Telekinesis/LomRagdollTestNPC.h"
#include "Telekinesis/LomTK01Character.h"
#include "Telekinesis/LomTK01HUD.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "UObject/ConstructorHelpers.h"

ALomTK01Arena::ALomTK01Arena()
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
	GetRootComponent()->SetMobility(EComponentMobility::Static);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Paint(
		TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	auto AddBox = [this](FName Name, FVector Center, FVector Size)
	{
		UStaticMeshComponent* Box = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Box->SetupAttachment(GetRootComponent());
		Box->SetMobility(EComponentMobility::Static);
		Box->SetStaticMesh(Cube.Object);
		Box->SetMaterial(0, Paint.Object);
		Box->SetRelativeLocation(Center);
		Box->SetRelativeScale3D(Size / 100.0);
		Box->SetCollisionProfileName(TEXT("BlockAll"));
		return Box;
	};

	Floor = AddBox(TEXT("Floor"), {200, 0, -10}, {2000, 1500, 20});
	AddBox(TEXT("Ceiling"), {200, 0, 430}, {2000, 1500, 20});
	AddBox(TEXT("BackWall"), {-810, 0, 210}, {20, 1500, 420});
	AddBox(TEXT("FarWall"), {1210, 0, 210}, {20, 1500, 420});
	AddBox(TEXT("LeftWall"), {200, -760, 210}, {2000, 20, 420});
	AddBox(TEXT("RightWall"), {200, 760, 210}, {2000, 20, 420});

	// The clear opening is 140 x 240 cm. The 300 cm beam must turn to fit.
	AddBox(TEXT("LeftJamb"), {500, -410, 210}, {20, 680, 420});
	AddBox(TEXT("RightJamb"), {500, 410, 210}, {20, 680, 420});
	AddBox(TEXT("Lintel"), {500, 0, 330}, {20, 140, 180});
	for (int32 Side : {-1, 1})
	{
		UStaticMeshComponent* Stripe = AddBox(Side < 0 ? TEXT("LeftGuide") : TEXT("RightGuide"),
			{350, Side * 68.0, 0.1}, {1150, 4, 0.2});
		Stripe->SetCollisionProfileName(TEXT("NoCollision"));
		Stripe->SetCastShadow(false);
		Stripe->ComponentTags.Add(TEXT("Guide"));
	}

	UTextRenderComponent* Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Clearance"));
	Label->SetupAttachment(GetRootComponent());
	Label->SetRelativeLocationAndRotation(FVector(489, 0, 275), FRotator(0, 180, 0));
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetWorldSize(30);
	Label->SetTextRenderColor(FColor(6, 21, 36));
	Label->SetText(FText::AsCultureInvariant(TEXT("140 cm")));

	// Movable lights keep this room independent of a baked lighting build.
	auto AddLamp = [this](FName Name, FVector Center, FLinearColor Tint)
	{
		UPointLightComponent* Lamp = CreateDefaultSubobject<UPointLightComponent>(Name);
		Lamp->SetupAttachment(GetRootComponent());
		Lamp->SetMobility(EComponentMobility::Movable);
		Lamp->SetRelativeLocation(Center);
		Lamp->SetAttenuationRadius(1050.f);
		Lamp->SetIntensity(6500.f);
		Lamp->SetLightColor(Tint);
	};
	AddLamp(TEXT("Key"), {-240, -280, 335}, {1.f, 0.90f, 0.76f});
	AddLamp(TEXT("Fill"), {200, 330, 335}, {0.68f, 0.84f, 1.f});
	AddLamp(TEXT("Exit"), {865, 0, 335}, {0.48f, 1.f, 0.90f});
}

void ALomTK01Arena::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() != NM_DedicatedServer)
	{
		TInlineComponentArray<UStaticMeshComponent*> Boxes(this);
		for (UStaticMeshComponent* Box : Boxes)
		{
			const FLinearColor Tint = Box == Floor ? FLinearColor(0.055f, 0.085f, 0.12f)
				: Box->ComponentHasTag(TEXT("Guide")) ? FLinearColor(0.07f, 0.75f, 0.55f)
				: FLinearColor(0.32f, 0.4f, 0.47f);
			Box->SetVectorParameterValueOnMaterials(TEXT("Color"), FVector(Tint.R, Tint.G, Tint.B));
		}
	}
}

ALomTK01GameMode::ALomTK01GameMode()
{
	DefaultPawnClass = ALomTK01Character::StaticClass();
	HUDClass = ALomTK01HUD::StaticClass();
}

void ALomTK01GameMode::BeginPlay()
{
	Super::BeginPlay();
	ResetTrial(false);
}

void ALomTK01GameMode::ResetTrial(bool bPredictive)
{
	for (ALomTelekinesisBody* Body : TrialBodies)
	{
		if (IsValid(Body))
		{
			Body->Destroy();
		}
	}
	TrialBodies.Reset();
	if (IsValid(TrialRagdoll)) TrialRagdoll->Destroy();
	TrialRagdoll = nullptr;

	// Recreate the same pair so the previous mode's velocity and grips cannot leak into a run.
	for (bool bHeavy : {true, false})
	{
		const FTransform Spawn(bHeavy ? FVector(0, 0, 16) : FVector(0, 280, 26));
		ALomTelekinesisBody* Body = GetWorld()->SpawnActorDeferred<ALomTelekinesisBody>(
			ALomTelekinesisBody::StaticClass(), Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (ensure(Body))
		{
			Body->ConfigureTrial(bHeavy, bPredictive);
			Body->FinishSpawning(Spawn);
			TrialBodies.Add(Body);
		}
	}
}

ALomRagdollTestNPC* ALomTK01GameMode::SpawnRagdoll(const FVector& Location, UClass* Class)
{
	if (IsValid(TrialRagdoll)) TrialRagdoll->Destroy();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	TrialRagdoll = GetWorld()->SpawnActor<ALomRagdollTestNPC>(
		Class ? Class : ALomRagdollTestNPC::StaticClass(), Location, FRotator::ZeroRotator, Params);
	return TrialRagdoll;
}
