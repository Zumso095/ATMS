// Fill out your copyright notice in the Description page of Project Settings.


#include "Equipment/LomQuickBarComponent.h"
#include "Equipment/LomEquipmentManagerComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/LomInventoryItemInstance.h"
#include "Inventory/LomInventoryManagerComponent.h"
#include "Net/UnrealNetwork.h"

namespace LomQuickBar
{
	// All inventories must see a claim during synchronous callbacks, including another player's inventory.
	const FName Claimed(TEXT("Lom.Inventory.Claimed"));
	const FName PublishedDrop(TEXT("Lom.Inventory.PublishedDrop"));
}

// Sets default values for this component's properties
ULomQuickBarComponent::ULomQuickBarComponent()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
	Slots.AddDefaulted(SlotsCount);
	// ...
}


// Called when the game starts
void ULomQuickBarComponent::BeginPlay()
{
	Super::BeginPlay();

	ULomInventoryManagerComponent* inventory = GetOwner()->GetComponentByClass<ULomInventoryManagerComponent>();
	if (inventory)
	{
		//UE_LOG(LogTemp, Error, TEXT("inventory manager"));

		inventory->OnInventoryItemRemoved.AddUniqueDynamic(this, &ULomQuickBarComponent::OnInventoryItemRemoved);
	}

	// ...
	
}

void ULomQuickBarComponent::OnInventoryItemRemoved(ULomInventoryItemInstance* InventoryItemInstance)
{
	// A normal inventory removal holds the inventory lock. A committed exchange already updated Slots.
	RemoveFromSlotInternal(InventoryItemInstance);
}

void ULomQuickBarComponent::OnRep_SlotsChanged(const TArray<ULomInventoryItemInstance*>& OldItems)
{
	for (ULomInventoryItemInstance* OldInventoryItemInstance : OldItems)
	{
		if (OldInventoryItemInstance && !Slots.Contains(OldInventoryItemInstance))
		{
			//UE_LOG(LogTemp, Error, TEXT("unequipped  %s"), *equippedItem->GetName());

			NotifySlotEmpty.Broadcast(OldInventoryItemInstance, OldItems.Find(OldInventoryItemInstance));
			UE_LOG(LogTemp, Error, TEXT("item removed: index == %i"), OldItems.Find(OldInventoryItemInstance));

		}
	}
	for (ULomInventoryItemInstance* inventoryItemInstance : Slots)
	{
		if (inventoryItemInstance && !OldItems.Contains(inventoryItemInstance))
		{
		
			NotifySlotAdded.Broadcast(inventoryItemInstance, Slots.Find(inventoryItemInstance));
			UE_LOG(LogTemp, Error, TEXT("item added: index == %i"), Slots.Find(inventoryItemInstance));


		}
	}
	
}

void ULomQuickBarComponent::OnRep_CurrentSlotIndex(int32 OldIndex)
{
	// Slots may replicate in a later bunch, so the item can still be null here.
	OnActiveSlotChanged.Broadcast(OldIndex, currentSlotIndex, GetItemFromSlot(currentSlotIndex));
}

// Called every frame
void ULomQuickBarComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...
}

void ULomQuickBarComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ThisClass, currentSlotIndex);
	DOREPLIFETIME(ThisClass, Slots);
}

void ULomQuickBarComponent::NextItem()
{
	
}

void ULomQuickBarComponent::PreviousItem()
{
}

bool ULomQuickBarComponent::CanMutateSlots() const
{
	const AActor* Owner = GetOwner();
	if (bSlotMutationInProgress || (Owner && (!IsValid(Owner) || !Owner->HasAuthority())))
	{
		return false;
	}
	const ULomInventoryManagerComponent* Inventory = Owner ? Owner->FindComponentByClass<ULomInventoryManagerComponent>() : nullptr;
	return !Inventory || !Inventory->bMutationInProgress;
}

int32 ULomQuickBarComponent::AddItemToSlot(ULomInventoryItemInstance* InventoryItemInstance)
{
	return AddItemToSlotByIndex(InventoryItemInstance, Slots.Find(nullptr));
}

int32 ULomQuickBarComponent::AddItemToSlotByIndex(ULomInventoryItemInstance* InventoryItemInstance, int32 Index)
{
	if (!CanMutateSlots() || !Slots.IsValidIndex(Index) || Slots[Index] || !IsValid(InventoryItemInstance) ||
		Slots.Contains(InventoryItemInstance))
	{
		return INDEX_NONE;
	}
	TGuardValue<bool> Guard(bSlotMutationInProgress, true);
	Slots[Index] = InventoryItemInstance;
	NotifySlotAdded.Broadcast(InventoryItemInstance, Index);
	return Index;
}

