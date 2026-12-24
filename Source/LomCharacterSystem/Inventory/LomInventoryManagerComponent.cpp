// Fill out your copyright notice in the Description page of Project Settings.


#include "Inventory/LomInventoryManagerComponent.h"
#include <Net/UnrealNetwork.h>
#include "Engine/ActorChannel.h"

DEFINE_LOG_CATEGORY_STATIC(InventoryLog, All, All)


// Sets default values for this component's properties
ULomInventoryManagerComponent::ULomInventoryManagerComponent()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
	// ...
}


// Called when the game starts
void ULomInventoryManagerComponent::BeginPlay()
{
	Super::BeginPlay();

	// ...
	
}


// Called every frame
void ULomInventoryManagerComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...
}

bool ULomInventoryManagerComponent::ReplicateSubobjects(UActorChannel* Channel, FOutBunch* Bunch, FReplicationFlags* RepFlags)
{
	bool wroteSomething = Super::ReplicateSubobjects(Channel, Bunch, RepFlags);
	for (FInventoryItemsList& inventoryItem : ItemsList)
	{
		if (inventoryItem.Instance)
		{
			wroteSomething |= Channel->ReplicateSubobject(inventoryItem.Instance, *Bunch, *RepFlags);

		}
	}
	return wroteSomething;
}



ULomInventoryItemInstance* ULomInventoryManagerComponent::CreateItemInstance(TSubclassOf<ULomInventoryItemDefinition> ItemDefinition, int32 Count)
{
	// Run fragments before publishing the item. A pickup can still fail or need its original tag stacks restored.
	ULomInventoryItemInstance* Instance = NewObject<ULomInventoryItemInstance>(GetOwner());
	Instance->SetItemDefinition(ItemDefinition);
	Instance->Amount = Count;
	for (ULomInventoryItemFragment* Fragment : GetDefault<ULomInventoryItemDefinition>(ItemDefinition)->Fragments)
	{
		if (IsValid(Fragment))
		{
			Fragment->OnInstanceCreated(Instance);
			if (!IsValid(Instance) || !IsValid(GetOwner()))
			{
				return nullptr;
			}
		}
	}
	return Instance;
}

ULomInventoryItemInstance* ULomInventoryManagerComponent::IncreaseStack(ULomInventoryItemInstance* Item, int32 Count)
{
	if (Item->Amount < 0 || Count <= 0 || Item->Amount > MAX_int32 - Count)
	{
		return nullptr;
	}
	const int32 OldValue = Item->Amount;
	Item->Amount += Count;
	OnInventoryItemCountChanged.Broadcast(Item, OldValue, Item->Amount);
	return Item;
}

ULomInventoryItemInstance* ULomInventoryManagerComponent::AddItemDefinition(TSubclassOf<ULomInventoryItemDefinition> ItemDefinition, int32 Count, bool Stack)
{
	AActor* Owner = GetOwner();
	if (bMutationInProgress || !IsValid(Owner) || !Owner->HasAuthority() || !ItemDefinition || Count <= 0)
	{
		return nullptr;
	}

	TGuardValue<bool> Guard(bMutationInProgress, true);
	if (Stack)
	{
		for (const FInventoryItemsList& Entry : ItemsList)
		{
			ULomInventoryItemInstance* Existing = Entry.Instance;
			if (IsValid(Existing) && Existing->GetItemDefinition() == ItemDefinition)
			{
				return IncreaseStack(Existing, Count);
			}
		}
	}

	if (ItemsList.Num() >= slotsLimit)
	{
		return nullptr;
	}

	int32 PreviousAmount = 0;
	return AddItemInstanceInternal(CreateItemInstance(ItemDefinition, Count), false, PreviousAmount);
}

ULomInventoryItemInstance* ULomInventoryManagerComponent::AddItemInstance(ULomInventoryItemInstance* ItemInstance, bool Stack)
{
	if (bMutationInProgress)
	{
		return nullptr;
	}
	TGuardValue<bool> Guard(bMutationInProgress, true);
	int32 PreviousAmount = 0;
	return AddItemInstanceInternal(ItemInstance, Stack, PreviousAmount);
}

