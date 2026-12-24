#include "AI/LomCowCharacter.h"

#include "AI/LomCowAIController.h"
#include "AI/LomAIBehaviorStateComponent.h"
#include "AI/LomAIVoiceComponent.h"
#include "AI/LomIdleActivity.h"
#include "Components/CapsuleComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"

ALomCowCharacter::ALomCowCharacter()
{
	bReplicates = true;
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	AIControllerClass = ALomCowAIController::StaticClass();
	GetCapsuleComponent()->InitCapsuleSize(57.f, 85.f);
	GetCapsuleComponent()->SetNotifyRigidBodyCollision(true);
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->RotationRate = FRotator(0.f, 150.f, 0.f);
	GetCharacterMovement()->bEnablePhysicsInteraction = false;
	bUseControllerRotationYaw = false;
	Activities = CreateDefaultSubobject<ULomIdleActivityComponent>(TEXT("IdleActivities"));
	Behavior = CreateDefaultSubobject<ULomAIBehaviorStateComponent>(TEXT("BehaviorState"));
	Voice = CreateDefaultSubobject<ULomAIVoiceComponent>(TEXT("AIVoice"));
}

void ALomCowCharacter::BeginPlay()
{
	Super::BeginPlay();
	if (!HasAuthority()) return;
	Voice->OnGameplayNoise.AddUniqueDynamic(this, &ALomCowCharacter::VoicePulse);
	GetCapsuleComponent()->OnComponentHit.AddUniqueDynamic(this, &ALomCowCharacter::Contact);
}

void ALomCowCharacter::VoicePulse()
{
	if (HasAuthority() && Voice->GetActiveVoice() == FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Agitated")))
		EmitCowNoise(MooRadius);
}

void ALomCowCharacter::Contact(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent* OtherBody, FVector Impulse, const FHitResult& Hit)
{
	auto* AI = Cast<ALomCowAIController>(GetController());
	if (!AI || !IsValid(Other) || Other == this || !OtherBody) return;
	if (const APawn* Pawn = Cast<APawn>(Other))
	{
		if (Pawn->IsPlayerControlled()) AI->Disturb(Other, Other->GetActorLocation());
		return;
	}
	if (!OtherBody->IsSimulatingPhysics()) return;
	const float Mass = FMath::Max(0.1f, OtherBody->GetMass());
	const double ImpactSpeed = FMath::Max(OtherBody->GetPhysicsLinearVelocity().Size(), Impulse.Size() / Mass);
	if (ImpactSpeed >= MinimumImpactSpeed) AI->Disturb(Other, Hit.ImpactPoint);
}

bool ALomCowCharacter::HasPlayerContact() const
{
	// Test the physical capsule only when calming down. Ignore unrelated overlapping sensors.
	TArray<FOverlapResult> Hits;
	GetWorld()->OverlapMultiByObjectType(Hits, GetActorLocation(), FQuat::Identity,
		FCollisionObjectQueryParams::AllObjects, GetCapsuleComponent()->GetCollisionShape(3.f),
		FCollisionQueryParams(SCENE_QUERY_STAT(CowContact), false, this));
	for (const FOverlapResult& Hit : Hits)
	{
		const auto* Pawn = Cast<APawn>(Hit.GetActor());
		if (Pawn && Pawn->IsPlayerControlled() && Hit.GetComponent() == Pawn->GetRootComponent()) return true;
	}
	return false;
}
