#include "Telekinesis/LomTK01Character.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Telekinesis/LomTK01GameMode.h"
#include "Telekinesis/LomTelekinesisComponent.h"
#include "UObject/ConstructorHelpers.h"

ALomTK01Character::ALomTK01Character()
{
	PrimaryActorTick.bCanEverTick = true;
	bUseControllerRotationYaw = true;
	GetCharacterMovement()->MaxWalkSpeed = 320.f;
	// Walking into the beam must not substitute for a second grip.
	GetCharacterMovement()->bEnablePhysicsInteraction = false;
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Ignore);

	UCameraComponent* View = CreateDefaultSubobject<UCameraComponent>(TEXT("View"));
	View->SetupAttachment(GetRootComponent());
	View->SetRelativeLocation(FVector(0, 0, BaseEyeHeight));
	View->bUsePawnControlRotation = true;
	Telekinesis = CreateDefaultSubobject<ULomTelekinesisComponent>(TEXT("Telekinesis"));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMeshComponent* Marker = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Partner"));
	Marker->SetupAttachment(GetRootComponent());
	Marker->SetStaticMesh(Cube.Object);
	Marker->SetRelativeScale3D(FVector(0.4, 0.6, 1.6));
	Marker->SetCollisionProfileName(TEXT("NoCollision"));
	Marker->SetOwnerNoSee(true);
}

void ALomTK01Character::SetupPlayerInputComponent(UInputComponent* Input)
{
	Super::SetupPlayerInputComponent(Input);
	Input->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &ThisClass::Grab);
	Input->BindKey(EKeys::LeftMouseButton, IE_Released, this, &ThisClass::Release);
	Input->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &ThisClass::ThrowHeldBody);
	Input->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &ThisClass::Push);
	Input->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &ThisClass::Pull);
	Input->BindKey(EKeys::One, IE_Pressed, this, &ThisClass::ResetDefault);
	Input->BindKey(EKeys::Two, IE_Pressed, this, &ThisClass::ResetPredictive);
	Input->BindKey(EKeys::Three, IE_Pressed, this, &ThisClass::ResetRagdoll);
}

void ALomTK01Character::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC || !PC->IsLocalController())
	{
		return;
	}
	float X = 0.f, Y = 0.f;
	PC->GetInputMouseDelta(X, Y);
	AddControllerYawInput(X * 0.25f);
	AddControllerPitchInput(-Y * 0.25f);
	AddMovementInput(GetActorForwardVector(), PC->IsInputKeyDown(EKeys::W) - PC->IsInputKeyDown(EKeys::S));
	AddMovementInput(GetActorRightVector(), PC->IsInputKeyDown(EKeys::D) - PC->IsInputKeyDown(EKeys::A));
}

void ALomTK01Character::UnPossessed()
{
	Telekinesis->ReleaseServerGrip();
	Super::UnPossessed();
}

void ALomTK01Character::Grab() { Telekinesis->BeginGrip(); }
void ALomTK01Character::ThrowHeldBody() { Telekinesis->RequestThrow(); }
void ALomTK01Character::Release() { Telekinesis->EndGrip(); }
void ALomTK01Character::Push() { Telekinesis->AdjustDistance(25.f); }
void ALomTK01Character::Pull() { Telekinesis->AdjustDistance(-25.f); }
void ALomTK01Character::ResetDefault() { ServerResetTrial(false); }
void ALomTK01Character::ResetPredictive() { ServerResetTrial(true); }
void ALomTK01Character::ResetRagdoll() { ServerResetRagdoll(); }

void ALomTK01Character::ServerResetRagdoll_Implementation()
{
	ALomTK01GameMode* Mode = GetWorld()->GetAuthGameMode<ALomTK01GameMode>();
	const double Now = GetWorld()->GetTimeSeconds();
	if (Mode && IsPlayerControlled() && Now >= NextResetTime)
	{
		NextResetTime = Now + 1.;
		Mode->SpawnRagdoll();
	}
}

void ALomTK01Character::ServerResetTrial_Implementation(bool bPredictive)
{
	ALomTK01GameMode* Mode = GetWorld()->GetAuthGameMode<ALomTK01GameMode>();
	const double Now = GetWorld()->GetTimeSeconds();
	if (Mode && IsPlayerControlled() && Now >= NextResetTime)
	{
		NextResetTime = Now + 1.;
		Mode->ResetTrial(bPredictive);
	}
}
