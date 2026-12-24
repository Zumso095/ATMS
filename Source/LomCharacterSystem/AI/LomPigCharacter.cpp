#include "AI/LomPigCharacter.h"
#include "AI/LomPigAIController.h"
#include "AI/LomAIBehaviorStateComponent.h"
#include "AI/LomAIVoiceComponent.h"
#include "AI/LomIdleActivity.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

ALomPigCharacter::ALomPigCharacter()
{
	bReplicates = true;
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	AIControllerClass = ALomPigAIController::StaticClass();
	GetCapsuleComponent()->InitCapsuleSize(42.f, 50.f);
	GetCapsuleComponent()->SetNotifyRigidBodyCollision(true);
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->RotationRate = FRotator(0.f, 360.f, 0.f);
	GetCharacterMovement()->bEnablePhysicsInteraction = false;
	bUseControllerRotationYaw = false;
	Activities = CreateDefaultSubobject<ULomIdleActivityComponent>(TEXT("IdleActivities"));
	Behavior = CreateDefaultSubobject<ULomAIBehaviorStateComponent>(TEXT("BehaviorState"));
	Voice = CreateDefaultSubobject<ULomAIVoiceComponent>(TEXT("AIVoice"));
	GuardZone = CreateDefaultSubobject<USphereComponent>(TEXT("GuardZone"));
	GuardZone->SetupAttachment(GetCapsuleComponent());
	GuardZone->InitSphereRadius(300.f);
	GuardZone->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	GuardZone->SetCollisionResponseToAllChannels(ECR_Ignore);
	GuardZone->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	GuardZone->SetCanEverAffectNavigation(false);
}

void ALomPigCharacter::BeginPlay()
{
	Super::BeginPlay();
	if (!HasAuthority()) return;
	Voice->OnGameplayNoise.AddUniqueDynamic(this, &ALomPigCharacter::VoicePulse);
	GetCapsuleComponent()->OnComponentHit.AddUniqueDynamic(this, &ALomPigCharacter::Contact);
}

void ALomPigCharacter::VoicePulse()
{
	if (!HasAuthority()) return;
	EmitPigNoise(Voice->GetActiveVoice() == FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Guard"))
		? SnortRadius : SquealRadius);
}

void ALomPigCharacter::Contact(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent* OtherComp, FVector, const FHitResult& Hit)
{
	auto* AI = Cast<ALomPigAIController>(GetController());
	if (!AI || !IsValid(Other) || Other == this || !OtherComp) return;
	const APawn* Pawn = Cast<APawn>(Other);
	const bool bPlayer = Pawn && Pawn->IsPlayerControlled();
	const bool bThrown = OtherComp->IsSimulatingPhysics() && OtherComp->GetPhysicsLinearVelocity().Size() > 80.f;
	if (bPlayer || bThrown) AI->DirectStimulus(Other, bPlayer ? Other->GetActorLocation() : FVector(Hit.ImpactPoint));
}
