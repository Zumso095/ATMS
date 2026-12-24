#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Inventory/LomInventoryItemInstance.h"
#include "Equipment/LomEquipmentItemInstance.h"
#include "LomInventoryTestListener.generated.h"

class UAsyncAction_ListenForGameplayMessage;

// Dynamic inventory delegates require a reflected receiver.
UCLASS(Transient)
class ULomInventoryTestListener : public UObject
{
	GENERATED_BODY()

public:
	TFunction<void(ULomInventoryItemInstance*)> OnReceive;
	TFunction<void(ULomInventoryItemInstance*)> OnRemove;
	TFunction<void(ULomEquipmentItemInstance*, ULomInventoryItemInstance*)> OnUnequip;

	UFUNCTION()
	void Unequipped(ULomEquipmentItemInstance* Equipment, ULomInventoryItemInstance* Item)
	{
		if (OnUnequip)
		{
			OnUnequip(Equipment, Item);
		}
	}

	UFUNCTION()
	void Added(ULomInventoryItemInstance* Item)
	{
		if (OnReceive)
		{
			OnReceive(Item);
		}
	}

	UFUNCTION()
	void CountChanged(ULomInventoryItemInstance* Item, int32 OldValue, int32 NewValue)
	{
		Added(Item);
	}

	UFUNCTION()
	void Removed(ULomInventoryItemInstance* Item)
	{
		if (OnRemove)
		{
			OnRemove(Item);
		}
	}
};

// The Blueprint quest payload has no native UScriptStruct type for RegisterListener<T>.
UCLASS(Transient)
class ULomJellyTestListener : public UObject
{
	GENERATED_BODY()

public:
	TFunction<void(FGameplayTag)> OnQuest;

	UFUNCTION()
	void QuestCompleted(UAsyncAction_ListenForGameplayMessage* Proxy, FGameplayTag Channel)
	{
		if (OnQuest) OnQuest(Channel);
	}
};