ULomInventoryItemInstance* ULomInventoryManagerComponent::AddItemInstanceInternal(ULomInventoryItemInstance* ItemInstance, bool Stack, int32& PreviousAmount)
{
	AActor* Owner = GetOwner();
	if (!IsValid(Owner) || !Owner->HasAuthority() || !IsValid(ItemInstance) || ItemInstance->Amount <= 0 ||
		ItemsList.ContainsByPredicate([ItemInstance](const FInventoryItemsList& Entry) { return Entry.Instance == ItemInstance; }))
	{
		return nullptr;
	}

	if (Stack)
	{
		for (const FInventoryItemsList& Entry : ItemsList)
		{
			ULomInventoryItemInstance* Existing = Entry.Instance;
			if (IsValid(Existing) && Existing->GetItemDefinition() == ItemInstance->GetItemDefinition())
			{
				PreviousAmount = Existing->Amount;
				return IncreaseStack(Existing, ItemInstance->Amount);
			}
		}
	}

	if (ItemsList.Num() < slotsLimit)
	{
		ItemsList.AddDefaulted_GetRef().Instance = ItemInstance;
		AddReplicatedSubObject(ItemInstance);
		OnInventoryItemAdded.Broadcast(ItemInstance);
		return ItemInstance;
	}

	return nullptr;
}

const TArray<FInventoryItemsList>& ULomInventoryManagerComponent::GetAllItems()
{
	return ItemsList;
}

int32 ULomInventoryManagerComponent::GetInventoryItemsAmount()
{
	return ItemsList.Num();
}

ULomInventoryItemInstance* ULomInventoryManagerComponent::GetInventoryItemInstanceByIndex(int32 Index)
{
	
	if (ItemsList.IsValidIndex(Index))
	{
		
		return ItemsList[Index].Instance;
	}
	return nullptr;
}

bool ULomInventoryManagerComponent::Contain(TSubclassOf<ULomInventoryItemDefinition> ItemDefinition)
{
	for (FInventoryItemsList& itemDef : ItemsList)
	{
		if (itemDef.Instance->GetItemDefinition() == ItemDefinition)
		{
			return true;
		}
	}
	return false;
}

bool ULomInventoryManagerComponent::RemoveItemByDefinition(TSubclassOf<ULomInventoryItemDefinition> ItemDefinition, int32 Count)
{
	if (bMutationInProgress || Count <= 0)
	{
		return false;
	}
	for (const FInventoryItemsList& Entry : ItemsList)
	{
		if (IsValid(Entry.Instance) && Entry.Instance->GetItemDefinition() == ItemDefinition && Entry.Instance->Amount >= Count)
		{
			return RemoveItemByInstance(Entry.Instance, Count);
		}
	}
	return false;
}

bool ULomInventoryManagerComponent::RemoveItemByDefinitionFull(TSubclassOf<ULomInventoryItemDefinition> ItemDefinition)
{
	if (bMutationInProgress)
	{
		return false;
	}
	for (const FInventoryItemsList& Entry : ItemsList)
	{
		if (IsValid(Entry.Instance) && Entry.Instance->GetItemDefinition() == ItemDefinition)
		{
			return RemoveItemByInstanceFull(Entry.Instance);
		}
	}
	return false;
}

bool ULomInventoryManagerComponent::RemoveItemByInstance(ULomInventoryItemInstance* ItemInstance, int32 Count)
{
	if (bMutationInProgress || Count <= 0 || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() ||
		!IsValid(ItemInstance) || ItemInstance->Amount < Count ||
		!ItemsList.ContainsByPredicate([ItemInstance](const FInventoryItemsList& Entry) { return Entry.Instance == ItemInstance; }))
	{
		return false;
	}

	TGuardValue<bool> Guard(bMutationInProgress, true);
	const int32 OldValue = ItemInstance->Amount;
	ItemInstance->Amount -= Count;
	const bool bRemoveEntry = ItemInstance->Amount <= 0;
	OnInventoryItemCountChanged.Broadcast(ItemInstance, OldValue, ItemInstance->Amount);
	return !bRemoveEntry || RemoveItemByInstanceFullInternal(ItemInstance);
}

bool ULomInventoryManagerComponent::RemoveItemByInstanceFull(ULomInventoryItemInstance* ItemInstance)
{
	if (bMutationInProgress || !IsValid(ItemInstance))
	{
		return false;
	}
	TGuardValue<bool> Guard(bMutationInProgress, true);
	return RemoveItemByInstanceFullInternal(ItemInstance);
}

