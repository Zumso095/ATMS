// Fill out your copyright notice in the Description page of Project Settings.


#include "Equipment/LomEquipmentManagerComponent.h"
#include "Inventory/LomInventoryItemInstance.h"
#include "Inventory/LomInventoryItemDefinition.h"
#include "Inventory/InventoryFragment_EquippableItem.h"
#include "Equipment/LomEquipmentItemDefinition.h"
#include "Vehicle/LomWheeledVehiclePawn.h"
#include "Equipment/LomEquipmentItemInstance.h"
#include "Inventory/LomInventoryManagerComponent.h"
#include <Net/UnrealNetwork.h>
#include "Engine/ActorChannel.h"
#include "Misc/ScopeExit.h"




ULomEquipmentManagerComponent::ULomEquipmentManagerComponent(const FObjectInitializer& ObjectInitializer)
	:Super(ObjectInitializer)
{
	SetIsReplicatedByDefault(true);

}

void ULomEquipmentManagerComponent::GetLifetimeReplicatedProps(TArray< FLifetimeProperty >& OutLifetimeProps) const
{
	DOREPLIFETIME(ThisClass, EquippedItems);
}

void ULomEquipmentManagerComponent::BeginPlay()
{
	Super::BeginPlay();

	ULomInventoryManagerComponent* inventory = GetOwner()->GetComponentByClass<ULomInventoryManagerComponent>();
	if (inventory)
	{
		//UE_LOG(LogTemp, Error, TEXT("inventory manager"));

		inventory->OnInventoryItemRemoved.AddUniqueDynamic(this, &ULomEquipmentManagerComponent::OnInventoryItemRemoved);
	}

}
bool ULomEquipmentManagerComponent::ReplicateSubobjects(UActorChannel* Channel, FOutBunch* Bunch, FReplicationFlags* RepFlags)
{
	bool wroteSomething = Super::ReplicateSubobjects(Channel, Bunch, RepFlags);
	for (ULomEquipmentItemInstance* equippedItem : EquippedItems)
	{
		if (equippedItem)
		{
			wroteSomething |= Channel->ReplicateSubobject(equippedItem, *Bunch, *RepFlags);

		}
	}
	return wroteSomething;
}
void ULomEquipmentManagerComponent::OnRep_EquippedItems(const TArray<ULomEquipmentItemInstance*>& OldItems)
{
	//UE_LOG(LogTemp, Error, TEXT("OnRep Function works"));

	for (ULomEquipmentItemInstance* equippedItem : EquippedItems)
	{
		if (equippedItem && !OldItems.Contains(equippedItem))
		{
			equippedItem->Equipped();
			//UE_LOG(LogTemp, Error, TEXT("equip item %s"),*equippedItem->GetName());

		}
	}
	for (ULomEquipmentItemInstance* equippedItem : OldItems)
	{
		if (equippedItem && !EquippedItems.Contains(equippedItem))
		{
			//UE_LOG(LogTemp, Error, TEXT("unequipped  %s"), *equippedItem->GetName());

			equippedItem->UnEquipped();
		}
	}
}
void ULomEquipmentManagerComponent::OnInventoryItemRemoved(ULomInventoryItemInstance* InventoryItemInstance)
{
//	UE_LOG(LogTemp, Display, TEXT("removing item"));
	UnEquipItem(InventoryItemInstance);
}

