#include "Telekinesis/LomTKBeamComponent.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Character.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	const FName PalmBone(TEXT("middle_01_l"));
	const FName HandBone(TEXT("hand_l"));
	const FName StrainParameter(TEXT("Strain"));
	/** Radius of SM_TK_BeamTube at scale 1. */
	constexpr float TubeRadiusCm = 10.f;
	constexpr float GrowSeconds = 0.12f;
	constexpr float StrainBlendSpeed = 6.f;
}

ULomTKBeamComponent::ULomTKBeamComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	// After the hand animation and after the body has placed its smoothed copy.
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Tube(
		TEXT("/Game/AllienTookMyStaff/content_1/vfx_telekines/SM_TK_BeamTube.SM_TK_BeamTube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Beam(
		TEXT("/Game/AllienTookMyStaff/content_1/vfx_telekines/MI_TK_Beam.MI_TK_Beam"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Glow(
		TEXT("/Game/M_Materials/Stelth/M_stelth2_Inst1.M_stelth2_Inst1"));
	BeamMesh = Tube.Object;
	BeamMaterial = Beam.Object;
	GlowMaterial = Glow.Object;
}

UMaterialInterface* ULomTKBeamComponent::GetGlowMaterial()
{
	return GetDefault<ULomTKBeamComponent>()->GlowMaterial;
}

FVector ULomTKBeamComponent::GetHandLocation(const APawn* Pawn)
{
	const auto* Character = Cast<ACharacter>(Pawn);
	const USkeletalMeshComponent* Mesh = Character ? Character->GetMesh() : nullptr;
	if (IsValid(Mesh) && Mesh->GetSkeletalMeshAsset())
	{
		for (const FName Bone : {PalmBone, HandBone})
			if (Mesh->GetBoneIndex(Bone) != INDEX_NONE) return Mesh->GetSocketLocation(Bone);
	}
	return Pawn->GetPawnViewLocation() + Pawn->GetBaseAimRotation().RotateVector(FVector(35., -20., -25.));
}

int32 ULomTKBeamComponent::GetVisibleBeamCount() const
{
	int32 Count = 0;
	for (const FBeam& Beam : Beams) Count += Beam.Mesh.IsValid() && Beam.Mesh->IsVisible();
	return Count;
}

bool ULomTKBeamComponent::CreateBeam(FBeam& Beam)
{
	if (Beam.Mesh.IsValid()) return true;
	if (!BeamMesh || !BeamMaterial) return false;
	auto* Mesh = NewObject<USplineMeshComponent>(GetOwner(), NAME_None, RF_Transient);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetGenerateOverlapEvents(false);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->SetCastShadow(false);
	Mesh->SetReceivesDecals(false);
	Mesh->SetStaticMesh(BeamMesh);
	auto* Material = UMaterialInstanceDynamic::Create(BeamMaterial, Mesh);
	Mesh->SetMaterial(0, Material);
	Mesh->RegisterComponent();
	Beam.Mesh = Mesh;
	Beam.Material = Material;
	return true;
}

void ULomTKBeamComponent::RemoveBeam(FBeam& Beam)
{
	if (auto* Mesh = Beam.Mesh.Get()) Mesh->DestroyComponent();
	Beam.Mesh.Reset();
}

void ULomTKBeamComponent::OnUnregister()
{
	for (FBeam& Beam : Beams) RemoveBeam(Beam);
	Beams.Reset();
	Super::OnUnregister();
}

void ULomTKBeamComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	const auto* Body = Cast<ALomTelekinesisBody>(GetOwner());
	if (!Body) return;
	const auto& Holders = Body->GetHolders();
	for (int32 I = Beams.Num() - 1; I >= 0; --I)
	{
		if (Beams[I].Holder.IsValid() && Holders.Contains(Beams[I].Holder.Get())) continue;
		RemoveBeam(Beams[I]);
		Beams.RemoveAtSwap(I);
	}
	if (Holders.IsEmpty())
	{
		SetComponentTickEnabled(false);
		return;
	}
	const bool bStrained = !Body->HasLiftSupport() || Body->IsOverloaded();
	for (int32 I = 0; I < Holders.Num(); ++I)
	{
		// A holder outside this client's relevancy resolves later, together with its beam.
		APawn* Holder = Holders[I];
		if (!IsValid(Holder)) continue;
		FBeam* Beam = Beams.FindByPredicate([Holder](const FBeam& Other) { return Other.Holder == Holder; });
		if (!Beam)
		{
			Beam = &Beams.AddDefaulted_GetRef();
			Beam->Holder = Holder;
			Beam->Strain = bStrained;
		}
		if (!CreateBeam(*Beam)) continue;
		const FVector Hand = GetHandLocation(Holder);
		const FVector End = Body->GetVisualGripLocation(I) - Hand;
		const double Length = End.Size();
		USplineMeshComponent* Mesh = Beam->Mesh.Get();
		const bool bShow = !Holder->IsHidden() && Length > 1.;
		if (Mesh->IsVisible() != bShow) Mesh->SetVisibility(bShow);
		if (!bShow) continue;
		Beam->Growth = FMath::Min(1.f, Beam->Growth + DeltaTime / GrowSeconds);
		Beam->Strain = FMath::FInterpTo(Beam->Strain, bStrained ? 1.f : 0.f, DeltaTime, StrainBlendSpeed);
		// Leave along the aim and arrive along the line to the item. A lagging load bends the beam.
		const FVector Aim = Holder->GetBaseAimRotation().Vector();
		Mesh->SetWorldLocationAndRotation(Hand, FQuat::Identity);
		Mesh->SetSplineUpDir(FMath::Abs(End.Z) > 0.9 * Length ? FVector::ForwardVector : FVector::UpVector, false);
		Mesh->SetStartScale(FVector2D(HandRadius * Beam->Growth / TubeRadiusCm), false);
		Mesh->SetEndScale(FVector2D(ItemRadius * Beam->Growth / TubeRadiusCm), false);
		Mesh->SetStartAndEnd(FVector::ZeroVector, Aim * Length, End, End, true);
		if (auto* Material = Beam->Material.Get()) Material->SetScalarParameterValue(StrainParameter, Beam->Strain);
	}
}