void ULomQuickBarComponent::RemoveFromSlot(ULomInventoryItemInstance* InventoryItemInstance)
{
	if (CanMutateSlots())
	{
		RemoveFromSlotInternal(InventoryItemInstance);
	}
}

void ULomQuickBarComponent::RemoveFromSlotInternal(ULomInventoryItemInstance* Item)
{
	const int32 Index = Item ? Slots.Find(Item) : INDEX_NONE;
	if (Index != INDEX_NONE)
	{
		TGuardValue<bool> Guard(bSlotMutationInProgress, true);
		Slots[Index] = nullptr;
		NotifySlotEmpty.Broadcast(Item, Index);
	}
}

ULomEquipmentItemInstance* ULomQuickBarComponent::ActivateSlotByIndex(int32 Index)
{
	if (!IsValid(GetOwner()) || !CanMutateSlots())
	{
		return nullptr;
	}
	TGuardValue<bool> Guard(bSlotMutationInProgress, true);
	ULomEquipmentManagerComponent* equipmentManager = GetOwner()->GetComponentByClass<ULomEquipmentManagerComponent>();
	if (equipmentManager && Slots.IsValidIndex(Index) && Slots[Index])
	{
		if (Slots.IsValidIndex(currentSlotIndex))
		{
			equipmentManager->UnEquipItem(Slots[currentSlotIndex]);

		}
		const int32 oldIndex = currentSlotIndex;
		currentSlotIndex = Index;
		ULomEquipmentItemInstance* equipped = equipmentManager->EquipItem(Slots[Index]);
		if (oldIndex != Index)
		{
			OnActiveSlotChanged.Broadcast(oldIndex, Index, Slots[Index]);
		}
		return equipped;
	}
	return nullptr;
}

void ULomQuickBarComponent::DeactivateActiveSlot()
{
	if (!IsValid(GetOwner()) || !CanMutateSlots())
	{
		return;
	}
	TGuardValue<bool> Guard(bSlotMutationInProgress, true);
	ULomEquipmentManagerComponent* equipmentManager = GetOwner()->GetComponentByClass<ULomEquipmentManagerComponent>();
	if (equipmentManager && Slots.IsValidIndex(currentSlotIndex) && Slots[currentSlotIndex])
	{	

			equipmentManager->UnEquipItem(Slots[currentSlotIndex]);	
			Slots[currentSlotIndex] = nullptr;
	}
	
}

void ULomQuickBarComponent::DropItemFromActiveSlot()
{
	if (!IsValid(GetOwner()) || !CanMutateSlots())
	{
		return;
	}
	ULomInventoryManagerComponent* inventory = GetOwner()->GetComponentByClass<ULomInventoryManagerComponent>();
	if (inventory && Slots.IsValidIndex(currentSlotIndex) && Slots[currentSlotIndex])
	{
		inventory->RemoveItemByInstance(Slots[currentSlotIndex]);		
	}
}

ULomInventoryItemInstance* ULomQuickBarComponent::GetItemFromActiveSlot()
{
	//ULomEquipmentManagerComponent* equipmentManager = GetOwner()->GetComponentByClass<ULomEquipmentManagerComponent>();
	if (Slots.IsValidIndex(currentSlotIndex) && Slots[currentSlotIndex])
	{
		return Slots[currentSlotIndex];	
		
	}
	return nullptr;
}

ULomInventoryItemInstance* ULomQuickBarComponent::GetItemFromSlot(int32 Index)
{
	if (Slots.IsValidIndex(Index) && Slots[Index])
	{
		return Slots[Index];

	}
	
	return nullptr;
}

int32 ULomQuickBarComponent::GetCurrentSlotIndex()
{
	return currentSlotIndex;
}

bool ULomQuickBarComponent::CanUseWorldItem(const AActor* Actor) const
{
	const AActor* Owner = GetOwner();
	return IsValid(Owner) && Owner->HasAuthority() && !Owner->IsActorBeingDestroyed() && Owner->GetNetMode() != NM_Client &&
		IsValid(Actor) && Actor->HasAuthority() && !Actor->IsActorBeingDestroyed() && Actor->GetWorld() == Owner->GetWorld() &&
		Actor != Owner && !Owner->IsOwnedBy(Actor) && !Actor->IsA<APawn>() && !Actor->IsA<AController>() &&
		!Actor->IsA<APlayerState>() && !Actor->ActorHasTag(LomQuickBar::Claimed);
}