namespace
{
	UClass* ResolveEquipmentClass(ULomInventoryItemInstance* Item, ULomInventoryItemDefinition*& OutDefinition)
	{
		if (!IsValid(Item) || !Item->GetItemDefinition())
		{
			return nullptr;
		}
		OutDefinition = GetMutableDefault<ULomInventoryItemDefinition>(Item->GetItemDefinition());
		// InitInstance calls FindFragment, which dereferences each entry up to the first match.
		const UInventoryFragment_EquippableItem* Fragment = nullptr;
		for (const ULomInventoryItemFragment* Entry : OutDefinition->Fragments)
		{
			if (!IsValid(Entry))
			{
				return nullptr;
			}
			Fragment = Cast<UInventoryFragment_EquippableItem>(Entry);
			if (Fragment)
			{
				break;
			}
		}
		if (!Fragment || !Fragment->EquipmentDefinition)
		{
			return nullptr;
		}
		const auto* Equipment = GetDefault<ULomEquipmentItemDefinition>(Fragment->EquipmentDefinition);
		UClass* InstanceClass = Equipment->EquipmentItemInstanceClass.Get();
		return IsValid(InstanceClass) && !InstanceClass->HasAnyClassFlags(CLASS_Abstract) ? InstanceClass : nullptr;
	}
}

ULomEquipmentItemInstance* ULomEquipmentManagerComponent::EquipItem(ULomInventoryItemInstance* InventoryItem)
{
	if (!IsValid(GetOwner()) || !GetOwner()->HasAuthority() || IsUnequippingItem(InventoryItem))
	{
		return nullptr;
	}
	ULomInventoryItemDefinition* Definition = nullptr;
	UClass* InstanceClass = ResolveEquipmentClass(InventoryItem, Definition);
	if (!InstanceClass)
	{
		return nullptr;
	}

	ULomEquipmentItemInstance* Instance = NewObject<ULomEquipmentItemInstance>(GetOwner(), InstanceClass);
	Instance->InitInstance(Definition, InventoryItem);
	AddReplicatedSubObject(Instance);
	EquippedItems.Add(Instance);
	return Instance;
}

ULomEquipmentItemInstance* ULomEquipmentManagerComponent::EquipItemToSlot(FGameplayTag Slot, ULomInventoryItemInstance* InventoryItem)
{
	if (!Slot.IsValid() || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() || IsUnequippingItem(InventoryItem))
	{
		return nullptr;
	}

	// An invalid replacement must not tear down a working item or send an unequip event.
	ULomInventoryItemDefinition* Definition = nullptr;
	UClass* InstanceClass = ResolveEquipmentClass(InventoryItem, Definition);
	if (!InstanceClass)
	{
		return nullptr;
	}
	if (ULomEquipmentItemInstance* Previous = GetEquipmentFromSlot(Slot))
	{
		if (!UnEquipInstanceInternal(Previous) || GetEquipmentFromSlot(Slot) || IsUnequippingItem(InventoryItem))
		{
			return nullptr;
		}
		// The callbacks can also invalidate or redefine the incoming item.
		InstanceClass = ResolveEquipmentClass(InventoryItem, Definition);
		if (!InstanceClass)
		{
			return nullptr;
		}
	}

	ULomEquipmentItemInstance* Instance = NewObject<ULomEquipmentItemInstance>(GetOwner(), InstanceClass);
	Instance->InitInstance(Definition, InventoryItem);
	AddReplicatedSubObject(Instance);
	Instance->ItemType = Slot;
	EquippedItems.Add(Instance);
	return Instance;
}

ULomEquipmentItemInstance* ULomEquipmentManagerComponent::EquipItemWithParams(ULomInventoryItemInstance* InventoryItem, FTransform Transform)
{
	if (!IsValid(GetOwner()) || !GetOwner()->HasAuthority() || IsUnequippingItem(InventoryItem))
	{
		return nullptr;
	}
	ULomInventoryItemDefinition* Definition = nullptr;
	UClass* InstanceClass = ResolveEquipmentClass(InventoryItem, Definition);
	if (!InstanceClass)
	{
		return nullptr;
	}

	ULomEquipmentItemInstance* Instance = NewObject<ULomEquipmentItemInstance>(GetOwner(), InstanceClass);
	Instance->InitInstanceWithParams(Definition, InventoryItem, Transform);
	AddReplicatedSubObject(Instance);
	EquippedItems.Add(Instance);
	return Instance;
}

