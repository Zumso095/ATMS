#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LomTKCart.generated.h"

class ALomTelekinesisBody;

/** TK01 rail platform. Only its deck and rails move kinematically. */
UCLASS(Transient, NotBlueprintable)
class LOMCHARACTERSYSTEM_API ALomTKCart : public AActor
{
	GENERATED_BODY()

public:
	ALomTKCart();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	static constexpr double StartX = -260.;
	static constexpr double EndX = 220.;
	static constexpr double LaneY = -480.;
	static float SpeedLimit(float MassKg);
	static bool InTray(const FVector& LocalCenter);
	static UWorld* FindArena();
	static ALomTKCart* SpawnLoaded(UWorld* World);

	void Drive(bool bOutbound);
	void Brake();
	bool Unload();
	float GetLoadKg() const { return LoadKg; }
	float GetDriveSpeed() const { return Speed; }
	ALomTelekinesisBody* GetCargo() const { return Cargo.Get(); }

private:
	TWeakObjectPtr<ALomTelekinesisBody> Cargo;
	double Destination = StartX;
	float Speed = 0.f;
	float LoadKg = 0.f;
};
