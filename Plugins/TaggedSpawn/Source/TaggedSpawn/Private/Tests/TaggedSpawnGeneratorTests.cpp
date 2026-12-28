#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "HAL/PlatformMemory.h"
#include "NativeGameplayTags.h"
#include "TaggedSpawnConfig.h"
#include "TaggedSpawnGenerator.h"
#include "TaggedSpawnPoint.h"
#include "TaggedSpawnTags.h"
#include "TaggedSpawnValidationSettings.h"
#include "TaggedSpawnZone.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

namespace TaggedSpawn::Tests
{
	// Self-contained fixtures: no dependency on a game's content or tag dictionary.
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TypeRoot, "TaggedSpawn.Test.Type");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Loot, "TaggedSpawn.Test.Type.Loot");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Trap, "TaggedSpawn.Test.Type.Trap");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Hide, "TaggedSpawn.Test.Type.Hide");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(CategoryRoot, "TaggedSpawn.Test.Category");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Kitchen, "TaggedSpawn.Test.Category.Kitchen");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Table, "TaggedSpawn.Test.Category.Kitchen.Table");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TrapRoot, "TaggedSpawn.Test.TrapCategory");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Alert, "TaggedSpawn.Test.TrapCategory.Alert");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(SizeRoot, "TaggedSpawn.Test.Size");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Small, "TaggedSpawn.Test.Size.Small");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Large, "TaggedSpawn.Test.Size.Large");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(ValueRoot, "TaggedSpawn.Test.Value");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(High, "TaggedSpawn.Test.Value.High");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Low, "TaggedSpawn.Test.Value.Low");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(PlacementRoot, "TaggedSpawn.Test.Placement");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Wall, "TaggedSpawn.Test.Placement.Wall");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(ZoneRoot, "TaggedSpawn.Test.Zone");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Guarded, "TaggedSpawn.Test.Zone.Guarded");

	static FTaggedSpawnGenerationInput MakeInput()
	{
		FTaggedSpawnGenerationInput Input;
		auto* Validation = NewObject<UTaggedSpawnValidationSettings>();
		Validation->bEnableValidation = false;
		Input.Settings.TestValidation = Validation;
		Input.Settings.LevelBudget = 3000;
		Input.Settings.ValueMatchWeight = 4;
		FTaggedSpawnTypeRules& LootRules = Input.Settings.TypeRules.Add(Loot);
		LootRules.GenerationOrder = 2;
		LootRules.bConsumesBudget = LootRules.bRequireSize = LootRules.bUseValueWeight = true;
		FTaggedSpawnTypeRules& TrapRules = Input.Settings.TypeRules.Add(Trap);
		TrapRules.bCanModifyZoneBudget = TrapRules.bRequirePlacement = true;
		FTaggedSpawnTypeRules& HideRules = Input.Settings.TypeRules.Add(Hide);
		HideRules.GenerationOrder = 1;
		HideRules.bRequireSize = true;

		for (const TCHAR* Name : {TEXT("A"), TEXT("B"), TEXT("C")})
		{
			Input.Zones.AddDefaulted_GetRef().ZoneID = Name;
		}

		FTaggedSpawnEntry& Cup = Input.Catalog.AddDefaulted_GetRef();
		Cup.SpawnID = TEXT("Cup");
		Cup.SpawnType = Loot;
		Cup.Price = 15;
		Cup.CategoryWeights.Add(Kitchen, 2);
		Cup.SizeWeights.Add(Small, 3);
		Cup.ValueTag = High;

		FTaggedSpawnEntry& Camera = Input.Catalog.AddDefaulted_GetRef();
		Camera.SpawnID = TEXT("Camera");
		Camera.SpawnType = Trap;
		Camera.ZoneBudgetBonus = 100;
		Camera.CategoryWeights.Add(Kitchen, 1);
		Camera.PlacementTag = Wall;

		FTaggedSpawnEntry& Box = Input.Catalog.AddDefaulted_GetRef();
		Box.SpawnID = TEXT("Box");
		Box.SpawnType = Hide;
		Box.CategoryWeights.Add(Kitchen, 1);
		Box.SizeWeights.Add(Small, 1);
		return Input;
	}

	static FTaggedSpawnPointData& AddPoint(FTaggedSpawnGenerationInput& Input, FGameplayTag Type, FName ZoneID = TEXT("A"))
	{
		auto& Point = Input.Points.AddDefaulted_GetRef();
		Point.PointID = FGuid(0, 0, 0, Input.Points.Num());
		Point.ZoneID = ZoneID;
		Point.SpawnType = Type;
		Point.CategoryTags.AddTag(Kitchen);
		if (Type == Trap)
		{
			Point.PlacementTag = Wall;
		}
		else
		{
			Point.SizeTags.AddTag(Small);
			if (Type == Loot)
			{
				Point.ValueTag = High;
			}
		}
		return Point;
	}

	static void EnableValidation(FTaggedSpawnSettings& Settings)
	{
		auto& Validation = *Settings.TestValidation.Get();
		Validation.bEnableValidation = true;
		Validation.SpawnTypeRoots = FGameplayTagContainer(TypeRoot);
		Validation.SizeRoots = FGameplayTagContainer(SizeRoot);
		Validation.ValueRoots = FGameplayTagContainer(ValueRoot);
		Validation.PlacementRoots = FGameplayTagContainer(PlacementRoot);
		Validation.ZoneRoots = FGameplayTagContainer(ZoneRoot);
		Validation.CategoryRootsByType.Reset();
		Validation.CategoryRootsByType.Add(Loot, FGameplayTagContainer(CategoryRoot));
		Validation.CategoryRootsByType.Add(Hide, FGameplayTagContainer(CategoryRoot));
		Validation.CategoryRootsByType.Add(Trap, FGameplayTagContainer(TrapRoot));
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTagValidationTest, "Lom.TaggedSpawn.TagValidation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FTagValidationTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		EnableValidation(Input.Settings);
		Input.Catalog[1].CategoryWeights.Reset();
		Input.Catalog[1].CategoryWeights.Add(Alert, 1);
		Input.Catalog[0].AdditionalTags.AddTag(Guarded);
		Input.Zones[0].ZoneTags.AddTag(Guarded);
		AddPoint(Input, Loot);
		AddPoint(Input, Trap).CategoryTags = FGameplayTagContainer(Alert);
		AddPoint(Input, Hide);
		auto Plan = FTaggedSpawnGenerator::Generate(Input);
		TestEqual(TEXT("valid branches across all types"), Plan.Entries.Num(), 3);

		Input.Points[0].DebugName = TEXT("Desk");
		Input.Points[0].SizeTags.AddTag(High);
		Plan = FTaggedSpawnGenerator::Generate(Input);
		TestTrue(TEXT("only the bad point is skipped"), Plan.IsValid() && Plan.Entries.Num() == 2);
		TestTrue(TEXT("warning names actor, field, bad tag and root"), Plan.Warnings.Num() == 1 &&
			Plan.Warnings[0].Contains(TEXT("Desk")) && Plan.Warnings[0].Contains(TEXT("SizeTags")) &&
			Plan.Warnings[0].Contains(High.GetTag().ToString()) && Plan.Warnings[0].Contains(SizeRoot.GetTag().ToString()));
		Input.Points[0].SizeTags.RemoveTag(High);
		Input.Points[1].PlacementTag = PlacementRoot;
		TestEqual(TEXT("root alone is not a value"), FTaggedSpawnGenerator::Generate(Input).Warnings.Num(), 1);
		Input.Points[1].PlacementTag = Wall;

		auto Invalid = Input;
		Invalid.Catalog[0].CategoryWeights.Add(Alert, 1);
		TestFalse(TEXT("cross-type category rejected"), FTaggedSpawnGenerator::Generate(Invalid).IsValid());
		Invalid = Input;
		Invalid.Catalog[0].SizeWeights.Add(High, 1);
		TestFalse(TEXT("bad size in simulation"), FTaggedSpawnGenerator::Simulate(Invalid, 1).Errors.IsEmpty());
		Invalid = Input;
		Invalid.Catalog[1].PlacementTag = Small;
		TestFalse(TEXT("bad placement"), FTaggedSpawnGenerator::Generate(Invalid).IsValid());
		Invalid = Input;
		Invalid.Zones[0].ZoneTags.AddTag(Low);
		TestFalse(TEXT("bad zone tag"), FTaggedSpawnGenerator::Generate(Invalid).IsValid());
		Invalid = Input;
		Invalid.Settings.TypeRules.Add(High);
		TestFalse(TEXT("bad type key"), FTaggedSpawnGenerator::Generate(Invalid).IsValid());
		Invalid = Input;
		Invalid.Settings.TagMultipliers.Add(Guarded, 2);
		TestFalse(TEXT("zone tag used as a weight"), FTaggedSpawnGenerator::Generate(Invalid).IsValid());
		Invalid = Input;
		Invalid.Catalog[0].ValueTag = Small;
		TestFalse(TEXT("bad value"), FTaggedSpawnGenerator::Generate(Invalid).IsValid());
		Invalid.Settings.TestValidation->bEnableValidation = false;
		TestTrue(TEXT("disabled policy preserves legacy behavior"), FTaggedSpawnGenerator::Generate(Invalid).IsValid());
		Invalid.Catalog[0].ValueTag = FGameplayTag();
		TestFalse(TEXT("required fields still checked"), FTaggedSpawnGenerator::Generate(Invalid).IsValid());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeightsTest, "Lom.TaggedSpawn.Weights",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FWeightsTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		auto& Point = AddPoint(Input, Loot);
		auto& Cup = Input.Catalog[0];
		auto Weight = [&]() { return CandidateWeight(Cup, Point, Input.Zones[0], Input.Settings); };
		TestEqual(TEXT("base + category + size + value"), Weight(), 10.);
		Point.ValueTag = Low;
		TestEqual(TEXT("different value remains eligible"), Weight(), 6.);
		Input.Settings.TagMultipliers.Add(Kitchen, 2);
		Input.Settings.TypeRules.FindChecked(Loot).TagMultipliers.Add(Kitchen, 3);
		Input.Zones[0].TagMultipliers.Add(Kitchen, 0.5f);
		Point.CategoryTags.AddTag(Table);
		Cup.CategoryWeights.Add(Table, 4);
		TestEqual(TEXT("multiply scopes, sum all matches"), Weight(), 14.);
		Cup.CategoryWeights.Remove(Table);
		Point.CategoryTags.RemoveTag(Kitchen);
		TestEqual(TEXT("child tag alone is not exact match"), Weight(), 0.);
		Point.CategoryTags.AddTag(Kitchen);
		Cup.SizeWeights.Reset();
		Cup.SizeWeights.Add(Large, 1);
		TestEqual(TEXT("size mismatch"), Weight(), 0.);
		Cup.SizeWeights.Add(Small, 0);
		Input.Settings.TagMultipliers.Add(Kitchen, 0);
		TestEqual(TEXT("zero contributions preserve base"), Weight(), 1.);
		auto& WallPoint = AddPoint(Input, Trap);
		WallPoint.PlacementTag = Table;
		TestEqual(TEXT("placement mismatch"), CandidateWeight(Input.Catalog[1], WallPoint, Input.Zones[0], Input.Settings), 0.);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBudgetTest, "Lom.TaggedSpawn.Budget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FBudgetTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		AddPoint(Input, Trap);
		AddPoint(Input, Hide);
		AddPoint(Input, Loot);
		AddPoint(Input, Loot, TEXT("B"));
		Input.Catalog[0].Price = 1100;
		auto Plan = FTaggedSpawnGenerator::Generate(Input);
		if (!TestTrue(TEXT("valid plan"), Plan.IsValid()) || !TestEqual(TEXT("all zone budgets"), Plan.Budgets.Num(), 3))
		{
			return false;
		}
		TestEqual(TEXT("camera, free shelter and one affordable cup"), Plan.Entries.Num(), 3);
		TestEqual(TEXT("bonus before spending"), Plan.Budgets[TEXT("A")].AfterBonuses, 1100);
		TestEqual(TEXT("spent exactly the price"), Plan.Budgets[TEXT("A")].Remaining, 0);
		TestEqual(TEXT("first donor"), Plan.Budgets[TEXT("B")].Remaining, 950);
		TestEqual(TEXT("second donor"), Plan.Budgets[TEXT("C")].Remaining, 950);

		Input.Settings.LevelBudget = 10;
		Input.Zones[1].BudgetWeightMin = Input.Zones[1].BudgetWeightMax = 0;
		Plan = FTaggedSpawnGenerator::Generate(Input);
		TestEqual(TEXT("bonus capped, empty donor skipped"), Plan.Budgets[TEXT("A")].Remaining, 10);
		Input.Points[0].SpawnChance = 0;
		Input.Zones[1].BudgetWeightMin = Input.Zones[1].BudgetWeightMax = 1;
		Plan = FTaggedSpawnGenerator::Generate(Input);
		TestEqual(TEXT("no camera, largest remainder tie by ID"), Plan.Budgets[TEXT("A")].Remaining, 4);
		TestEqual(TEXT("only the shelter"), Plan.Entries.Num(), 1);
		Input.Zones.SetNum(1);
		Input.Points[0].SpawnChance = 1;
		Plan = FTaggedSpawnGenerator::Generate(Input);
		TestEqual(TEXT("no invented money for a single zone"), Plan.Budgets[TEXT("A")].Remaining, 10);
		TestEqual(TEXT("missing zone reported"), Plan.Warnings.Num(), 1);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSimultaneousBonusTest, "Lom.TaggedSpawn.SimultaneousBonuses",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSimultaneousBonusTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		Input.Settings.LevelBudget = 100;
		Input.Zones.SetNum(2);
		AddPoint(Input, Trap, TEXT("A"));
		AddPoint(Input, Trap, TEXT("B"));
		auto Plan = FTaggedSpawnGenerator::Generate(Input);
		if (!TestEqual(TEXT("both cameras placed"), Plan.Entries.Num(), 2)) return false;
		TestEqual(TEXT("first room keeps its half"), Plan.Budgets[TEXT("A")].Remaining, 50);
		TestEqual(TEXT("second room keeps its half"), Plan.Budgets[TEXT("B")].Remaining, 50);

		Input.Zones.AddDefaulted_GetRef().ZoneID = TEXT("C");
		Input.Settings.LevelBudget = 180;
		Plan = FTaggedSpawnGenerator::Generate(Input);
		TestEqual(TEXT("first half of scarce donor"), Plan.Budgets[TEXT("A")].Remaining, 90);
		TestEqual(TEXT("second half of scarce donor"), Plan.Budgets[TEXT("B")].Remaining, 90);
		TestEqual(TEXT("donor never overdrawn"), Plan.Budgets[TEXT("C")].Remaining, 0);

		Input.Settings.LevelBudget = 3000;
		AddPoint(Input, Trap, TEXT("A"));
		Input.Zones.Swap(0, 2);
		Plan = FTaggedSpawnGenerator::Generate(Input);
		TestEqual(TEXT("two cameras receive 200 and contribute 50"), Plan.Budgets[TEXT("A")].AfterBonuses, 1150);
		TestEqual(TEXT("one camera receives and contributes 100"), Plan.Budgets[TEXT("B")].AfterBonuses, 1000);
		TestEqual(TEXT("third zone contributes to both"), Plan.Budgets[TEXT("C")].AfterBonuses, 850);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLimitsTest, "Lom.TaggedSpawn.LimitsAndValidation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FLimitsTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		Input.Catalog[0].MaxPerZone = 1;
		AddPoint(Input, Loot);
		AddPoint(Input, Loot);
		AddPoint(Input, Loot, TEXT("B"));
		AddPoint(Input, Loot, TEXT("C")).bEnabled = false;
		AddPoint(Input, Loot, TEXT("C")).SpawnChance = 0;
		const auto Plan = FTaggedSpawnGenerator::Generate(Input);
		TestEqual(TEXT("cap isolated by zone, disabled and zero chance ignored"), Plan.Entries.Num(), 2);
		Input.Catalog[0].Price = -1;
		TestFalse(TEXT("no implicit free item"), FTaggedSpawnGenerator::Generate(Input).IsValid());
		Input.Catalog[0].Price = 0;
		Input.Settings.LevelBudget = 0;
		TestEqual(TEXT("explicitly free items"), FTaggedSpawnGenerator::Generate(Input).Entries.Num(), 2);
		Input.Points[1].PointID = Input.Points[0].PointID;
		TestFalse(TEXT("duplicate point"), FTaggedSpawnGenerator::Generate(Input).IsValid());
		Input.Points.Reset();
		Input.Settings.TypeRules.FindChecked(Trap).GenerationOrder = 2;
		TestFalse(TEXT("ambiguous budget order"), FTaggedSpawnGenerator::Generate(Input).IsValid());
		Input.Settings.TypeRules.FindChecked(Trap).GenerationOrder = 0;
		for (auto& Zone : Input.Zones)
		{
			Zone.BudgetWeightMin = Zone.BudgetWeightMax = 0;
		}
		TestFalse(TEXT("no positive zone weight"), FTaggedSpawnGenerator::Generate(Input).IsValid());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeterminismTest, "Lom.TaggedSpawn.Determinism",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDeterminismTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		Input.Settings.LevelBudget = 1001;
		Input.Zones[0].BudgetWeightMax = 3;
		FTaggedSpawnEntry Book = Input.Catalog[0];
		Book.SpawnID = TEXT("Book");
		Book.Price = 40;
		Input.Catalog.Add(Book);
		for (int32 I = 0; I < 100; ++I)
		{
			const FName ZoneID = Input.Zones[I % 3].ZoneID;
			AddPoint(Input, Loot, ZoneID).SpawnChance = 0.8f;
		}
		AddPoint(Input, Trap);
		AddPoint(Input, Trap, TEXT("B"));
		auto Permuted = Input;
		Permuted.Zones.Swap(0, 2);
		Permuted.Catalog.Swap(0, 3);
		Permuted.Points.Swap(0, 99);
		for (int32 Seed = 0; Seed < 128; ++Seed)
		{
			Input.Seed = Permuted.Seed = Seed;
			const auto A = FTaggedSpawnGenerator::Generate(Input);
			const auto B = FTaggedSpawnGenerator::Generate(Permuted);
			if (!A.IsValid() || !B.IsValid() || A.Entries.Num() != B.Entries.Num())
			{
				AddError(FString::Printf(TEXT("Plan mismatch at seed %d"), Seed));
				return false;
			}
			TSet<FGuid> Used;
			int32 Initial = 0, Adjusted = 0, Accounted = 0;
			for (const auto& Pair : A.Budgets)
			{
				Initial += Pair.Value.Initial;
				Adjusted += Pair.Value.AfterBonuses;
				Accounted += Pair.Value.Remaining;
				TestTrue(TEXT("nonnegative"), Pair.Value.Remaining >= 0);
			}
			for (int32 I = 0; I < A.Entries.Num(); ++I)
			{
				const auto& Entry = A.Entries[I];
				if (Used.Contains(Entry.PointID) || Entry.PointID != B.Entries[I].PointID || Entry.SpawnID != B.Entries[I].SpawnID)
				{
					AddError(FString::Printf(TEXT("Duplicate or unstable selection at seed %d"), Seed));
					return false;
				}
				Used.Add(Entry.PointID);
				Accounted += Entry.Cost;
			}
			TestTrue(TEXT("money conserved"), Initial == 1001 && Adjusted == Initial && Accounted == Initial);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDistributionTest, "Lom.TaggedSpawn.Distribution",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDistributionTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		FTaggedSpawnEntry Book = Input.Catalog[0];
		Book.SpawnID = TEXT("Book");
		Book.BaseWeight = 21;
		Input.Catalog.Add(Book); // Weights: cup 10, book 30.
		Input.Catalog[0].Price = Input.Catalog.Last().Price = 0;
		for (int32 I = 0; I < 4096; ++I)
		{
			AddPoint(Input, Loot);
		}
		const auto Plan = FTaggedSpawnGenerator::Generate(Input);
		int32 Books = 0;
		for (const auto& Entry : Plan.Entries)
		{
			Books += Entry.SpawnID == TEXT("Book") ? 1 : 0;
		}
		TestEqual(TEXT("all chance=1 points filled"), Plan.Entries.Num(), 4096);
		TestTrue(TEXT("3:1 weighted sample"), Books >= 2900 && Books <= 3250);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCatalogTest, "Lom.TaggedSpawn.Catalog",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FCatalogTest::RunTest(const FString& Parameters)
	{
		auto* Config = NewObject<UTaggedSpawnConfig>();
		Config->Settings = MakeInput().Settings;
		auto* Data = NewObject<UDataTable>();
		Data->RowStruct = FTaggedSpawnValuableRow::StaticStruct();
		FTaggedSpawnValuableRow Row;
		Row.ItemDefinition = UObject::StaticClass();
		Row.ValueTag = High;
		Row.Weights.CategoryWeights.Add(Kitchen, 2);
		Row.Weights.bRequestOnly = true;
		Row.SizeWeights.Add(Small, 1);
		Data->AddRow(TEXT("Cup"), Row);
		auto& Source = Config->Sources.AddDefaulted_GetRef();
		Source.SpawnType = Loot;
		Source.Table = Data;
		TArray<FTaggedSpawnCatalogRecord> Records;
		TArray<FString> Errors;
		if (!TestTrue(TEXT("catalog built"), Config->BuildCatalog(Records, Errors)) || Records.IsEmpty())
		{
			return false;
		}
		TestEqual(TEXT("row ID preserved"), Records[0].Entry.SpawnID, FName(TEXT("Cup")));
		TestTrue(TEXT("request-only flag preserved"), Records[0].Entry.bRequestOnly);
		TestEqual(TEXT("price must be supplied externally"), Records[0].Entry.Price, -1);
		TestTrue(TEXT("class preserved"), Records[0].ItemDefinition == Row.ItemDefinition);
		EnableValidation(Config->Settings);
		Row.ValueTag = Small;
		Data->AddRow(TEXT("Cup"), Row);
		TestFalse(TEXT("invalid branch blocks catalog"), Config->BuildCatalog(Records, Errors));
		TestTrue(TEXT("table, row and field in diagnostic"), Errors.Num() == 1 &&
			Errors[0].Contains(Data->GetName()) && Errors[0].Contains(TEXT("Cup")) && Errors[0].Contains(TEXT("ValueTag")));
#if WITH_EDITOR
		FDataValidationContext ValidationContext;
		TestTrue(TEXT("editor detects the same row"), Config->IsDataValid(ValidationContext) == EDataValidationResult::Invalid);
#endif
		Row.ValueTag = High;
		Data->AddRow(TEXT("Cup"), Row);
		TestTrue(TEXT("corrected catalog"), Config->BuildCatalog(Records, Errors));
		const FTaggedSpawnTableSource Duplicate = Source;
		Config->Sources.Add(Duplicate);
		TestFalse(TEXT("reject duplicate ID"), Config->BuildCatalog(Records, Errors));
		TestTrue(TEXT("no partial records"), Records.IsEmpty() && !Errors.IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZonesTest, "Lom.TaggedSpawn.Zones",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FZonesTest::RunTest(const FString& Parameters)
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		if (!TestNotNull(TEXT("test world"), World))
		{
			return false;
		}
		ATaggedSpawnZone* A = World->SpawnActor<ATaggedSpawnZone>();
		ATaggedSpawnZone* B = World->SpawnActor<ATaggedSpawnZone>();
		ATaggedSpawnPoint* Point = World->SpawnActor<ATaggedSpawnPoint>();
		A->Zone.ZoneID = TEXT("A");
		B->Zone.ZoneID = TEXT("B");
		A->BoundsBox->SetBoxExtent(FVector(10, 2, 2));
		A->BoundsBox->SetWorldTransform(FTransform(FRotator(0, 90, 0), FVector::ZeroVector, FVector(2, 1, 1)));
		TestTrue(TEXT("rotated and scaled"), A->ContainsLocation(FVector(0, 18, 0)));
		TestFalse(TEXT("outside thin axis"), A->ContainsLocation(FVector(4, 0, 0)));
		auto* Extra = NewObject<UBoxComponent>(A);
		Extra->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Extra->SetBoxExtent(FVector(25));
		Extra->RegisterComponent();
		TestTrue(TEXT("inside second box only"), A->ContainsLocation(FVector(20, 0, 0)));
		FTaggedSpawnPointData Snapshot;
		TestTrue(TEXT("unique zone despite overlapping boxes"), Point->GetSpawnPointData({A}, Snapshot));
		TestTrue(TEXT("generated point ID"), Snapshot.PointID.IsValid());
		AddExpectedError(TEXT("overlaps"), EAutomationExpectedErrorFlags::Contains, 1);
		TestFalse(TEXT("two different zones"), Point->GetSpawnPointData({A, B}, Snapshot));
		Point->SetActorLocation(FVector(5000, 0, 0));
		Point->ZoneOverride = B;
		TestTrue(TEXT("manual assignment outside all boxes"), Point->GetSpawnPointData({A, B}, Snapshot));
		TestEqual(TEXT("override wins"), Snapshot.ZoneID, B->Zone.ZoneID);
		World->DestroyWorld(false);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRequestTest, "Lom.TaggedSpawn.Requests",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRequestTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		Input.Settings.LevelBudget = 0;
		Input.Zones[0].ZoneTags.AddTag(Table);
		AddPoint(Input, Loot).SpawnChance = 0;
		AddPoint(Input, Loot, TEXT("B")).SpawnChance = 0;
		FTaggedSpawnRequest Exact;
		Exact.RequestID = FGuid(1, 0, 0, 1);
		Exact.Mode = Tags::RequestAdditional();
		Exact.SpawnID = TEXT("Cup");
		Exact.ZoneQuery = FGameplayTagQuery::MakeQuery_MatchTag(Table);
		Exact.Priority = 2;
		FTaggedSpawnRequest Broad;
		Broad.RequestID = FGuid(1, 0, 0, 2);
		Broad.Mode = Tags::RequestAdditional();
		Broad.RequiredTags = FGameplayTagQuery::MakeQuery_MatchTag(High);
		Broad.Count = 3;
		Input.Requests = {Broad, Exact};
		auto Plan = FTaggedSpawnGenerator::Generate(Input);
		if (!TestEqual(TEXT("free supplemental objects"), Plan.Entries.Num(), 2)) return false;
		TestEqual(TEXT("priority before array order"), Plan.Entries[0].RequestID, Exact.RequestID);
		TestEqual(TEXT("zone filter"), Plan.Entries[0].ZoneID, FName(TEXT("A")));
		TestEqual(TEXT("available slot for broad query"), Plan.Entries[1].RequestID, Broad.RequestID);
		TestEqual(TEXT("partial request"), Plan.Warnings.Num(), 1);
		TestEqual(TEXT("budget bypass"), Plan.Entries[0].Cost, 0);

		Input.Requests = {Exact, Exact};
		TestFalse(TEXT("duplicate ID"), FTaggedSpawnGenerator::Generate(Input).IsValid());
		Input.Requests.Reset();
		Input.Settings.LevelBudget = 300;
		Input.Points[0].SpawnChance = 1;
		Broad.Mode = Tags::RequestEnsureMinimum();
		Broad.Count = 2;
		Input.Requests.Add(Broad);
		Plan = FTaggedSpawnGenerator::Generate(Input);
		if (!TestEqual(TEXT("top up only missing objects"), Plan.Entries.Num(), 2)) return false;
		TestEqual(TEXT("ordinary item retains cost"), Plan.Entries[0].Cost, 15);
		TestEqual(TEXT("missing item free"), Plan.Entries[1].Cost, 0);
		Input.Requests[0].Count = 1;
		TestEqual(TEXT("no extra when enough"), FTaggedSpawnGenerator::Generate(Input).Entries.Num(), 1);

		Input.Catalog[0].SourceClass = UObject::StaticClass();
		Input.Requests[0].SpecificClass = AActor::StaticClass();
		TestEqual(TEXT("wrong class"), FTaggedSpawnGenerator::Generate(Input).Warnings.Num(), 1);
		Input.Requests[0].SpecificClass = UObject::StaticClass();
		TestTrue(TEXT("specific definition"), FTaggedSpawnGenerator::Generate(Input).Warnings.IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRequestOnlyTest, "Lom.TaggedSpawn.RequestOnly",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRequestOnlyTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		AddPoint(Input, Loot);
		AddPoint(Input, Loot);
		TestFalse(TEXT("ordinary by default"), Input.Catalog[0].bRequestOnly);
		Input.Catalog[0].bRequestOnly = true;
		AddPoint(Input, Trap);
		Input.Catalog[1].bRequestOnly = true;
		auto Plan = FTaggedSpawnGenerator::Generate(Input);
		TestTrue(TEXT("no ordinary loot or free trap"), Plan.IsValid() && Plan.Entries.IsEmpty());

		auto& Request = Input.Requests.AddDefaulted_GetRef();
		Request.RequestID = FGuid(1, 0, 0, 1);
		Request.Mode = Tags::RequestAdditional();
		Request.SpawnID = TEXT("Cup");
		Plan = FTaggedSpawnGenerator::Generate(Input);
		if (!TestEqual(TEXT("one requested copy, no ordinary duplicate"), Plan.Entries.Num(), 1)) return false;
		TestEqual(TEXT("requested copy is free"), Plan.Entries[0].Cost, 0);
		TestEqual(TEXT("attributed to the request"), Plan.Entries[0].RequestID, Request.RequestID);

		Request.Mode = Tags::RequestEnsureMinimum();
		Request.SpawnID = NAME_None;
		Request.RequiredTags = FGameplayTagQuery::MakeQuery_MatchTag(High);
		Request.Count = 2;
		Input.Catalog[0].MaxPerZone = 1;
		Plan = FTaggedSpawnGenerator::Generate(Input);
		if (!TestEqual(TEXT("minimum respects the zone limit"), Plan.Entries.Num(), 1)) return false;
		TestEqual(TEXT("minimum filled by matching tag"), Plan.Entries[0].RequestID, Request.RequestID);
		TestEqual(TEXT("shortfall reported"), Plan.Warnings.Num(), 1);

		Request.RequiredTags = FGameplayTagQuery::MakeQuery_MatchTag(Low);
		Plan = FTaggedSpawnGenerator::Generate(Input);
		TestTrue(TEXT("unrelated request does not unlock the entry"), Plan.IsValid() && Plan.Entries.IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSimulationTest, "Lom.TaggedSpawn.ModifiersAndSimulation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSimulationTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		Input.Zones[0].ZoneTags.AddTag(Kitchen);
		AddPoint(Input, Loot);
		AddPoint(Input, Loot, TEXT("B"));
		AddPoint(Input, Hide);
		auto& Mod = Input.Modifiers.AddDefaulted_GetRef();
		Mod.ModifierID = FGuid(0, 0, 0, 1);
		Mod.ZoneQuery = FGameplayTagQuery::MakeQuery_MatchTag(Kitchen);
		Mod.AffectedType = Loot;
		Mod.ChanceMultiplier = 0;
		const auto Stats = FTaggedSpawnGenerator::Simulate(Input, 100);
		TestEqual(TEXT("rounds"), Stats.Iterations, 100);
		TestEqual(TEXT("one loot and one shelter per round"), Stats.TotalPlacements, int64(200));
		TestEqual(TEXT("shelters"), Stats.CopiesByID.FindRef(TEXT("Box")), int64(100));
		TestEqual(TEXT("round count"), Stats.RoundsWithID.FindRef(TEXT("Cup")), 100);
		TestEqual(TEXT("money accounted"), Stats.TotalCost + Stats.UnspentBudget, int64(300000));
		TestEqual(TEXT("point settings unchanged"), Input.Points[0].SpawnChance, 1.f);
		Input.Modifiers[0].TagMultipliers.Add(Kitchen, -1);
		TestFalse(TEXT("reject invalid modifiers"), FTaggedSpawnGenerator::Generate(Input).IsValid());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceTest, "Lom.TaggedSpawn.PointDiagnostics",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FTraceTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		Input.Settings.LevelBudget = 0;
		Input.Catalog[2].MaxPerZone = 1;
		AddPoint(Input, Loot).SpawnChance = 0;
		AddPoint(Input, Loot);
		AddPoint(Input, Loot).SizeTags = FGameplayTagContainer(Large);
		AddPoint(Input, Loot).bEnabled = false;
		AddPoint(Input, Loot).bUnassigned = true;
		AddPoint(Input, Hide);
		AddPoint(Input, Hide);
		AddPoint(Input, Trap).SpawnChance = 0;
		auto& Request = Input.Requests.AddDefaulted_GetRef();
		Request.RequestID = FGuid(0, 0, 0, 12);
		Request.SpawnID = TEXT("Camera");
		Request.Mode = Tags::RequestEnsureMinimum();
		const auto Plan = FTaggedSpawnGenerator::Generate(Input, true);
		if (!TestTrue(TEXT("trace plan"), Plan.IsValid()) || !TestEqual(TEXT("all markers"), Plan.Trace.Num(), 8)) return false;
		TestTrue(TEXT("missed chance"), Plan.Trace[0].Outcome == Tags::PointChance());
		TestTrue(TEXT("price exceeded"), Plan.Trace[1].Outcome == Tags::PointBudget());
		TestTrue(TEXT("price of incompatible item irrelevant"), Plan.Trace[2].Outcome == Tags::PointNoMatch());
		TestTrue(TEXT("disabled"), Plan.Trace[3].Outcome == Tags::PointDisabled());
		TestTrue(TEXT("outside zones"), Plan.Trace[4].Outcome == Tags::PointInvalid());
		TestTrue(TEXT("late placement replaces miss"), Plan.Trace[7].Outcome == Tags::PointRequested());
		TestEqual(TEXT("late placement name"), Plan.Trace[7].SpawnID, FName(TEXT("Camera")));
		const auto Stats = FTaggedSpawnGenerator::Simulate(Input, 20);
		TestEqual(TEXT("one cap per round"), Stats.Outcomes.FindRef(Tags::PointLimit()), int64(20));
		TestEqual(TEXT("one ordinary per round"), Stats.Outcomes.FindRef(Tags::PointSpawned()), int64(20));
		TestEqual(TEXT("no double counting chance"), Stats.Outcomes.FindRef(Tags::PointChance()), int64(20));
		TestEqual(TEXT("late request per round"), Stats.Outcomes.FindRef(Tags::PointRequested()), int64(20));
		TestTrue(TEXT("unreachable items visible"), Stats.CopiesByID.Contains(TEXT("Cup")) && !Stats.CopiesByID[TEXT("Cup")]);
		TestEqual(TEXT("exclude invalid and disabled"), Stats.Zones[TEXT("A")].ActivePoints, 6);
		TestEqual(TEXT("counts by zone"), Stats.Zones[TEXT("A")].Placements, int64(40));
		TestEqual(TEXT("counts by type"), Stats.Zones[TEXT("A")].ByType.FindRef(Hide), int64(20));
		TestEqual(TEXT("rounds by zone"), Stats.Zones[TEXT("A")].RoundsWithID.FindRef(TEXT("Box")), 20);
		TestEqual(TEXT("filled point"), Stats.Points[7].FilledRounds, 20);
		TestEqual(TEXT("misses per point"), Stats.Points[1].Outcomes.FindRef(Tags::PointBudget()), 20);
		TestEqual(TEXT("minimum includes zero"), Stats.MinCopies.FindRef(TEXT("Cup")), 0);
		TestEqual(TEXT("maximum"), Stats.MaxCopies.FindRef(TEXT("Camera")), 1);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceParityTest, "Lom.TaggedSpawn.TraceParity",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FTraceParityTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		Input.Settings.LevelBudget = 105;
		auto Other = Input.Catalog[0];
		Other.SpawnID = TEXT("Other");
		Other.Price = 20;
		Other.MaxPerZone = 1;
		Input.Catalog.Add(Other);
		for (int32 I = 0; I < 20; ++I) AddPoint(Input, Loot, Input.Zones[I % 3].ZoneID).SpawnChance = 0.5f;
		for (int32 Seed = 0; Seed < 100; ++Seed)
		{
			Input.Seed = Seed;
			const auto Plain = FTaggedSpawnGenerator::Generate(Input);
			const auto Detailed = FTaggedSpawnGenerator::Generate(Input, true);
			if (!TestTrue(TEXT("valid plans"), Plain.IsValid() && Detailed.IsValid() && Plain.Trace.IsEmpty()) ||
				!TestEqual(TEXT("same number"), Plain.Entries.Num(), Detailed.Entries.Num())) return false;
			for (int32 I = 0; I < Plain.Entries.Num(); ++I)
			{
				const auto& A = Plain.Entries[I];
				const auto& B = Detailed.Entries[I];
				if (!TestTrue(TEXT("same draw"), A.PointID == B.PointID && A.SpawnID == B.SpawnID && A.Cost == B.Cost)) return false;
			}
		}
		Input.Seed = 0;
		const auto Stats = FTaggedSpawnGenerator::Simulate(Input, 100);
		TestEqual(TEXT("all money accounted"), Stats.TotalCost + Stats.UnspentBudget, int64(10500));
		TestEqual(TEXT("one outcome per point"), Stats.Points.Num(), 20);
		TestTrue(TEXT("per-zone cap respected"), Stats.MaxCopies[TEXT("Other")] <= 3);
		Input.Points.SetNum(1);
		const auto Single = FTaggedSpawnGenerator::Simulate(Input, 100);
		TestTrue(TEXT("min and max include empty rounds"), Single.MinCopies[TEXT("Other")] == 0 && Single.MaxCopies[TEXT("Other")] == 1);
		const auto& Zone = Single.Zones[TEXT("A")];
		TestTrue(TEXT("zone min and max include empty rounds"), Zone.MinCopies[TEXT("Other")] == 0 && Zone.MaxCopies[TEXT("Other")] == 1);
		TestEqual(TEXT("zone copies count"), Zone.CopiesByID.FindRef(TEXT("Other")), Single.CopiesByID.FindRef(TEXT("Other")));
		TestEqual(TEXT("zone rounds count"), Zone.RoundsWithID.FindRef(TEXT("Other")), Single.RoundsWithID.FindRef(TEXT("Other")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlannerLoadTest, "Lom.TaggedSpawn.PlannerLoad",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FPlannerLoadTest::RunTest(const FString& Parameters)
	{
		struct FScale { int32 Zones; int32 Points; int32 Items; };
		for (FScale Scale : {FScale{10, 100, 50}, FScale{50, 1000, 300}, FScale{100, 5000, 1000}})
		{
			auto Input = MakeInput();
			Input.Settings.LevelBudget = Scale.Points * 15;
			Input.Zones.Reset();
			for (int32 I = 0; I < Scale.Zones; ++I)
			{
				Input.Zones.AddDefaulted_GetRef().ZoneID = FName(*FString::Printf(TEXT("Zone_%d"), I));
			}
			Input.Catalog.SetNum(1);
			for (int32 I = 1; I < Scale.Items; ++I)
			{
				auto Item = Input.Catalog[0];
				Item.SpawnID = FName(*FString::Printf(TEXT("Item_%d"), I));
				Input.Catalog.Add(MoveTemp(Item));
			}
			for (int32 I = 0; I < Scale.Points; ++I) AddPoint(Input, Loot, Input.Zones[I % Scale.Zones].ZoneID);
			const int64 Before = FPlatformMemory::GetStats().UsedPhysical;
			const double Start = FPlatformTime::Seconds();
			const auto Plan = FTaggedSpawnGenerator::Generate(Input, true);
			const double Elapsed = (FPlatformTime::Seconds() - Start) * 1000.;
			const int64 After = FPlatformMemory::GetStats().UsedPhysical;
			AddInfo(FString::Printf(TEXT("TaggedSpawn load zones=%d points=%d items=%d time=%.3f ms process RSS delta=%lld KiB"),
				Scale.Zones, Scale.Points, Scale.Items, Elapsed, (After - Before) / 1024));
			if (!TestTrue(TEXT("valid stress plan"), Plan.IsValid()) ||
				!TestEqual(TEXT("all planned"), Plan.Entries.Num(), Scale.Points)) return false;
			TSet<FGuid> Unique;
			for (const auto& Entry : Plan.Entries) Unique.Add(Entry.PointID);
			TestEqual(TEXT("unique reservations"), Unique.Num(), Scale.Points);
			int64 Remaining = 0;
			for (const auto& Zone : Plan.Budgets) Remaining += Zone.Value.Remaining;
			TestEqual(TEXT("no lost budget"), Remaining, int64(0));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLateBonusTest, "Lom.TaggedSpawn.LateBonus",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FLateBonusTest::RunTest(const FString& Parameters)
	{
		auto Input = MakeInput();
		Input.Settings.LevelBudget = 45;
		AddPoint(Input, Loot, TEXT("B"));
		AddPoint(Input, Trap).SpawnChance = 0;
		auto& Request = Input.Requests.AddDefaulted_GetRef();
		Request.RequestID = FGuid(0, 0, 0, 1);
		Request.Mode = Tags::RequestEnsureMinimum();
		Request.SpawnID = TEXT("Camera");
		const auto Plan = FTaggedSpawnGenerator::Generate(Input);
		if (!TestEqual(TEXT("late camera"), Plan.Entries.Num(), 2)) return false;
		TestEqual(TEXT("committed spending preserved"), Plan.Budgets[TEXT("B")].Remaining, 0);
		TestEqual(TEXT("only unspent donor budget transferred"), Plan.Budgets[TEXT("A")].Remaining, 30);
		AddPoint(Input, Trap, TEXT("C")).SpawnChance = 0;
		Request.Count = 2;
		const auto Both = FTaggedSpawnGenerator::Generate(Input);
		if (!TestEqual(TEXT("both late cameras placed"), Both.Entries.Num(), 3)) return false;
		TestEqual(TEXT("first late camera"), Both.Budgets[TEXT("A")].Remaining, 15);
		TestEqual(TEXT("paid loot protected"), Both.Budgets[TEXT("B")].AfterBonuses, 15);
		TestEqual(TEXT("second late camera"), Both.Budgets[TEXT("C")].Remaining, 15);
		return true;
	}
}
#endif
