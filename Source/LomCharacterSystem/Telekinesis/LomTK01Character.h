#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "LomTK01Character.generated.h"

class ULomTelekinesisComponent;

/** Standalone test controls. No project input mappings or Jelly abilities are required. */
UCLASS()
class LOMCHARACTERSYSTEM_API ALomTK01Character : public ACharacter
{
	GENERATED_BODY()

public:
	ALomTK01Character();
	virtual void Tick(float DeltaSeconds) override;
	virtual void UnPossessed() override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

private:
	UPROPERTY(VisibleAnywhere, Category="TK01")
	TObjectPtr<ULomTelekinesisComponent> Telekinesis;

	void Grab();
	void ThrowHeldBody();
	void Release();
	void Push();
	void Pull();
	void ResetDefault();
	void ResetPredictive();
	void ResetRagdoll();
	double NextResetTime = 0.;

	UFUNCTION(Server, Reliable)
	void ServerResetTrial(bool bPredictive);

	UFUNCTION(Server, Reliable)
	void ServerResetRagdoll();
};
