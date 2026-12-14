#pragma once

#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "LockImpactComponent.generated.h"

class UFMODEvent;
class UMaterialInstanceDynamic;
class UNiagaraSystem;
class UPrimitiveComponent;
class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;

UCLASS(ClassGroup=(Gameplay), meta=(BlueprintSpawnableComponent))
class ULomLockImpactComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ULomLockImpactComponent();

	UFUNCTION(BlueprintCallable, Category="Lock", meta=(DisplayName="Register Lock Impact"))
	bool RegisterLockImpact(AActor* Striker, bool bLocked);

	UFUNCTION(BlueprintCallable, Category="Lock", meta=(DisplayName="Update Lock Presentation"))
	void UpdateLockPresentation(bool bLocked);

protected:
	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	UFUNCTION()
	void OnRep_HitCount();

	UFUNCTION(NetMulticast, Reliable)
	void MulticastLockImpact(uint8 Count, FVector_NetQuantizeNormal IncomingDirection);

	UStaticMeshComponent* AddLockMesh(USceneComponent& Parent, UStaticMesh* Mesh) const;
	void RestoreSwing();
	void StartFall(const FVector& IncomingDirection);
	void UpdateFall(float DeltaTime);
	void DestroyFallingLock();
	void PlayLockSound(const TSoftObjectPtr<UFMODEvent>& Sound, USceneComponent* AttachTo) const;

	UPROPERTY(EditDefaultsOnly, Category="Lock")
	TObjectPtr<UStaticMesh> BodyMesh;

	UPROPERTY(EditDefaultsOnly, Category="Lock")
	TObjectPtr<UStaticMesh> ShackleMesh;

	UPROPERTY(EditDefaultsOnly, Category="Lock")
	TSoftObjectPtr<UNiagaraSystem> ImpactSparks;

	/** Played on every counted hit that does not break the lock (attached to the Lock component). */
	UPROPERTY(EditDefaultsOnly, Category="Lock|Sound")
	TSoftObjectPtr<UFMODEvent> HitSound;

	/** Played on the hit that breaks the lock (attached to the falling lock). */
	UPROPERTY(EditDefaultsOnly, Category="Lock|Sound")
	TSoftObjectPtr<UFMODEvent> BreakSound;

	UPROPERTY(ReplicatedUsing=OnRep_HitCount)
	uint8 HitCount = 0;

	UPROPERTY(Transient)
	TObjectPtr<UPrimitiveComponent> Anchor;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Body;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Shackle;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Lamps;

	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> FallingRoot;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> FallingBody;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> FallingShackle;

	TMap<TWeakObjectPtr<AActor>, double> RecentStrikes;
	FQuat RestRotation = FQuat::Identity;
	FVector FallCenter = FVector::ZeroVector;
	FVector LocalCenter = FVector::ZeroVector;
	FVector FallVelocity = FVector::ZeroVector;
	float GroundRadius = 2.0f;
	float FallElapsed = 0.0f;
	float SwingElapsed = 0.0f;
	float SwingStrength = 0.0f;
	bool bLockedVisual = false;
	bool bSwinging = false;
	bool bSettled = false;
	bool bBounced = false;
};