ULomInventoryManagerComponent* ULomQuickBarComponent::CheckPickup(AActor* Pickup, int32 Index, int32& OutEntryIndex) const
{
	OutEntryIndex = INDEX_NONE;
	if (!CanUseWorldItem(Pickup) || bSlotMutationInProgress || !Slots.IsValidIndex(Index))
	{
		return nullptr;
	}
	ULomInventoryManagerComponent* Inventory = GetOwner()->FindComponentByClass<ULomInventoryManagerComponent>();
	if (!IsValid(Inventory) || Inventory->bMutationInProgress)
	{
		return nullptr;
	}

	if (ULomInventoryItemInstance* Old = Slots[Index])
	{
		// Jelly spawns one world item per drop. Never silently consume a whole stack or an ambiguous slot.
		if (!IsValid(Old) || Old->Amount != 1 || Slots.Find(Old) != Index || Slots.FindLast(Old) != Index)
		{
			return nullptr;
		}
		OutEntryIndex = Inventory->FindUniqueEntry(Old);
		if (OutEntryIndex == INDEX_NONE)
		{
			return nullptr;
		}
	}
	const int32 RequiredEntries = Inventory->ItemsList.Num() + (OutEntryIndex == INDEX_NONE ? 1 : 0);
	return RequiredEntries <= Inventory->slotsLimit ? Inventory : nullptr;
}

ULomInventoryItemInstance* ULomQuickBarComponent::PreparePickup(AActor* Pickup,
	TSubclassOf<ULomInventoryItemDefinition> ItemDefinition, int32 Index, ULomInventoryItemInstance*& OutExpectedOld)
{
	OutExpectedOld = nullptr;
	int32 EntryIndex;
	ULomInventoryManagerComponent* Inventory = CheckPickup(Pickup, Index, EntryIndex);
	if (!Inventory || !ItemDefinition)
	{
		return nullptr;
	}

	TGuardValue<bool> Guard(Inventory->bMutationInProgress, true);
	ULomInventoryItemInstance* Prepared = Inventory->CreateItemInstance(ItemDefinition, 1);
	if (!IsValid(Prepared) || !CanUseWorldItem(Pickup))
	{
		return nullptr;
	}
	OutExpectedOld = Slots[Index];
	PendingPickup = {Pickup, Prepared, OutExpectedOld, Index};
	return Prepared;
}

bool ULomQuickBarComponent::CommitPickup(AActor* Pickup, int32 Index, ULomInventoryItemInstance* ExpectedOld,
	ULomInventoryItemInstance* Prepared, AActor* DroppedActor)
{
	const bool bTemporaryDrop = DroppedActor != Pickup && DroppedActor != PendingPickup.Source.Get() &&
		CanUseWorldItem(DroppedActor) && !DroppedActor->ActorHasTag(LomQuickBar::PublishedDrop);
	const bool bMatchesPreparation = IsValid(Prepared) && Prepared == PendingPickup.Prepared.Get();
	const bool bMatchesSource = Pickup == PendingPickup.Source.Get() && Index == PendingPickup.Index &&
		!PendingPickup.ExpectedOld.IsStale() && ExpectedOld == PendingPickup.ExpectedOld.Get();
	if (bMatchesPreparation)
	{
		PendingPickup = {};
	}

	// Spawn, construction scripts and stack copy can all run game code. Recheck everything before the first write.
	int32 EntryIndex;
	ULomInventoryManagerComponent* Inventory = CheckPickup(Pickup, Index, EntryIndex);
	if (!Inventory || !bMatchesPreparation || !bMatchesSource || Slots[Index] != ExpectedOld ||
		(ExpectedOld ? !bTemporaryDrop : DroppedActor != nullptr) ||
		Prepared->GetOuter() != GetOwner() || Prepared->Amount != 1 || !Prepared->GetItemDefinition() ||
		Slots.Contains(Prepared) || Inventory->ItemsList.ContainsByPredicate(
			[Prepared](const FInventoryItemsList& Entry) { return Entry.Instance == Prepared; }))
	{
		if (bTemporaryDrop)
		{
			DroppedActor->Destroy();
		}
		return false;
	}

	// Keep the claim until the ability finishes applying the effect and destroys the source actor.
	Pickup->Tags.AddUnique(LomQuickBar::Claimed);
	PublishExchange(*Inventory, EntryIndex, Index, ExpectedOld, Prepared, DroppedActor);
	return true;
}