bool ULomInventoryManagerComponent::RemoveItemByInstanceFullInternal(ULomInventoryItemInstance* ItemInstance)
{
	AActor* owner = GetOwner();
	if (!IsValid(owner) || !owner->HasAuthority())
	{
		return false;
	}
	const auto MatchesInstance = [ItemInstance](const FInventoryItemsList& Entry)
	{
		return Entry.Instance == ItemInstance;
	};
	int32 Index = ItemsList.IndexOfByPredicate(MatchesInstance);
	if (Index == INDEX_NONE)
	{
		return false;
	}

	OnInventoryItemRemoved.Broadcast(ItemInstance);
	RemoveReplicatedSubObject(ItemInstance);
	ItemsList.RemoveAt(Index);
	return true;
}

void ULomInventoryManagerComponent::RemoveAllItems()
{
	if (bMutationInProgress || !IsValid(GetOwner()) || !GetOwner()->HasAuthority())
	{
		return;
	}

	TGuardValue<bool> Guard(bMutationInProgress, true);
	const TArray<FInventoryItemsList> Snapshot = ItemsList;
	for (const FInventoryItemsList& Entry : Snapshot)
	{
		if (IsValid(Entry.Instance))
		{
			RemoveItemByInstanceFullInternal(Entry.Instance);
		}
	}
	ItemsList.RemoveAll([](const FInventoryItemsList& Entry) { return !IsValid(Entry.Instance); });
}

ULomInventoryItemInstance* ULomInventoryManagerComponent::FindItemByDefinition(TSubclassOf<ULomInventoryItemDefinition> ItemDefinition,bool &Success )
{
	Success = false;
	for (FInventoryItemsList& itemDef : ItemsList)
	{
		if (itemDef.Instance->GetItemDefinition() == ItemDefinition)
		{
			Success = true;
			return itemDef.Instance;
		}
	}
	return nullptr;
}

int32 ULomInventoryManagerComponent::FindUniqueEntry(ULomInventoryItemInstance* Item) const
{
	int32 Found = INDEX_NONE;
	for (int32 Index = 0; Index < ItemsList.Num(); ++Index)
	{
		if (ItemsList[Index].Instance == Item)
		{
			if (Found != INDEX_NONE)
			{
				return INDEX_NONE;
			}
			Found = Index;
		}
	}
	return Found;
}

ULomInventoryItemInstance* ULomInventoryManagerComponent::TransferInstance(ULomInventoryItemInstance* ItemInstance, ULomInventoryManagerComponent* TargetInventory, bool Stack)
{
	if (!IsValid(ItemInstance) || !IsValid(TargetInventory) || TargetInventory == this ||
		bMutationInProgress || TargetInventory->bMutationInProgress ||
		!IsValid(GetOwner()) || !GetOwner()->HasAuthority() ||
		!IsValid(TargetInventory->GetOwner()) || !TargetInventory->GetOwner()->HasAuthority())
	{
		return nullptr;
	}

	// Older inventories can contain the same pointer twice. Moving one entry would leave a shared instance.
	if (FindUniqueEntry(ItemInstance) == INDEX_NONE)
	{
		return nullptr;
	}

	TGuardValue<bool> SourceGuard(bMutationInProgress, true);
	TGuardValue<bool> TargetGuard(TargetInventory->bMutationInProgress, true);
	int32 PreviousAmount = 0;
	ULomInventoryItemInstance* TransferredItemInstance = TargetInventory->AddItemInstanceInternal(ItemInstance, Stack, PreviousAmount);
	if (!IsValid(TransferredItemInstance))
	{
		return nullptr;
	}

	if (RemoveItemByInstanceFullInternal(ItemInstance))
	{
		return TransferredItemInstance;
	}

	// Undo only this addition. A merge must preserve the receiver's original stack.
	if (TransferredItemInstance == ItemInstance)
	{
		TargetInventory->RemoveItemByInstanceFullInternal(ItemInstance);
	}
	else
	{
		const int32 CurrentAmount = TransferredItemInstance->Amount;
		TransferredItemInstance->Amount = PreviousAmount;
		TargetInventory->OnInventoryItemCountChanged.Broadcast(TransferredItemInstance, CurrentAmount, PreviousAmount);
	}
	return nullptr;
}

int32 ULomInventoryManagerComponent::GetSlotsLimit()
{
	return slotsLimit;
}

void ULomInventoryManagerComponent::SetSlotsLimit(int32 Count)
{
	if (!bMutationInProgress && IsValid(GetOwner()) && GetOwner()->HasAuthority())
	{
		slotsLimit = FMath::Max(0, Count);
	}
}

void ULomInventoryManagerComponent::GetLifetimeReplicatedProps(TArray< FLifetimeProperty >& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ULomInventoryManagerComponent, ItemsList);
}

