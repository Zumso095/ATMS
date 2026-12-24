#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Equipment/LomQuickBarComponent.h"
#include "GameFramework/Pawn.h"
#include "Inventory/LomInventoryManagerComponent.h"
#include "Misc/ScopeExit.h"
#include "Tests/LomInventoryTestListener.h"

static ULomInventoryManagerComponent* CreateLomTestInventory(UWorld* World)
{
	APawn* Pawn = World->SpawnActor<APawn>();
	ULomInventoryManagerComponent* Inventory = NewObject<ULomInventoryManagerComponent>(Pawn);
	Pawn->AddInstanceComponent(Inventory);
	Inventory->RegisterComponent();
	return Inventory;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomQuickBarSlotBoundsTest,
	"Lom.Inventory.QuickBarSlotBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomQuickBarSlotBoundsTest::RunTest(const FString& Parameters)
{
	ULomQuickBarComponent* Bar = NewObject<ULomQuickBarComponent>();
	ULomInventoryItemInstance* First = NewObject<ULomInventoryItemInstance>();
	ULomInventoryItemInstance* Last = NewObject<ULomInventoryItemInstance>();

	TestEqual(TEXT("Negative index rejected"), Bar->AddItemToSlotByIndex(First, -1), INDEX_NONE);
	TestEqual(TEXT("Past the last slot rejected"), Bar->AddItemToSlotByIndex(Last, 5), INDEX_NONE);
	TestEqual(TEXT("Null item rejected by automatic placement"), Bar->AddItemToSlot(nullptr), INDEX_NONE);
	TestEqual(TEXT("First slot accepts an item"), Bar->AddItemToSlotByIndex(First, 0), 0);
	TestEqual(TEXT("Last slot accepts an item"), Bar->AddItemToSlotByIndex(Last, 4), 4);
	TestEqual(TEXT("Null item cannot replace an item"), Bar->AddItemToSlotByIndex(nullptr, 0), INDEX_NONE);
	TestEqual(TEXT("Raw placement cannot replace an item"), Bar->AddItemToSlotByIndex(NewObject<ULomInventoryItemInstance>(), 0), INDEX_NONE);
	TestEqual(TEXT("Same instance cannot occupy another slot"), Bar->AddItemToSlot(Last), INDEX_NONE);
	TestTrue(TEXT("First item retained"), Bar->GetItemFromSlot(0) == First);
	TestTrue(TEXT("Last item retained"), Bar->GetItemFromSlot(4) == Last);
	TestNull(TEXT("Middle slot unchanged"), Bar->GetItemFromSlot(2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomInventoryTransferTest,
	"Lom.Inventory.TransferInstance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomInventoryTransferTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	ULomInventoryManagerComponent* Source = CreateLomTestInventory(World);
	ULomInventoryManagerComponent* Target = CreateLomTestInventory(World);
	ULomInventoryItemInstance* Item = NewObject<ULomInventoryItemInstance>(Source->GetOwner());
	Item->Amount = 3;
	ULomInventoryItemInstance* Other = NewObject<ULomInventoryItemInstance>(Target->GetOwner());
	Other->Amount = 1;
	TestNull(TEXT("Invalid instance rejected"), Source->AddItemInstance(nullptr, false));
	TestTrue(TEXT("Source accepts item"), Source->AddItemInstance(Item, false) == Item);
	TestNull(TEXT("Missing target"), Source->TransferInstance(Item, nullptr));
	TestNull(TEXT("Missing item"), Source->TransferInstance(nullptr, Target));
	TestNull(TEXT("Same inventory"), Source->TransferInstance(Item, Source, true));
	TestNull(TEXT("Foreign item"), Source->TransferInstance(Other, Target));
	TestEqual(TEXT("Rejected transfers added nothing"), Target->GetInventoryItemsAmount(), 0);

	TestTrue(TEXT("Target accepts its own item"), Target->AddItemInstance(Other, false) == Other);
	Target->SetSlotsLimit(1);
	TestNull(TEXT("Receiver refuses a new entry"), Source->TransferInstance(Item, Target, false));
	TestEqual(TEXT("Source count unchanged"), Source->GetInventoryItemsAmount(), 1);
	TestTrue(TEXT("Source retains original instance"), Source->GetInventoryItemInstanceByIndex(0) == Item);
	TestEqual(TEXT("Source amount unchanged"), Item->Amount, 3);
	TestEqual(TEXT("Target count unchanged"), Target->GetInventoryItemsAmount(), 1);
	TestTrue(TEXT("Target retains original instance"), Target->GetInventoryItemInstanceByIndex(0) == Other);

	Target->SetSlotsLimit(2);
	TestTrue(TEXT("Accepted transfer returns the item"), Source->TransferInstance(Item, Target, false) == Item);
	TestEqual(TEXT("Source released the item"), Source->GetInventoryItemsAmount(), 0);
	TestTrue(TEXT("Target received the item"), Target->GetInventoryItemInstanceByIndex(1) == Item);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomInventoryDuplicateInstanceTest,
	"Lom.Inventory.DuplicateInstance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomInventoryDuplicateInstanceTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	ULomInventoryManagerComponent* Source = CreateLomTestInventory(World);
	ULomInventoryManagerComponent* Target = CreateLomTestInventory(World);
	const auto Definition = ULomInventoryItemDefinition::StaticClass();
	ULomInventoryItemInstance* First = Source->AddItemDefinition(Definition, 2, false);
	ULomInventoryItemInstance* Item = Source->AddItemDefinition(Definition, 3, false);
	ULomInventoryItemInstance* Existing = Target->AddItemDefinition(Definition, 7, false);
	if (!TestNotNull(TEXT("First stack"), First) || !TestNotNull(TEXT("Second stack"), Item) ||
		!TestNotNull(TEXT("Target stack"), Existing))
	{
		World->DestroyWorld(false);
		return false;
	}

	ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
	int32 Events = 0;
	Listener->OnReceive = [&](ULomInventoryItemInstance*) { ++Events; };
	Listener->OnRemove = [&](ULomInventoryItemInstance*) { ++Events; };
	for (ULomInventoryManagerComponent* Inventory : {Source, Target})
	{
		Inventory->OnInventoryItemAdded.AddDynamic(Listener, &ULomInventoryTestListener::Added);
		Inventory->OnInventoryItemCountChanged.AddDynamic(Listener, &ULomInventoryTestListener::CountChanged);
		Inventory->OnInventoryItemRemoved.AddDynamic(Listener, &ULomInventoryTestListener::Removed);
	}

	TestNull(TEXT("Cannot stack an item onto itself"), Source->AddItemInstance(First, true));
	TestNull(TEXT("Later entry cannot merge into an earlier stack"), Source->AddItemInstance(Item, true));
	TestNull(TEXT("Cannot append the same instance twice"), Source->AddItemInstance(Item, false));
	TestEqual(TEXT("Both original entries retained"), Source->GetInventoryItemsAmount(), 2);

	// Simulate a pre-existing duplicate without going through the guarded add path.
	Source->ItemsList.AddDefaulted_GetRef().Instance = Item;
	TestNull(TEXT("Ambiguous source cannot transfer"), Source->TransferInstance(Item, Target, false));
	TestNull(TEXT("Ambiguous source cannot merge"), Source->TransferInstance(Item, Target, true));
	TestEqual(TEXT("Duplicate source left untouched"), Source->GetInventoryItemsAmount(), 3);
	TestEqual(TEXT("Target gained no entries"), Target->GetInventoryItemsAmount(), 1);

	// A different, unique source entry is already referenced by the receiver.
	Target->ItemsList.AddDefaulted_GetRef().Instance = First;
	TestNull(TEXT("Cannot transfer to a receiver holding this item"), Source->TransferInstance(First, Target, false));
	TestNull(TEXT("Cannot merge if the receiver holds this item"), Source->TransferInstance(First, Target, true));
	TestEqual(TEXT("Unique source entry retained"), Source->GetInventoryItemsAmount(), 3);
	TestEqual(TEXT("Receiver entries retained"), Target->GetInventoryItemsAmount(), 2);
	TestEqual(TEXT("First amount preserved"), First->Amount, 2);
	TestEqual(TEXT("Second amount preserved"), Item->Amount, 3);
	TestEqual(TEXT("Target amount preserved"), Existing->Amount, 7);
	TestEqual(TEXT("Rejected operations are silent"), Events, 0);

	for (ULomInventoryManagerComponent* Inventory : {Source, Target})
	{
		Inventory->OnInventoryItemAdded.RemoveDynamic(Listener, &ULomInventoryTestListener::Added);
		Inventory->OnInventoryItemCountChanged.RemoveDynamic(Listener, &ULomInventoryTestListener::CountChanged);
		Inventory->OnInventoryItemRemoved.RemoveDynamic(Listener, &ULomInventoryTestListener::Removed);
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FLomInventoryReentrantTransferTest,
	"Lom.Inventory.TransferReentrancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FLomInventoryReentrantTransferTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Scenario : {TEXT("TransferAgain"), TEXT("RemoveReceived"), TEXT("RemoveSource")})
	{
		Names.Add(Scenario);
		Commands.Add(Scenario);
	}
}

bool FLomInventoryReentrantTransferTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}

	for (bool bStack : {false, true})
	{
		AddInfo(bStack ? TEXT("Merge into existing stack") : TEXT("Add separate entry"));
		ULomInventoryManagerComponent* Source = CreateLomTestInventory(World);
		ULomInventoryManagerComponent* Target = CreateLomTestInventory(World);
		ULomInventoryManagerComponent* Third = CreateLomTestInventory(World);
		auto AddEntry = [](ULomInventoryManagerComponent* Inventory, int32 Amount)
		{
			ULomInventoryItemInstance* Entry = NewObject<ULomInventoryItemInstance>(Inventory->GetOwner());
			Entry->SetItemDefinition(ULomInventoryItemDefinition::StaticClass());
			Entry->Amount = Amount;
			Inventory->AddItemInstance(Entry, false);
			return Entry;
		};
		ULomInventoryItemInstance* Item = AddEntry(Source, 3);
		ULomInventoryItemInstance* Neighbor = AddEntry(Source, 7);
		ULomInventoryItemInstance* Existing = AddEntry(Target, 2);
		ULomInventoryItemInstance* Expected = bStack ? Existing : Item;

		ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
		FString Events;
		bool bAttempted = false;
		Listener->OnReceive = [&](ULomInventoryItemInstance* Received)
		{
			Events += TEXT("R");
			TestTrue(TEXT("Receiver notified about the correct instance"), Received == Expected);
			if (!bAttempted && Parameters == TEXT("TransferAgain"))
			{
				bAttempted = true;
				TestNull(TEXT("Cannot transfer the same item to a third inventory"),
					Source->TransferInstance(Item, Third, bStack));
			}
			else if (!bAttempted && Parameters == TEXT("RemoveReceived"))
			{
				bAttempted = true;
				TestFalse(TEXT("Receiver cannot remove the incoming item"), Target->RemoveItemByInstanceFull(Received));
			}
		};
		Listener->OnRemove = [&](ULomInventoryItemInstance* Removed)
		{
			Events += TEXT("S");
			TestTrue(TEXT("Source notified about the original item"), Removed == Item);
			TestTrue(TEXT("Source still holds item during notification"), Source->GetInventoryItemInstanceByIndex(0) == Item);
			if (!bAttempted && Parameters == TEXT("RemoveSource"))
			{
				bAttempted = true;
				TestFalse(TEXT("Cannot remove the source item twice"), Source->RemoveItemByInstanceFull(Removed));
			}
		};
		Target->OnInventoryItemAdded.AddDynamic(Listener, &ULomInventoryTestListener::Added);
		Target->OnInventoryItemCountChanged.AddDynamic(Listener, &ULomInventoryTestListener::CountChanged);
		Source->OnInventoryItemRemoved.AddDynamic(Listener, &ULomInventoryTestListener::Removed);

		TestTrue(TEXT("Outer transfer succeeds"), Source->TransferInstance(Item, Target, bStack) == Expected);
		Target->OnInventoryItemAdded.RemoveDynamic(Listener, &ULomInventoryTestListener::Added);
		Target->OnInventoryItemCountChanged.RemoveDynamic(Listener, &ULomInventoryTestListener::CountChanged);
		Source->OnInventoryItemRemoved.RemoveDynamic(Listener, &ULomInventoryTestListener::Removed);
		TestTrue(TEXT("Nested operation attempted"), bAttempted);
		TestEqual(TEXT("Receiver then source, once each"), Events, FString(TEXT("RS")));
		TestEqual(TEXT("Only neighbor remains"), Source->GetInventoryItemsAmount(), 1);
		TestTrue(TEXT("Neighbor preserved"), Source->GetInventoryItemInstanceByIndex(0) == Neighbor);
		TestEqual(TEXT("Neighbor amount unchanged"), Neighbor->Amount, 7);
		TestEqual(TEXT("No second destination"), Third->GetInventoryItemsAmount(), 0);
		TestEqual(TEXT("Receiver entry count"), Target->GetInventoryItemsAmount(), bStack ? 1 : 2);
		TestTrue(TEXT("Original target entry retained"), Target->GetInventoryItemInstanceByIndex(0) == Existing);
		TestTrue(TEXT("Correct transfer destination"), Target->GetInventoryItemInstanceByIndex(bStack ? 0 : 1) == Expected);
		TestEqual(TEXT("Target amount conserved"), Existing->Amount + (bStack ? 0 : Item->Amount), 5);
		TestTrue(TEXT("Both inventories unlocked"), Target->TransferInstance(Expected, Source, false) == Expected);
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomInventoryClearReentrancyTest,
	"Lom.Inventory.RemoveAllItems.Reentrancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomInventoryClearReentrancyTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	ULomInventoryManagerComponent* Inventory = CreateLomTestInventory(World);
	ULomInventoryManagerComponent* Target = CreateLomTestInventory(World);
	TArray<ULomInventoryItemInstance*> Items;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		ULomInventoryItemInstance* Item = NewObject<ULomInventoryItemInstance>(Inventory->GetOwner());
		Item->Amount = 1;
		Items.Add(Item);
		Inventory->AddItemInstance(Item, false);
	}

	ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
	TArray<ULomInventoryItemInstance*> Removed;
	Listener->OnRemove = [&](ULomInventoryItemInstance* Item)
	{
		Removed.Add(Item);
		TestTrue(TEXT("Removal announced before erasing entry"), Inventory->GetInventoryItemInstanceByIndex(0) == Item);
		if (Removed.Num() == 1)
		{
			Inventory->RemoveAllItems();
			TestFalse(TEXT("Cannot remove neighbor"), Inventory->RemoveItemByInstanceFull(Items[1]));
			TestNull(TEXT("Cannot move neighbor"), Inventory->TransferInstance(Items[2], Target));
			TestNull(TEXT("Cannot add during clear"), Inventory->AddItemInstance(NewObject<ULomInventoryItemInstance>(), false));
			TestEqual(TEXT("Nested operations left snapshot intact"), Inventory->GetInventoryItemsAmount(), 4);
		}
	};
	Inventory->OnInventoryItemRemoved.AddDynamic(Listener, &ULomInventoryTestListener::Removed);
	Inventory->RemoveAllItems();
	TestEqual(TEXT("All four entries removed"), Inventory->GetInventoryItemsAmount(), 0);
	TestEqual(TEXT("No transfer escaped"), Target->GetInventoryItemsAmount(), 0);
	TestTrue(TEXT("Exactly one event per item in original order"), Removed == Items);
	Inventory->RemoveAllItems();
	TestEqual(TEXT("Repeated clear is silent"), Removed.Num(), 4);
	Inventory->OnInventoryItemRemoved.RemoveDynamic(Listener, &ULomInventoryTestListener::Removed);
	TestTrue(TEXT("Clear releases add guard"), Inventory->AddItemInstance(Items[0], false) == Items[0]);
	TestTrue(TEXT("Clear releases transfer guard"), Inventory->TransferInstance(Items[0], Target) == Items[0]);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomInventoryRemoveReentrancyTest,
	"Lom.Inventory.RemoveItem.Reentrancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomInventoryRemoveReentrancyTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	ULomInventoryManagerComponent* Inventory = CreateLomTestInventory(World);
	ULomInventoryItemInstance* Item = NewObject<ULomInventoryItemInstance>(Inventory->GetOwner());
	ULomInventoryItemInstance* Neighbor = NewObject<ULomInventoryItemInstance>(Inventory->GetOwner());
	Item->SetItemDefinition(ULomInventoryItemDefinition::StaticClass());
	Neighbor->SetItemDefinition(Item->GetItemDefinition());
	Item->Amount = 2;
	Neighbor->Amount = 4;
	Inventory->AddItemInstance(Item, false);
	Inventory->AddItemInstance(Neighbor, false);

	ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
	FString Events;
	Listener->OnReceive = [&](ULomInventoryItemInstance* Changed)
	{
		Events += TEXT("C");
		if (Events.Len() <= 2)
		{
			Inventory->RemoveAllItems();
			TestFalse(TEXT("Count callback cannot remove entry"), Inventory->RemoveItemByInstanceFull(Changed));
		}
	};
	Listener->OnRemove = [&](ULomInventoryItemInstance* Removed)
	{
		Events += TEXT("R");
		if (Events.Len() == 3)
		{
			Inventory->RemoveAllItems();
			TestFalse(TEXT("Recursive removal by definition rejected"), Inventory->RemoveItemByDefinitionFull(Removed->GetItemDefinition()));
			TestFalse(TEXT("Neighbor count protected"), Inventory->RemoveItemByInstance(Neighbor));
			TestTrue(TEXT("Original item still visible"), Inventory->GetInventoryItemInstanceByIndex(0) == Item);
		}
	};
	Inventory->OnInventoryItemCountChanged.AddDynamic(Listener, &ULomInventoryTestListener::CountChanged);
	Inventory->OnInventoryItemRemoved.AddDynamic(Listener, &ULomInventoryTestListener::Removed);
	for (int32 InvalidCount : {-1, 0, 5})
	{
		TestFalse(TEXT("Invalid count rejected by instance"), Inventory->RemoveItemByInstance(Item, InvalidCount));
		TestFalse(TEXT("Invalid count rejected by definition"), Inventory->RemoveItemByDefinition(Item->GetItemDefinition(), InvalidCount));
	}
	TestTrue(TEXT("Rejected removals are silent"), Events.IsEmpty());
	TestEqual(TEXT("Rejected removals preserve amount"), Item->Amount, 2);
	TestEqual(TEXT("Rejected removals preserve both entries"), Inventory->GetInventoryItemsAmount(), 2);
	TestTrue(TEXT("Partial removal"), Inventory->RemoveItemByDefinition(Item->GetItemDefinition(), 1));
	TestEqual(TEXT("Partial removal leaves one"), Item->Amount, 1);
	TestTrue(TEXT("Final removal after partial removal"), Inventory->RemoveItemByInstance(Item, 1));
	TestEqual(TEXT("Count precedes removal"), Events, FString(TEXT("CCR")));
	TestTrue(TEXT("Only neighbor left"), Inventory->GetInventoryItemsAmount() == 1 && Inventory->GetInventoryItemInstanceByIndex(0) == Neighbor);
	TestEqual(TEXT("Neighbor untouched"), Neighbor->Amount, 4);
	TestTrue(TEXT("Full removal unlocked"), Inventory->RemoveItemByDefinitionFull(Neighbor->GetItemDefinition()));
	TestEqual(TEXT("Full removal adds only one removal event"), Events, FString(TEXT("CCRR")));
	Inventory->OnInventoryItemCountChanged.RemoveDynamic(Listener, &ULomInventoryTestListener::CountChanged);
	Inventory->OnInventoryItemRemoved.RemoveDynamic(Listener, &ULomInventoryTestListener::Removed);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomInventoryCapacityTest,
	"Lom.Inventory.CapacityAndAddReentrancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomInventoryCapacityTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	ULomInventoryManagerComponent* Inventory = CreateLomTestInventory(World);
	const auto Definition = ULomInventoryItemDefinition::StaticClass();
	ULomInventoryItemInstance* Spare = NewObject<ULomInventoryItemInstance>(Inventory->GetOwner());
	Spare->SetItemDefinition(Definition);
	Spare->Amount = 3;
	ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
	int32 Notifications = 0;
	Listener->OnReceive = [&](ULomInventoryItemInstance* Item)
	{
		++Notifications;
		if (Notifications > 4) return;
		TestFalse(TEXT("No removal from an add callback"), Inventory->RemoveItemByInstanceFull(Item));
		TestNull(TEXT("No nested stack change"), Inventory->AddItemDefinition(Definition, 1, true));
		TestNull(TEXT("No nested instance insertion"), Inventory->AddItemInstance(Spare, false));
		Inventory->SetSlotsLimit(9);
	};
	Inventory->OnInventoryItemAdded.AddDynamic(Listener, &ULomInventoryTestListener::Added);
	Inventory->OnInventoryItemCountChanged.AddDynamic(Listener, &ULomInventoryTestListener::CountChanged);
	Inventory->SetSlotsLimit(0);
	TestNull(TEXT("Zero limit rejects definition"), Inventory->AddItemDefinition(Definition));
	TestNull(TEXT("Zero limit rejects instance"), Inventory->AddItemInstance(Spare));
	Inventory->SetSlotsLimit(1);
	ULomInventoryItemInstance* First = Inventory->AddItemDefinition(Definition, 1, false);
	if (!TestNotNull(TEXT("First slot usable"), First)) return false;
	TestNull(TEXT("Full inventory rejects separate definition"), Inventory->AddItemDefinition(Definition, 1, false));
	TestNull(TEXT("Full inventory rejects separate instance"), Inventory->AddItemInstance(Spare, false));
	TestTrue(TEXT("Definition stacks at capacity"), Inventory->AddItemDefinition(Definition, 2, true) == First);
	TestTrue(TEXT("Instance stacks at capacity"), Inventory->AddItemInstance(Spare, true) == First);
	TestNull(TEXT("Integer overflow rejected"), Inventory->AddItemDefinition(Definition, MAX_int32, true));
	TestEqual(TEXT("Stack conserved"), First->Amount, 6);
	TestEqual(TEXT("Only successful insert and merges notified"), Notifications, 3);
	TestEqual(TEXT("Callbacks cannot change capacity"), Inventory->GetSlotsLimit(), 1);
	TestTrue(TEXT("Can release entry"), Inventory->RemoveItemByInstanceFull(First));
	TestTrue(TEXT("Can reuse slot for separate instance"), Inventory->AddItemInstance(Spare, false) == Spare);
	TestEqual(TEXT("One additional notification"), Notifications, 4);
	return true;
}

static ULomQuickBarComponent* CreateLomTestQuickBar(ULomInventoryManagerComponent* Inventory)
{
	AActor* Owner = Inventory->GetOwner();
	ULomQuickBarComponent* Bar = NewObject<ULomQuickBarComponent>(Owner);
	Owner->AddInstanceComponent(Bar);
	Bar->RegisterComponent();
	// BeginPlay isn't run by this isolated world.
	FScriptDelegate Delegate;
	Delegate.BindUFunction(Bar, TEXT("OnInventoryItemRemoved"));
	Inventory->OnInventoryItemRemoved.AddUnique(Delegate);
	return Bar;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomInventoryPickupFailureTest,
	"Lom.Inventory.Pickup.Failure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomInventoryPickupFailureTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	ULomInventoryManagerComponent* Inventory = CreateLomTestInventory(World);
	ULomQuickBarComponent* Bar = CreateLomTestQuickBar(Inventory);
	Inventory->SetSlotsLimit(1);
	const auto Definition = ULomInventoryItemDefinition::StaticClass();
	ULomInventoryItemInstance* Old = Inventory->AddItemDefinition(Definition, 1, false);
	if (!TestNotNull(TEXT("Existing item"), Old)) return false;
	TestEqual(TEXT("Occupied slot"), Bar->AddItemToSlotByIndex(Old, 4), 4);
	AActor* Source = World->SpawnActor<AActor>();
	ULomInventoryItemInstance* Expected = nullptr;
	ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
	int32 Events = 0;
	Listener->OnReceive = [&](ULomInventoryItemInstance*) { ++Events; };
	Listener->OnRemove = [&](ULomInventoryItemInstance*) { ++Events; };
	Inventory->OnInventoryItemAdded.AddDynamic(Listener, &ULomInventoryTestListener::Added);
	Inventory->OnInventoryItemRemoved.AddDynamic(Listener, &ULomInventoryTestListener::Removed);
	TestNull(TEXT("Negative slot"), Bar->PreparePickup(Source, Definition, -1, Expected));
	TestNull(TEXT("Past last slot"), Bar->PreparePickup(Source, Definition, 5, Expected));
	TestNull(TEXT("Empty slot but full inventory"), Bar->PreparePickup(Source, Definition, 0, Expected));
	TestNull(TEXT("Missing source"), Bar->PreparePickup(nullptr, Definition, 4, Expected));
	TestNull(TEXT("Missing definition"), Bar->PreparePickup(Source, nullptr, 4, Expected));

	for (AActor* InvalidDrop : TArray<AActor*>{nullptr, Source, Inventory->GetOwner()})
	{
		ULomInventoryItemInstance* Prepared = Bar->PreparePickup(Source, Definition, 4, Expected);
		TestNotNull(TEXT("Replacement can prepare at capacity"), Prepared);
		TestTrue(TEXT("Old instance captured"), Expected == Old);
		TestFalse(TEXT("Invalid spawn rejects replacement"), Bar->CommitPickup(Source, 4, Expected, Prepared, InvalidDrop));
		TestTrue(TEXT("Old item remains slotted"), Bar->GetItemFromSlot(4) == Old);
		TestTrue(TEXT("Original actors retained"), IsValid(Source) && IsValid(Inventory->GetOwner()));
	}
	TestFalse(TEXT("Spawn failure rejects drop"), Bar->CommitDrop(Old, nullptr));
	TestFalse(TEXT("Never destroy the owner"), Bar->CommitDrop(Old, Inventory->GetOwner()));
	ULomInventoryItemInstance* Prepared = Bar->PreparePickup(Source, Definition, 4, Expected);
	AActor* Temporary = World->SpawnActor<AActor>();
	Inventory->SetSlotsLimit(0);
	TestFalse(TEXT("Capacity rechecked after spawn"), Bar->CommitPickup(Source, 4, Expected, Prepared, Temporary));
	TestFalse(TEXT("Failed replacement discarded its spawn"), IsValid(Temporary));
	Inventory->SetSlotsLimit(2);
	Prepared = Bar->PreparePickup(Source, Definition, 4, Expected);
	Temporary = World->SpawnActor<AActor>();
	Bar->RemoveFromSlot(Old);
	TestFalse(TEXT("Changed slot rejects stale replacement"), Bar->CommitPickup(Source, 4, Expected, Prepared, Temporary));
	TestFalse(TEXT("Stale replacement discarded its spawn"), IsValid(Temporary));
	TestNull(TEXT("Stale commit did not undo intervening slot change"), Bar->GetItemFromSlot(4));
	TestTrue(TEXT("Inventory preserved"), Inventory->GetInventoryItemsAmount() == 1 && Inventory->GetInventoryItemInstanceByIndex(0) == Old);
	TestEqual(TEXT("Rejected operations never published"), Events, 0);
	Temporary = World->SpawnActor<AActor>();
	TestTrue(TEXT("Death can drop an unslotted item"), Bar->CommitDrop(Old, Temporary));
	TestTrue(TEXT("Successful drop lives"), IsValid(Temporary));
	TestEqual(TEXT("Only successful drop notified"), Events, 1);
	TestEqual(TEXT("Dropped once"), Inventory->GetInventoryItemsAmount(), 0);
	TestFalse(TEXT("Cannot consume the same spawn twice"), Bar->CommitDrop(Old, Temporary));
	TestTrue(TEXT("Already published spawn preserved"), IsValid(Temporary));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomInventoryPickupExchangeTest,
	"Lom.Inventory.Pickup.Exchange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomInventoryPickupExchangeTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	ULomInventoryManagerComponent* Inventory = CreateLomTestInventory(World);
	ULomQuickBarComponent* Bar = CreateLomTestQuickBar(Inventory);
	ULomInventoryManagerComponent* OtherInventory = CreateLomTestInventory(World);
	ULomQuickBarComponent* OtherBar = CreateLomTestQuickBar(OtherInventory);
	Inventory->SetSlotsLimit(1);
	const auto Definition = ULomInventoryItemDefinition::StaticClass();
	const FGameplayTag Ammo = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Items.Ammo"));
	const FGameplayTag Human = FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Human"));
	const FGameplayTag Plant = FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Plant"));
	const FGameplayTag Cooldown = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Items.CooldownEnd"));
	ULomInventoryItemInstance* Old = Inventory->AddItemDefinition(Definition, 1, false);
	if (!TestNotNull(TEXT("Existing item"), Old)) return false;
	Old->OverrideTagStack(Ammo, 1);
	Old->OverrideTagStack(Human, 57);
	TestEqual(TEXT("Occupy first slot"), Bar->AddItemToSlotByIndex(Old, 0), 0);
	AActor* Source = World->SpawnActor<AActor>();
	AActor* Drop = World->SpawnActor<AActor>();
	ULomInventoryItemInstance* Expected = nullptr;
	ULomInventoryItemInstance* OtherExpected = nullptr;
	ULomInventoryItemInstance* Prepared = Bar->PreparePickup(Source, Definition, 0, Expected);
	ULomInventoryItemInstance* OtherPrepared = OtherBar->PreparePickup(Source, Definition, 4, OtherExpected);
	if (!TestNotNull(TEXT("New item prepared"), Prepared) || !TestNotNull(TEXT("Second player prepared"), OtherPrepared)) return false;
	TestTrue(TEXT("Matching definition still receives a fresh instance"), Prepared != Old);
	Prepared->OverrideTagStack(Ammo, 3);
	Prepared->OverrideTagStack(Plant, 126);
	Prepared->OverrideTagStack(Cooldown, 400);
	TestTrue(TEXT("Preparation does not publish"), Inventory->GetInventoryItemInstanceByIndex(0) == Old && Bar->GetItemFromSlot(0) == Old);
	ULomInventoryTestListener* Listener = NewObject<ULomInventoryTestListener>();
	FString Events;
	Listener->OnRemove = [&](ULomInventoryItemInstance* Removed)
	{
		Events += TEXT("R");
		if (Events.Len() > 1) return;
		TestTrue(TEXT("Correct old instance"), Removed == Old);
		TestTrue(TEXT("Slot and inventory already agree"), Bar->GetItemFromSlot(0) == Prepared && Inventory->GetInventoryItemInstanceByIndex(0) == Prepared);
		TestFalse(TEXT("Second owner cannot claim the same source"), OtherBar->CommitPickup(Source, 4, OtherExpected, OtherPrepared, nullptr));
		TestFalse(TEXT("Reentrant drop cannot steal an in-progress spawn"), Bar->CommitDrop(Prepared, Drop));
		AActor* NestedDrop = World->SpawnActor<AActor>();
		TestFalse(TEXT("Reentrant drop rejected"), Bar->CommitDrop(Prepared, NestedDrop));
		TestFalse(TEXT("Reentrant spawn discarded"), IsValid(NestedDrop));
		Bar->RemoveFromSlot(Prepared);
		TestEqual(TEXT("Cannot move item from callback"), Bar->AddItemToSlotByIndex(Old, 1), INDEX_NONE);
		Inventory->RemoveAllItems();
	};
	Listener->OnReceive = [&](ULomInventoryItemInstance* Received)
	{
		Events += TEXT("A");
		TestTrue(TEXT("Correct new instance"), Received == Prepared);
		TestEqual(TEXT("Stacks ready before publication"), Received->GetTagStackCount(Plant), 126);
		TestNull(TEXT("Cannot transfer during publication"), Inventory->TransferInstance(Received, OtherInventory));
	};
	Inventory->OnInventoryItemRemoved.AddDynamic(Listener, &ULomInventoryTestListener::Removed);
	Inventory->OnInventoryItemAdded.AddDynamic(Listener, &ULomInventoryTestListener::Added);
	TestTrue(TEXT("Atomic replacement at capacity"), Bar->CommitPickup(Source, 0, Expected, Prepared, Drop));
	Inventory->OnInventoryItemRemoved.RemoveDynamic(Listener, &ULomInventoryTestListener::Removed);
	Inventory->OnInventoryItemAdded.RemoveDynamic(Listener, &ULomInventoryTestListener::Added);
	TestEqual(TEXT("One remove and add"), Events, FString(TEXT("RA")));
	TestEqual(TEXT("No extra inventory entry"), Inventory->GetInventoryItemsAmount(), 1);
	TestTrue(TEXT("Slot retained committed item"), Bar->GetItemFromSlot(0) == Prepared);
	TestTrue(TEXT("Original drop still lives"), IsValid(Drop));
	TestEqual(TEXT("Original ammo retained"), Old->GetTagStackCount(Ammo), 1);
	TestEqual(TEXT("Original human DNA retained"), Old->GetTagStackCount(Human), 57);
	TestEqual(TEXT("No plant DNA mixed into old item"), Old->GetTagStackCount(Plant), 0);
	TestEqual(TEXT("New ammo retained"), Prepared->GetTagStackCount(Ammo), 3);
	TestEqual(TEXT("New plant DNA retained"), Prepared->GetTagStackCount(Plant), 126);
	TestEqual(TEXT("No human DNA mixed into new item"), Prepared->GetTagStackCount(Human), 0);
	TestEqual(TEXT("New cooldown retained"), Prepared->GetTagStackCount(Cooldown), 400);
	TestNull(TEXT("Cannot pick up again before source destruction"), OtherBar->PreparePickup(Source, Definition, 4, OtherExpected));
	TestEqual(TEXT("Other player got nothing"), OtherInventory->GetInventoryItemsAmount(), 0);
	OtherPrepared = OtherBar->PreparePickup(Drop, Definition, 4, OtherExpected);
	TestTrue(TEXT("Published drop can be picked up normally"), OtherBar->CommitPickup(Drop, 4, OtherExpected, OtherPrepared, nullptr));
	TestTrue(TEXT("Second player has the repicked item"), OtherBar->GetItemFromSlot(4) == OtherPrepared && OtherPrepared != nullptr);
	TestTrue(TEXT("Can drop from the active slot"), Bar->CommitDrop(Prepared, World->SpawnActor<AActor>()));
	TestNull(TEXT("Active slot cleared"), Bar->GetItemFromActiveSlot());
	TestEqual(TEXT("Inventory cleared"), Inventory->GetInventoryItemsAmount(), 0);
	return true;
}

#endif
