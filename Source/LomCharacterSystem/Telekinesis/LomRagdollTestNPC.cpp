#include "Telekinesis/LomRagdollTestNPC.h"

#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "Telekinesis/LomRagdollSyncComponent.h"
#include "Telekinesis/LomRagdollTKBody.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "TimerManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarTestWake(TEXT("Lom.Ragdoll.TestWake"), 1,
		TEXT("Test ragdoll NPCs stand up every 30 seconds. Read by the server"), ECVF_Cheat);
	constexpr float WakeStep = 0.5f;
}

ALomRagdollTestNPC::ALomRagdollTestNPC()
{
	bReplicates = true;
	AutoPossessAI = EAutoPossessAI::Disabled;
	// There is no controller, but the NPC must still fall and stand on the floor.
	GetCharacterMovement()->bRunPhysicsWithNoController = true;
	Ragdoll = CreateDefaultSubobject<ULomRagdollSyncComponent>(TEXT("RagdollSync"));
	GetMesh()->SetRelativeLocationAndRotation(FVector(0, 0, -88), FRotator(0, -90, 0));
	// Animation packs bring their own mannequins. The physics asset of FarmerAnimationPack
	// collides with itself and never comes to rest, so do not swap this one for a copy.
	TestMesh = TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(
		TEXT("/Game/Character/Meshes/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")));
	TestIdle = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(
		TEXT("/Game/Character/Meshes/Mannequins/Animations/Manny/MM_Idle.MM_Idle")));
}

void ALomRagdollTestNPC::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(ALomRagdollTestNPC, Idle, COND_InitialOnly);
	DOREPLIFETIME_CONDITION(ALomRagdollTestNPC, BodyMesh, COND_InitialOnly);
}

void ALomRagdollTestNPC::BeginPlay()
{
	if (HasAuthority())
	{
		Idle = TestIdle.LoadSynchronous();
		BodyMesh = TestMesh.LoadSynchronous();
		OnRep_BodyMesh();
	}
	Super::BeginPlay();
	if (HasAuthority())
	{
		Ragdoll->StartRagdoll();
		GetWorldTimerManager().SetTimer(WakeTimer, this, &ThisClass::UpdateWake, WakeStep, true);
	}
}

void ALomRagdollTestNPC::OnRep_BodyMesh()
{
	GetMesh()->SetSkeletalMeshAsset(BodyMesh);
	if (Idle) GetMesh()->PlayAnimation(Idle, true);
}

void ALomRagdollTestNPC::UpdateWake()
{
	StateSeconds += WakeStep;
	if (!Ragdoll->IsRagdoll())
	{
		// Also when waking was switched off in the meantime, so the test body is never lost.
		if (StateSeconds < AwakeSeconds) return;
		Ragdoll->StartRagdoll();
		StateSeconds = 0.f;
	}
	else if (!CVarTestWake.GetValueOnGameThread()) StateSeconds = 0.f;
	// Without room to stand it tries again on the next step.
	else if (StateSeconds >= WakeSeconds && Ragdoll->StopRagdoll()) StateSeconds = 0.f;
}

bool ALomRagdollTestNPC::RunCheat(APawn* Player, const FString& Name, const FString& Argument, bool bOn,
	TSoftClassPtr<ALomRagdollTestNPC> PersonClass, TSoftClassPtr<ALomRagdollTestNPC> CowClass, FString& Reply)
{
	if (Name == TEXT("npcwake"))
	{
		CVarTestWake->Set(bOn ? 1 : 0, ECVF_SetByConsole);
		Reply = bOn ? TEXT("npcwake: ON, test NPCs stand up every 30 s") : TEXT("npcwake: OFF");
		return true;
	}
	if (Name == TEXT("tkpoint"))
	{
		ALomTelekinesisBody::SetPointPull(bOn);
		Reply = bOn ? TEXT("tkpoint: ON for all players, items hang from the point where they are held") : TEXT("tkpoint: OFF");
		return true;
	}
	if (Name != TEXT("npc") && Name != TEXT("npcsolo")) return false;
	if (!IsValid(Player) || !Player->HasAuthority())
	{
		Reply = Name + TEXT(": no character");
		return true;
	}
	if (Name == TEXT("npcsolo"))
	{
		ALomRagdollTKBody::SetSolo(Player->GetWorld(), bOn);
		Reply = bOn ? TEXT("npcsolo: ON, one player can carry a ragdoll") : TEXT("npcsolo: OFF");
		return true;
	}
	const bool bCow = Argument.Equals(TEXT("cow"), ESearchCase::IgnoreCase);
	if (!bCow && !Argument.IsEmpty())
	{
		Reply = FString::Printf(TEXT("npc: unknown body '%s', use npc or npc cow"), *Argument);
		return true;
	}
	UClass* Class = (bCow ? CowClass : PersonClass).LoadSynchronous();
	if (!Class)
	{
		Reply = TEXT("npc: the body class is not set or not in this build");
		return true;
	}
	const FVector Eye = Player->GetPawnViewLocation();
	const FVector Forward = FRotator(0., Player->GetControlRotation().Yaw, 0.).Vector();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(LomTestNPC), false, Player);
	FHitResult Hit;
	FVector Location = Eye + Forward * 200.;
	if (Player->GetWorld()->LineTraceSingleByChannel(Hit, Eye, Location, ECC_Pawn, Query))
		Location = Hit.ImpactPoint - Forward * 50.;
	if (Player->GetWorld()->LineTraceSingleByChannel(Hit, Location, Location - FVector(0, 0, 500.), ECC_Pawn, Query))
		Location = Hit.ImpactPoint;
	Location.Z += GetDefault<ALomRagdollTestNPC>(Class)->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 5.;
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
	const bool bSpawned = Player->GetWorld()->SpawnActor<ALomRagdollTestNPC>(Class, Location,
		FRotator(0., Player->GetControlRotation().Yaw + 180., 0.), Params) != nullptr;
	Reply = bSpawned ? TEXT("npc: spawned. One player carries it only after npcsolo 1") : TEXT("npc: spawn failed");
	return true;
}
