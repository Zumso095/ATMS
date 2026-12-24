#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Equipment/LomEquipmentItemDefinition.h"
#include "Equipment/LomEquipmentItemInstance.h"
#include "Equipment/LomEquipmentManagerComponent.h"
#include "GameFramework/Character.h"
#include "Inventory/LomInventoryItemInstance.h"
#include "Misc/ScopeExit.h"
#include "Equipment/LomQuickBarComponent.h"
#include "Inventory/LomInventoryManagerComponent.h"
#include "Tests/LomInventoryTestListener.h"
#include "GameFramework/Pawn.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomEquipmentSocketTest,
	"Lom.Equipment.SocketAndPresets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomEquipmentSocketTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};

	ACharacter* Owner = World->SpawnActor<ACharacter>();
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr,
		TEXT("/Game/Allien/Mesh/SKM_Alien.SKM_Alien"));
	if (!TestNotNull(TEXT("Equipment owner"), Owner) || !TestNotNull(TEXT("Test skeletal mesh"), Mesh))
	{
		return false;
	}
	USkeletalMeshComponent* Component = Owner->GetMesh();
	Component->SetSkeletalMeshAsset(Mesh);
	const FName Socket = Component->GetBoneName(0);
	if (!TestTrue(TEXT("Test bone is an attachment point"), !Socket.IsNone() && Component->DoesSocketExist(Socket)))
	{
		return false;
	}

	ULomEquipmentManagerComponent* Manager = NewObject<ULomEquipmentManagerComponent>(Owner);
	ULomEquipmentItemInstance* Item = NewObject<ULomEquipmentItemInstance>(Owner);
	Item->InventoryItemInstance = NewObject<ULomInventoryItemInstance>(Owner);
	Item->ItemType = FGameplayTag::RequestGameplayTag(TEXT("UI.Anchor.Crosshair"));
	Manager->EquippedItems.Add(nullptr);
	Manager->EquippedItems.Add(Item);
	TestTrue(TEXT("Slot lookup skips missing entries"), Manager->GetEquipmentFromSlot(Item->ItemType) == Item);
	TestTrue(TEXT("Instance lookup skips missing entries"),
		Manager->FindEquipmentItemInstance(Item->InventoryItemInstance) == Item);
	Manager->ChangeSocket(nullptr, Socket, FTransform::Identity, 0);
	Item->SpawnedActors.Add(nullptr);
	Manager->ChangeSocket(Item, Socket, FTransform::Identity, -1);
	Manager->ChangeSocket(Item, Socket, FTransform::Identity, 1);
	Manager->ChangeSocket(Item, Socket, FTransform::Identity, 0);
	TestEqual(TEXT("Invalid socket changes preserve the array"), Item->SpawnedActors.Num(), 1);
	TestNull(TEXT("Missing actor remains empty"), Item->SpawnedActors[0]);

	ULomEquipmentItemDefinition* Definition = NewObject<ULomEquipmentItemDefinition>();
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FLomEquipmentActorPresetToSpawn& Preset = Definition->ActorsToSpawn.AddDefaulted_GetRef();
		Preset.ActorClass = ASkeletalMeshActor::StaticClass();
		Preset.SocketToAttach = Socket;
		Preset.Offset = FTransform(FVector(10.0 * (Index + 1), 0.0, 0.0));
	}
	const FTransform Override(FVector(0.0, 30.0, 0.0));
	for (bool bWithParams : {false, true})
	{
		ULomEquipmentItemInstance* Equipment = NewObject<ULomEquipmentItemInstance>(Owner);
		if (bWithParams)
		{
			Equipment->SpawnActorWithParams(Definition, Owner, Override);
		}
		else
		{
			Equipment->SpawnActor(Definition, Owner);
		}
		if (TestEqual(TEXT("Both presets spawned"), Equipment->SpawnedActors.Num(), 2))
		{
			for (int32 Index = 0; Index < 2; ++Index)
			{
				AActor* Actor = Equipment->SpawnedActors[Index];
				if (TestNotNull(TEXT("Spawned actor"), Actor))
				{
					USceneComponent* Root = Actor->GetRootComponent();
					TestTrue(TEXT("Attached to mesh and not reattached to capsule"), Root->GetAttachParent() == Component);
					TestEqual(TEXT("Attachment socket"), Root->GetAttachSocketName(), Socket);
					const FTransform& Expected = bWithParams ? Override : Definition->ActorsToSpawn[Index].Offset;
					TestTrue(TEXT("Correct relative offset"), Root->GetRelativeTransform().Equals(Expected));
				}
			}
		}
		Equipment->RemoveActors();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomEquipmentRemovalReentrancyTest,
	"Lom.Equipment.UnEquipItem.Reentrancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomEquipmentRemovalReentrancyTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	APawn* Pawn = World->SpawnActor<APawn>();
	ULomEquipmentManagerComponent* Manager = NewObject<ULomEquipmentManagerComponent>(Pawn);
	Pawn->AddInstanceComponent(Manager);
	Manager->RegisterComponent();
	ULomInventoryItemInstance* Item = NewObject<ULomInventoryItemInstance>(Pawn);
	ULomInventoryItemInstance* Other = NewObject<ULomInventoryItemInstance>(Pawn);
	Other->SetItemDefinition(ULomInventoryItemDefinition::StaticClass());
	const FGameplayTag Slot = FGameplayTag::RequestGameplayTag(TEXT("UI.Anchor.Crosshair"));
	const FGameplayTag OtherSlot = FGameplayTag::RequestGameplayTag(TEXT("UI.Anchor.BulletsTab"));
	auto AttachEntry = [&](ULomInventoryItemInstance* Source, FGameplayTag Tag)
	{
		ULomEquipmentItemInstance* Entry = NewObject<ULomEquipmentItemInstance>(Pawn);
		Entry->InventoryItemInstance = Source;
		Entry->ItemType = Tag;
		Manager->EquippedItems.Add(Entry);
		return Entry;
	};

	Manager->EquippedItems.Add(nullptr);
	ULomEquipmentItemInstance* First = AttachEntry(Item, Slot);
	ULomEquipmentItemInstance* Second = AttachEntry(Item, FGameplayTag());
	ULomEquipmentItemInstance* Neighbor = AttachEntry(Other, OtherSlot);
	ULomEquipmentItemInstance* Last = AttachEntry(Item, FGameplayTag());
	ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
	TArray<ULomEquipmentItemInstance*> Events;
	Listener->OnUnequip = [&](ULomEquipmentItemInstance* Entry, ULomInventoryItemInstance* Source)
	{
		Events.Add(Entry);
		TestTrue(TEXT("Notification precedes erasure"), Manager->EquippedItems.Contains(Entry));
		if (Events.Num() == 1)
		{
			Manager->UnEquipItem(Source);
			Manager->UnEquipItemFromSlot(Slot);
			Manager->EquipItemToSlot(Slot, Other);
			TestTrue(TEXT("Reentrant replacement leaves current entry intact"), Manager->GetEquipmentFromSlot(Slot) == First);
		}
	};
	Manager->OnItemUnequipped.AddDynamic(Listener, &ULomInventoryTestListener::Unequipped);
	TestNull(TEXT("An item without an equipment fragment cannot replace a slot"), Manager->EquipItemToSlot(Slot, Other));
	TestTrue(TEXT("Invalid replacement preserves the equipped item"), Manager->GetEquipmentFromSlot(Slot) == First);
	TestEqual(TEXT("Invalid replacement sends no unequip event"), Events.Num(), 0);
	Manager->UnEquipItem(Item);
	Manager->UnEquipItem(Item);
	TestTrue(TEXT("Adjacent and separated entries removed once"),
		Events.Num() == 3 && Events[0] == First && Events[1] == Second && Events[2] == Last);
	TestNull(TEXT("No equipment for cleared item"), Manager->FindEquipmentItemInstance(Item));
	TestTrue(TEXT("Other slot preserved"), Manager->GetEquipmentFromSlot(OtherSlot) == Neighbor);

	// Removing an earlier slot in a nested callback shifts the outer entry's index.
	ULomEquipmentItemInstance* NewEntry = AttachEntry(Item, Slot);
	Listener->OnUnequip = [&](ULomEquipmentItemInstance* Entry, ULomInventoryItemInstance*)
	{
		Events.Add(Entry);
		if (Entry == NewEntry && Events.Num() == 4)
		{
			Manager->UnEquipItemFromSlot(Slot);
			Manager->UnEquipItemFromSlot(OtherSlot);
		}
	};
	Manager->UnEquipItemFromSlot(Slot);
	Manager->UnEquipItemFromSlot(Slot);
	TestTrue(TEXT("Independent slot removed during callback"),
		Events.Num() == 5 && Events[3] == NewEntry && Events[4] == Neighbor);
	TestNull(TEXT("Moved entry removed by identity"), Manager->GetEquipmentFromSlot(Slot));
	TestNull(TEXT("Independent slot now empty"), Manager->GetEquipmentFromSlot(OtherSlot));
	Manager->OnItemUnequipped.RemoveDynamic(Listener, &ULomInventoryTestListener::Unequipped);
	AttachEntry(Item, Slot);
	Manager->UnEquipItem(Item);
	TestNull(TEXT("Item guard released"), Manager->GetEquipmentFromSlot(Slot));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomInventoryEquipmentClearTest,
	"Lom.Inventory.ClearWithEquipment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomInventoryEquipmentClearTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	APawn* Pawn = World->SpawnActor<APawn>();
	ULomInventoryManagerComponent* Inventory = NewObject<ULomInventoryManagerComponent>(Pawn);
	ULomQuickBarComponent* Bar = NewObject<ULomQuickBarComponent>(Pawn);
	ULomEquipmentManagerComponent* Manager = NewObject<ULomEquipmentManagerComponent>(Pawn);
	Pawn->AddInstanceComponent(Inventory);
	Pawn->AddInstanceComponent(Bar);
	Pawn->AddInstanceComponent(Manager);
	Inventory->RegisterComponent();
	Bar->RegisterComponent();
	Manager->RegisterComponent();

	// This isolated world does not run BeginPlay. Bind the production handlers explicitly.
	for (UObject* Receiver : {static_cast<UObject*>(Bar), static_cast<UObject*>(Manager)})
	{
		FScriptDelegate Delegate;
		Delegate.BindUFunction(Receiver, TEXT("OnInventoryItemRemoved"));
		Inventory->OnInventoryItemRemoved.AddUnique(Delegate);
	}

	ULomInventoryItemInstance* Item = NewObject<ULomInventoryItemInstance>(Pawn);
	Item->Amount = 1;
	TestTrue(TEXT("Inventory contains the test item"), Inventory->AddItemInstance(Item, false) == Item);
	TestEqual(TEXT("QuickBar slot populated"), Bar->AddItemToSlotByIndex(Item, 2), 2);
	ULomEquipmentItemInstance* Equipment = NewObject<ULomEquipmentItemInstance>(Pawn);
	Equipment->InventoryItemInstance = Item;
	AActor* Spawned = World->SpawnActor<AActor>();
	TestNotNull(TEXT("Equipment actor spawned"), Spawned);
	Equipment->SpawnedActors.Add(Spawned);
	Manager->EquippedItems.Add(Equipment);

	ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
	int32 Calls = 0;
	Listener->OnUnequip = [&](ULomEquipmentItemInstance* Entry, ULomInventoryItemInstance* Source)
	{
		++Calls;
		TestTrue(TEXT("Equipment linked to removed item"), Entry == Equipment && Source == Item);
		if (Calls == 1)
		{
			Inventory->RemoveAllItems();
			Manager->UnEquipItem(Source);
		}
	};
	Manager->OnItemUnequipped.AddDynamic(Listener, &ULomInventoryTestListener::Unequipped);
	Inventory->RemoveAllItems();
	Inventory->RemoveAllItems();
	Manager->OnItemUnequipped.RemoveDynamic(Listener, &ULomInventoryTestListener::Unequipped);
	TestEqual(TEXT("Inventory cleared"), Inventory->GetInventoryItemsAmount(), 0);
	TestNull(TEXT("QuickBar cleared"), Bar->GetItemFromSlot(2));
	TestEqual(TEXT("Equipment cleared"), Manager->EquippedItems.Num(), 0);
	TestEqual(TEXT("Only one unequip event"), Calls, 1);
	TestTrue(TEXT("Equipment actor destroyed"), !IsValid(Spawned) || Spawned->IsActorBeingDestroyed());
	return true;
}

#endif
