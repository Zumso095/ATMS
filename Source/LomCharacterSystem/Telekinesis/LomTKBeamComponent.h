#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LomTKBeamComponent.generated.h"

class APawn;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USplineMeshComponent;
class UStaticMesh;

/** Local presentation of a telekinesis body: one beam from the left hand of every holder to the point they hold.
 *  Look and colours live in MI_TK_Beam. Created on demand and never on a dedicated server. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomTKBeamComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ULomTKBeamComponent();
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	virtual void OnUnregister() override;

	/** Overlay for everything that is held, shared by items and ragdolls. */
	static UMaterialInterface* GetGlowMaterial();

	/** Palm of the telekinesis animation, or a point in front of the chest without that skeleton. */
	static FVector GetHandLocation(const APawn* Pawn);

	int32 GetVisibleBeamCount() const;

protected:
	UPROPERTY(EditDefaultsOnly, Category="Beam")
	TObjectPtr<UStaticMesh> BeamMesh;

	UPROPERTY(EditDefaultsOnly, Category="Beam")
	TObjectPtr<UMaterialInterface> BeamMaterial;

	UPROPERTY(EditDefaultsOnly, Category="Beam")
	TObjectPtr<UMaterialInterface> GlowMaterial;

	UPROPERTY(EditDefaultsOnly, Category="Beam", meta=(ClampMin="0.1", Units="cm"))
	float HandRadius = 1.5f;

	UPROPERTY(EditDefaultsOnly, Category="Beam", meta=(ClampMin="0.1", Units="cm"))
	float ItemRadius = 4.f;

private:
	struct FBeam
	{
		TWeakObjectPtr<APawn> Holder;
		TWeakObjectPtr<USplineMeshComponent> Mesh;
		TWeakObjectPtr<UMaterialInstanceDynamic> Material;
		float Growth = 0.f;
		float Strain = 0.f;
	};
	TArray<FBeam> Beams;

	bool CreateBeam(FBeam& Beam);
	static void RemoveBeam(FBeam& Beam);
};
