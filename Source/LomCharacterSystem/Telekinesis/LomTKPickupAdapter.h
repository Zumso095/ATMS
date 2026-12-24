#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GameplayEffectTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "TimerManager.h"
#include "LomTKPickupAdapter.generated.h"

class UWorld;
class UGameplayAbility;
class ULomJellyTKPilot;
class ULomInventoryItemDefinition;
class UGameplayEffect;
class UMaterialInterface;
class ALomTKJellyPickupBody;

/** The server settles a loose pickup once. Its pose travels with the cart, not with the grip. */
USTRUCT()
struct FLomTKCartItem
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<AActor> Item = nullptr;

	UPROPERTY()
	FVector Position = FVector::ZeroVector;

	UPROPERTY()
	FRotator Rotation = FRotator::ZeroRotator;

	UPROPERTY()
	bool bSharedPickup = false;
};

/** Item policy shared by the legacy aim assist and the server's final grab check. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomTKPickupLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Only the peer driving pickup physics may report a hit or slide to the server. */
	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	static bool IsPickupSoundSource(AActor* Pickup);

	/** Route the existing Alt + Look action for either kind of hold. */
	UFUNCTION(BlueprintPure, Category = "Telekinesis", meta = (DefaultToSelf = "Avatar"))
	static bool HasRotatablePickup(AActor* Avatar, bool bLegacyHeld);

	UFUNCTION(BlueprintCallable, Category = "Telekinesis", meta = (DefaultToSelf = "Avatar"))
	static bool RotateSharedPickup(AActor* Avatar, FVector2D Axis);

	/** Called after ScanInside. Return false to keep the original cart path. */
	UFUNCTION(BlueprintCallable, Category = "Telekinesis")
	static bool UpdateSharedCart(AActor* Cart, const TArray<AActor*>& Items, FVector InsideOffset, FVector InsideExtent);

	/** The shared binding releases its own load during teardown. */
	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	static bool IsSharedCart(AActor* Cart);

	/** Independent of the legacy CanGrab flag, which changes when a player steps off. */
	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	static bool HasSharedPickupBinding(AActor* Pickup);

	/** Check the actual grip, independently of network ownership. */
	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	static bool IsLoosePickup(AActor* Pickup);

	/** Restore a carried pickup before applying the legacy grab profile. */
	UFUNCTION(BlueprintCallable, Category = "Telekinesis")
	static void UnloadForPickup(AActor* Pickup);

	/** Additional item permission only. The ability still checks CanGrab and reach. */
	UFUNCTION(BlueprintPure, Category = "Telekinesis")
	static bool AllowsLegacyTelekinesis(const AActor* Candidate);

	/** Start once on ability activation, then recheck the same target during charge and on release. */
	UFUNCTION(BlueprintCallable, Category = "Telekinesis")
	static AActor* ResolveJellyThrow(AActor* Avatar, AActor* LegacyItem, bool bStart);

	/** Submit the impulse and cost calculated by the server instance of GA_J_ThrowItem. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Telekinesis")
	static void SubmitJellyThrow(AActor* Avatar, AActor* Target, double Impulse, FGameplayEffectSpecHandle Cost);

	/** Release only this ability's predicted input on finish or cancellation. */
	UFUNCTION(BlueprintCallable, Category = "Telekinesis", meta = (DefaultToSelf = "Ability"))
	static void EndJellyThrow(UGameplayAbility* Ability);

private:
	static ALomTKJellyPickupBody* FindBinding(AActor* Pickup);
};

/** Keeps Jelly's pickup and legacy targeting rules out of the shared physics body. */
UCLASS()
class LOMCHARACTERSYSTEM_API ALomTKJellyPickupBody : public ALomTelekinesisBody
{
	GENERATED_BODY()

public:
	virtual bool CanAssistPastHit(const AActor* Actor) const override;
	virtual bool IsAvailableForGrip() const override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	AActor* GetCarriedItem(int32 Index) const;

protected:
	virtual UStaticMeshComponent* PrepareExternalMesh(AActor* Actor) override;
	virtual void OnHeldPhysicsChanged(bool bHeld) override;
	virtual void ReleaseExternalMesh() override;

private:
	friend class ULomTKPickupLibrary;
	struct FLocalCargo
	{
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		TWeakObjectPtr<UActorComponent> LegacySync;
		ECollisionEnabled::Type Collision = ECollisionEnabled::QueryAndPhysics;
		ECollisionResponse Pawn = ECR_Ignore;
		bool bReplicateMovement = false;
		bool bSyncTick = false;
	};

