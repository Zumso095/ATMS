// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "LomInventoryItemDefinition.generated.h"

class ULomInventoryItemInstance;

/** Which telekinesis implementation may grab a pickup created from this definition. */
UENUM(BlueprintType)
enum class ELomItemTelekinesisMode : uint8
{
	/** Shared server physics: several players can hold the item. Used by loot, carts and gadgets. */
	SharedPhysics = 0 UMETA(DisplayName = "Shared Physics"),
	/** Keep the original telekinesis ability: one holder, the server pulls with a force. */
	Legacy UMETA(DisplayName = "Legacy (old telekinesis)"),
	/** Block both telekinesis abilities without disabling inventory pickup or physics. */
	Disabled UMETA(DisplayName = "Disabled")
};


UCLASS(Blueprintable, EditInlineNew, DefaultToInstanced, Abstract)
class LOMCHARACTERSYSTEM_API ULomInventoryItemFragment : public UObject
{
	GENERATED_BODY()
public:
	virtual void OnInstanceCreated(ULomInventoryItemInstance* ItemInstance) { OnInstanceCreatedEvent(ItemInstance); };

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent)

	void OnInstanceCreatedEvent(ULomInventoryItemInstance* ItemInstance);
};

/**
 * 
 */
UCLASS(Blueprintable, Const, Abstract)
class LOMCHARACTERSYSTEM_API ULomInventoryItemDefinition : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable)
	const ULomInventoryItemFragment* FindFragment(TSubclassOf<ULomInventoryItemFragment> fragment) const;
public:
	/** Applies to all pickups using this ID. Does not change inventory eligibility or mass. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Telekinesis")
	ELomItemTelekinesisMode TelekinesisMode = ELomItemTelekinesisMode::SharedPhysics;

	UPROPERTY(EditAnywhere,Instanced)
	TArray<ULomInventoryItemFragment*> Fragments;

	
};
