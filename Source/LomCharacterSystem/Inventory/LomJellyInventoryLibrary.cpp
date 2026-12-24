#include "Inventory/LomJellyInventoryLibrary.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "Actor/ActorWithTagStack.h"
#include "Equipment/LomQuickBarComponent.h"
#include "Inventory/LomInventoryItemDefinition.h"
#include "Inventory/LomInventoryItemInstance.h"
#include "UObject/UnrealType.h"

namespace LomJellyInventory
{
	// Drop is a server-only, synchronous Gameplay Event. Only the nested drop of this
	// exact instance can complete a replacement. No pending state escapes the GAS call.
	struct FExchange
	{
		ULomQuickBarComponent* Bar;
		AActorWithTagStack* Source;
		int32 Index;
		ULomInventoryItemInstance* Expected = nullptr;
		ULomInventoryItemInstance* Prepared = nullptr;
		bool bAwaitingDrop = false;
		bool bCommitted = false;
	};

	static thread_local FExchange* ActiveExchange = nullptr;

	static ULomQuickBarComponent* GetBar(AActor* Avatar)
	{
		if (!IsValid(Avatar) || !Avatar->HasAuthority() || Avatar->IsActorBeingDestroyed()
			|| Avatar->GetNetMode() == NM_Client) return nullptr;
		return Avatar->FindComponentByClass<ULomQuickBarComponent>();
	}

	static bool MatchesDefinition(AActorWithTagStack* Actor, UClass* Definition)
	{
		if (!IsValid(Actor) || !IsValid(Definition) || Actor->IsActorBeingDestroyed()) return false;
		const FClassProperty* Field = FindFProperty<FClassProperty>(Actor->GetClass(), TEXT("InventoryItemDef"));
		return Field && Field->GetObjectPropertyValue_InContainer(Actor) == Definition;
	}

	static bool IsAddable(UClass* Definition)
	{
		for (const ULomInventoryItemFragment* Data : Definition->GetDefaultObject<ULomInventoryItemDefinition>()->Fragments)
		{
			if (!IsValid(Data) || Data->GetClass()->GetFName() != TEXT("B_J_SpecificData_C")) continue;
			const FBoolProperty* Flag = FindFProperty<FBoolProperty>(Data->GetClass(), TEXT("IsAddable"));
			return Flag && Flag->GetPropertyValue_InContainer(Data);
		}
		return false;
	}

	static const TArray<FGameplayTag>& InstanceTags()
	{
		// Same fields as B_Pickupable.SetInventoryItemInstance and CopyStacksFromInstance.
		static const TArray<FGameplayTag> Tags = {
			FGameplayTag::RequestGameplayTag(TEXT("Jelly.Items.Ammo")),
			FGameplayTag::RequestGameplayTag(TEXT("Jelly.Items.CooldownEnd")),
			FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Human")),
			FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Mammal")),
			FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Bird")),
			FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Plant")),
			FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Unknown"))
		};
		return Tags;
	}

	static bool CopiedInstance(AActorWithTagStack* Dropped, ULomInventoryItemInstance* Item)
	{
		if (!IsValid(Item) || !MatchesDefinition(Dropped, Item->GetItemDefinition())) return false;
		// Zero charges and a missing tag have different meanings on the next pickup.
		const FGameplayTag Ammo = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Items.Ammo"));
		if (Item->ContainsTagStack(Ammo) && !Dropped->ContainsTagStack(Ammo)) return false;
		for (const FGameplayTag Tag : InstanceTags())
		{
			if (Dropped->GetTagStackCount(Tag) != Item->GetTagStackCount(Tag)) return false;
		}
		return true;
	}
}

bool ULomJellyInventoryLibrary::TryPickupItem(AActor* Avatar, AActorWithTagStack* Pickup,
	TSubclassOf<ULomInventoryItemDefinition> Definition, float Slot)
{
	using namespace LomJellyInventory;
	ULomQuickBarComponent* Bar = GetBar(Avatar);
	if (!IsValid(Bar) || ActiveExchange || !FMath::IsFinite(Slot) || Slot < 0.f || Slot >= float(MAX_int32)
		|| Slot != FMath::TruncToFloat(Slot) || !MatchesDefinition(Pickup, Definition) || !IsAddable(Definition))
	{
		return false;
	}
	FExchange Exchange{Bar, Pickup, static_cast<int32>(Slot)};
	TGuardValue<FExchange*> Guard(ActiveExchange, &Exchange);
	Exchange.Prepared = Bar->PreparePickup(Pickup, Definition, Exchange.Index, Exchange.Expected);
	if (!IsValid(Exchange.Prepared) || !MatchesDefinition(Pickup, Definition)) return false;

	const FGameplayTag Ammo = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Items.Ammo"));
	for (const FGameplayTag Tag : InstanceTags())
	{
		if (!Pickup->ContainsTagStack(Tag)) continue;
		const int32 Value = Pickup->GetTagStackCount(Tag);
		// A fresh world pickup uses -1 for unspecified ammo. Keep fragment defaults then.
		if (Tag == Ammo && Value == -1) continue;
		Exchange.Prepared->OverrideTagStack(Tag, Value);
	}
	if (!Exchange.Expected)
	{
		return Bar->CommitPickup(Pickup, Exchange.Index, nullptr, Exchange.Prepared, nullptr);
	}

	FGameplayEventData Event;
	Event.EventTag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Events.Item.Drop"));
	Event.OptionalObject = Exchange.Expected;
	Exchange.bAwaitingDrop = true;
	UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(Avatar, Event.EventTag, Event);
	return Exchange.bCommitted;
}

bool ULomJellyInventoryLibrary::TryCommitDrop(AActor* Avatar, ULomInventoryItemInstance* Instance, AActorWithTagStack* Dropped)
{
	using namespace LomJellyInventory;
	ULomQuickBarComponent* Bar = GetBar(Avatar);
	FExchange* Exchange = ActiveExchange;
	if (!IsValid(Dropped) || !Dropped->HasAuthority() || Dropped->GetNetMode() == NM_Client ||
		Dropped == Avatar || (Exchange && Dropped == Exchange->Source) ||
		Dropped->ActorHasTag(TEXT("Lom.Inventory.PublishedDrop"))) return false;

	if (!IsValid(Bar) || !CopiedInstance(Dropped, Instance) ||
		(Exchange && (!Exchange->bAwaitingDrop || Exchange->Bar != Bar || Exchange->Expected != Instance
			|| !IsValid(Exchange->Prepared) || !MatchesDefinition(Exchange->Source, Exchange->Prepared->GetItemDefinition()))))
	{
		Dropped->Destroy();
		return false;
	}
	if (!Exchange) return Bar->CommitDrop(Instance, Dropped);
	Exchange->bAwaitingDrop = false;
	Exchange->bCommitted = Bar->CommitPickup(Exchange->Source, Exchange->Index, Instance, Exchange->Prepared, Dropped);
	return Exchange->bCommitted;
}
