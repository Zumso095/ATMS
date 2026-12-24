#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LomJellyInventoryLibrary.generated.h"

class AActorWithTagStack;
class ULomInventoryItemInstance;
class ULomInventoryItemDefinition;

/** Server bridge for Jelly's synchronous pickup and drop abilities. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomJellyInventoryLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** On Success the ability may apply the new effect and destroy the original pickup. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Jelly|Inventory", meta=(ExpandBoolAsExecs="ReturnValue"))
	static bool TryPickupItem(AActor* Avatar, AActorWithTagStack* Pickup,
		TSubclassOf<ULomInventoryItemDefinition> Definition, float Slot);

	/** Called only for the new actor after SetInventoryItemInstance has copied the instance data. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Jelly|Inventory", meta=(ExpandBoolAsExecs="ReturnValue"))
	static bool TryCommitDrop(AActor* Avatar, ULomInventoryItemInstance* Instance, AActorWithTagStack* Dropped);
};