bool ULomEquipmentManagerComponent::IsUnequippingItem(ULomInventoryItemInstance* Item) const
{
	if (UnequippingItems.Contains(Item))
	{
		return true;
	}
	for (const ULomEquipmentItemInstance* Instance : Deinitializing)
	{
		if (Instance->InventoryItemInstance == Item)
		{
			return true;
		}
	}
	return false;
}

bool ULomEquipmentManagerComponent::UnEquipInstanceInternal(ULomEquipmentItemInstance* Instance)
{
	if (!IsValid(Instance) || Deinitializing.Contains(Instance) || !EquippedItems.Contains(Instance))
	{
		return false;
	}

	// DeInitInstance broadcasts while the entry is still visible. Other slots may change.
	Deinitializing.Add(Instance);
	ON_SCOPE_EXIT { Deinitializing.Remove(Instance); };
	Instance->DeInitInstance();
	RemoveReplicatedSubObject(Instance);
	EquippedItems.Remove(Instance);
	return true;
}

void ULomEquipmentManagerComponent::UnEquipItem(ULomInventoryItemInstance* InventoryItem)
{
	if (!IsValid(GetOwner()) || !GetOwner()->HasAuthority() || !IsValid(InventoryItem) ||
		UnequippingItems.Contains(InventoryItem))
	{
		return;
	}

	UnequippingItems.Add(InventoryItem);
	ON_SCOPE_EXIT { UnequippingItems.Remove(InventoryItem); };
	const TArray<ULomEquipmentItemInstance*> Snapshot = EquippedItems;
	for (ULomEquipmentItemInstance* Instance : Snapshot)
	{
		if (IsValid(Instance) && Instance->InventoryItemInstance == InventoryItem)
		{
			UnEquipInstanceInternal(Instance);
		}
	}
}

void ULomEquipmentManagerComponent::UnEquipItemFromSlot(FGameplayTag Slot)
{
	if (IsValid(GetOwner()) && GetOwner()->HasAuthority())
	{
		UnEquipInstanceInternal(GetEquipmentFromSlot(Slot));
	}
}

TArray<ULomEquipmentItemInstance*>& ULomEquipmentManagerComponent::GetAllEquippedItems()
{
	// TODO: insert return statement here
	return EquippedItems;
}

ULomEquipmentItemInstance* ULomEquipmentManagerComponent::FindEquipmentItemInstance(ULomInventoryItemInstance* InventoryItemInstance)
{
	if (InventoryItemInstance)
	{
		for (int32 index = 0; index < EquippedItems.Num(); index++)
		{
			if (IsValid(EquippedItems[index]) && EquippedItems[index]->InventoryItemInstance == InventoryItemInstance)
			{
				//EquippedItems[index]->DeInitInstance();
				///RemoveReplicatedSubObject(EquippedItems[index]);
				//EquippedItems[index]->ConditionalBeginDestroy(); don't need it because it will be destroyed by garbage collector
				//EquippedItems.RemoveAt(index);
				return EquippedItems[index];
			}
		}

	}
	return nullptr;
}

void ULomEquipmentManagerComponent::ChangeSocket(ULomEquipmentItemInstance* EquipmentInstance, FName SocketName, FTransform Transform, int32 ActorIndex)
{
	if (IsValid(EquipmentInstance))
	{
		EquipmentInstance->ChangeSocket(SocketName, Transform, ActorIndex);
	}
}

ULomEquipmentItemInstance* ULomEquipmentManagerComponent::GetEquipmentFromSlot(FGameplayTag Slot)
{
	if (Slot.IsValid())
	{
		for (int32 index = 0; index < EquippedItems.Num(); index++)
		{
			if (IsValid(EquippedItems[index]) && EquippedItems[index]->ItemType == Slot)
			{
				return EquippedItems[index];
				
			}
		}
	}
	return nullptr;
}


