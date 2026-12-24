// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LomQuickBarComponent.generated.h"

class ULomInventoryItemInstance;
class ULomInventoryItemDefinition;
class ULomInventoryManagerComponent;
class ULomEquipmentItemInstance;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnSlotAddedDelegate, ULomInventoryItemInstance*, InventoryItemInstance, int32, Index);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnSlotEmptyDelegate, ULomInventoryItemInstance*, InventoryItemInstance, int32, Index);
// Fires when the active slot index changes. Server: in ActivateSlotByIndex. Clients: OnRep of currentSlotIndex.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnActiveSlotChangedDelegate, int32, OldIndex, int32, NewIndex, ULomInventoryItemInstance*, NewItemInstance);


UCLASS( ClassGroup=(Custom), meta=(BlueprintSpawnableComponent) )
class LOMCHARACTERSYSTEM_API ULomQuickBarComponent : public UActorComponent
{
	GENERATED_BODY()

public:	
	// Sets default values for this component's properties
	ULomQuickBarComponent();
	UPROPERTY(BlueprintAssignable)
	FOnSlotAddedDelegate NotifySlotAdded;

	UPROPERTY(BlueprintAssignable)
	FOnSlotEmptyDelegate NotifySlotEmpty;

	UPROPERTY(BlueprintAssignable)
	FOnActiveSlotChangedDelegate OnActiveSlotChanged;

	UPROPERTY(EditAnywhere)
	int32 SlotsCount = 5;

protected:
	// Called when the game starts
	virtual void BeginPlay() override;

public:	
	// Called every frame
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
public:
	
	UFUNCTION(BlueprintCallable)
	void NextItem();
	
	UFUNCTION(BlueprintCallable)
	void PreviousItem();
	
	UFUNCTION(BlueprintCallable)
	int32 AddItemToSlot(ULomInventoryItemInstance* InventoryItemInstance);
	
	UFUNCTION(BlueprintCallable)
	int32 AddItemToSlotByIndex(ULomInventoryItemInstance* InventoryItemInstance, int32 Index);

	UFUNCTION(BlueprintCallable)
	void RemoveFromSlot(ULomInventoryItemInstance* InventoryItemInstance);
	
	UFUNCTION(BlueprintCallable)
	ULomEquipmentItemInstance* ActivateSlotByIndex(int32 Index);

	UFUNCTION(BlueprintCallable)
	void DeactivateActiveSlot();

	UFUNCTION(BlueprintCallable)
	void DropItemFromActiveSlot();

	UFUNCTION(BlueprintCallable)
	ULomInventoryItemInstance* GetItemFromActiveSlot();

	UFUNCTION(BlueprintCallable)
	ULomInventoryItemInstance* GetItemFromSlot(int32 Index);

	UFUNCTION(BlueprintCallable)
	int32 GetCurrentSlotIndex();

	// Synchronous server exchange. Restore individual tag stacks on the unpublished item before committing.
	ULomInventoryItemInstance* PreparePickup(AActor* Pickup, TSubclassOf<ULomInventoryItemDefinition> ItemDefinition,
		int32 Index, ULomInventoryItemInstance*& OutExpectedOld);

	// Pass a freshly spawned drop only when replacing an item. On failure the temporary actor is discarded.
	// After a successful commit the caller applies the pickup effects and destroys the original pickup.
	bool CommitPickup(AActor* Pickup, int32 Index, ULomInventoryItemInstance* ExpectedOld,
		ULomInventoryItemInstance* Prepared, AActor* DroppedActor);
	bool CommitDrop(ULomInventoryItemInstance* Item, AActor* DroppedActor);

private:
	struct FPendingPickup
	{
		TWeakObjectPtr<AActor> Source;
		TWeakObjectPtr<ULomInventoryItemInstance> Prepared;
		TWeakObjectPtr<ULomInventoryItemInstance> ExpectedOld;
		int32 Index = INDEX_NONE;
	};
	FPendingPickup PendingPickup;
	bool bSlotMutationInProgress = false;
	bool CanMutateSlots() const;
	bool CanUseWorldItem(const AActor* Actor) const;
	ULomInventoryManagerComponent* CheckPickup(AActor* Pickup, int32 Index, int32& OutEntryIndex) const;
	void PublishExchange(ULomInventoryManagerComponent& Inventory, int32 EntryIndex, int32 SlotIndex,
		ULomInventoryItemInstance* OldItem, ULomInventoryItemInstance* NewItem, AActor* DroppedActor);
	void RemoveFromSlotInternal(ULomInventoryItemInstance* Item);

	UPROPERTY(ReplicatedUsing = "OnRep_SlotsChanged")
	TArray<ULomInventoryItemInstance*> Slots;

	UPROPERTY(ReplicatedUsing = "OnRep_CurrentSlotIndex")
	int32 currentSlotIndex = 0;

private:

	UFUNCTION()
	void OnInventoryItemRemoved(ULomInventoryItemInstance* InventoryItemInstance);

	UFUNCTION()
	void OnRep_SlotsChanged(const TArray<ULomInventoryItemInstance*>& OldItems);

	UFUNCTION()
	void OnRep_CurrentSlotIndex(int32 OldIndex);
		
};