bool ULomQuickBarComponent::CommitDrop(ULomInventoryItemInstance* Item, AActor* DroppedActor)
{
	if (!CanUseWorldItem(DroppedActor) || DroppedActor == PendingPickup.Source.Get() ||
		DroppedActor->ActorHasTag(LomQuickBar::PublishedDrop))
	{
		return false;
	}

	ULomInventoryManagerComponent* Inventory = GetOwner()->FindComponentByClass<ULomInventoryManagerComponent>();
	const int32 EntryIndex = IsValid(Inventory) && IsValid(Item) ? Inventory->FindUniqueEntry(Item) : INDEX_NONE;
	const int32 SlotIndex = Slots.Find(Item);
	// Death can also drop an item that is in the inventory but has no QuickBar slot.
	if (EntryIndex == INDEX_NONE || Item->Amount != 1 || bSlotMutationInProgress ||
		Inventory->bMutationInProgress || Slots.FindLast(Item) != SlotIndex)
	{
		DroppedActor->Destroy();
		return false;
	}
	PublishExchange(*Inventory, EntryIndex, SlotIndex, Item, nullptr, DroppedActor);
	return true;
}

void ULomQuickBarComponent::PublishExchange(ULomInventoryManagerComponent& Inventory, int32 EntryIndex, int32 SlotIndex,
	ULomInventoryItemInstance* OldItem, ULomInventoryItemInstance* NewItem, AActor* DroppedActor)
{
	TGuardValue<bool> InventoryGuard(Inventory.bMutationInProgress, true);
	TGuardValue<bool> SlotGuard(bSlotMutationInProgress, true);
	if (DroppedActor)
	{
		DroppedActor->Tags.AddUnique(LomQuickBar::PublishedDrop);
		DroppedActor->Tags.AddUnique(LomQuickBar::Claimed);
	}

	// No fallible operations after this point. Both collections must agree before equipment or UI receives an event.
	if (OldItem)
	{
		Inventory.RemoveReplicatedSubObject(OldItem);
	}
	if (NewItem)
	{
		FInventoryItemsList& Entry = OldItem ? Inventory.ItemsList[EntryIndex] : Inventory.ItemsList.AddDefaulted_GetRef();
		Entry.Instance = NewItem;
		Inventory.AddReplicatedSubObject(NewItem);
	}
	else
	{
		Inventory.ItemsList.RemoveAt(EntryIndex);
	}
	if (SlotIndex != INDEX_NONE)
	{
		Slots[SlotIndex] = NewItem;
	}

	if (OldItem)
	{
		Inventory.OnInventoryItemRemoved.Broadcast(OldItem);
		if (SlotIndex != INDEX_NONE)
		{
			NotifySlotEmpty.Broadcast(OldItem, SlotIndex);
		}
	}
	if (NewItem)
	{
		Inventory.OnInventoryItemAdded.Broadcast(NewItem);
		NotifySlotAdded.Broadcast(NewItem, SlotIndex);
	}
	if (IsValid(DroppedActor))
	{
		DroppedActor->Tags.Remove(LomQuickBar::Claimed);
	}
}



//void ULomQuickBarComponent::NotifyAddedToSlot_Implementation(ULomInventoryItemInstance* InventoryItemInstance, int32 Index)
//{
//	//GetNetMode()
//	FString netMode;
//		switch (GetNetMode())
//		{
//		case ENetMode::NM_Client :
//			netMode = "Client";
//			break;
//		case ENetMode::NM_DedicatedServer:
//			netMode = "DedicatedServer";
//			break;
//		case ENetMode::NM_ListenServer:
//			netMode = "ListenServer";
//			break;
//		case ENetMode::NM_Standalone:
//			netMode = "Standalone";
//			break;
//		default:
//			netMode = "None";
//
//			break;
//		}
//	if(InventoryItemInstance)
//	{
//		UE_LOG(LogTemp, Error, TEXT("NetMode == %s, notifyed added: inventoryItemInstance name ==  %s"),*netMode,*InventoryItemInstance->GetName());
//
//	}
//	else
//	{
//		UE_LOG(LogTemp, Error, TEXT("NetMode == %s,notifyed added: NullPtr"), *netMode);
//
//	}
//
//	NotifySlotAdded.Broadcast(InventoryItemInstance, Index);
//}