	UPROPERTY(Replicated)
	TArray<FLomTKCartItem> Cargo;
	TMap<TWeakObjectPtr<AActor>, FLocalCargo> LocalCargo;
	FDelegateHandle FollowHandle;
	bool bReseatCargo = false;
	bool HasCarryingGrip() const;
	void UpdateCargo(const TArray<AActor*>& Items, const FVector& Center, const FVector& Extent);
	void FollowCargo(UWorld* World, ELevelTick Tick, float DeltaSeconds);
	void Unload(AActor* Item);
	void ClearCargo();

	void UpdateGripOverlay(bool bHeld);
	void UpdateVisualOverlay();

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PreviousOverlay;
	TWeakObjectPtr<UMaterialInterface> GripOverlay;

	// Saved independently on each peer. A world binding never owns its pickup.
	TWeakObjectPtr<UActorComponent> SavedSync;
	TWeakObjectPtr<UStaticMeshComponent> SavedMesh;
	TWeakObjectPtr<UClass> BoundDefinition;
	EPhysicsReplicationMode PreviousMode = EPhysicsReplicationMode::Default;
	ECollisionResponse PreviousPawnResponse = ECR_Ignore;
	bool bRestorePawn = false;
	bool bWasReplicatingMovement = false;
	bool bWasReplicatingMesh = false;
	bool bWasReplicatingSync = false;
	bool bWasActive = false;
	bool bWasTicking = false;
	bool bWasRegistered = false;
};

/** Server-only discovery. Waits for a real Jelly AbilitySet grant before touching level actors. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomJellyTKWorld : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

private:
	friend class ULomTKPickupLibrary;
	friend class ALomTKJellyPickupBody;
	// Also populated on clients. A pickup can ride in only one cart at a time.
	TMap<TWeakObjectPtr<AActor>, TWeakObjectPtr<ALomTKJellyPickupBody>> Carriers;
	void Refresh();
	void QueueActor(AActor* Actor);
	void LevelAdded(ULevel* Level, UWorld* World);
	void StopTracking();

	FTimerHandle RefreshTimer;
	FDelegateHandle SpawnHandle;
	FDelegateHandle LevelHandle;
	TSet<TWeakObjectPtr<AActor>> Pending;
	TSet<TWeakObjectPtr<ULomJellyTKPilot>> Inputs;
	TMap<TWeakObjectPtr<AActor>, TWeakObjectPtr<ALomTKJellyPickupBody>> Bindings;
};

namespace LomTKPickupAdapter
{
	/** Optional movement penalty and holder effect from the item's specific data. */
	void ReadHolderSettings(const AActor* Item, float& Heavy, TSubclassOf<UGameplayEffect>& Effect);

	/** Local mesh bounds including any pivot offset, for server-side placement. */
	LOMCHARACTERSYSTEM_API bool GetItemBounds(FName Item, FBox& Bounds);

	/** Shared Physics on standard loot or a supported cart, with both physics profiles. */
	LOMCHARACTERSYSTEM_API bool SupportsWorldItem(UClass* Definition);
	LOMCHARACTERSYSTEM_API bool SupportsWorldItem(const ULomInventoryItemDefinition& Item);

	/** Keep custom targets on their original path. Disabled always takes precedence. */
	LOMCHARACTERSYSTEM_API bool AllowsLegacyItem(const ULomInventoryItemDefinition& Item, bool bSharedTarget);

	/** Server only. The returned body owns cleanup of the spawned pickup. */
	LOMCHARACTERSYSTEM_API ALomTelekinesisBody* SpawnItem(UWorld* World, const FTransform& Transform, FName Item);
	LOMCHARACTERSYSTEM_API ALomTelekinesisBody* SpawnLock(UWorld* World, const FTransform& Transform);
}
