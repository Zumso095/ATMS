#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "TaggedSpawnDirectorComponent.h"
#include "TaggedSpawnValidationSettings.h"
#include "TaggedSpawnTags.h"
#include "TaggedSpawnPoint.h"
#include "TaggedSpawnZone.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "NativeGameplayTags.h"

namespace TaggedSpawn::DirectorTests
{
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Type, "TaggedSpawn.Test.Scenery");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Size, "TaggedSpawn.Test.Compact");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Category, "TaggedSpawn.Test.Indoor");

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectorTest, "Lom.TaggedSpawn.Director",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDirectorTest::RunTest(const FString& Parameters)
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		if (!TestNotNull(TEXT("test world"), World)) return false;
		auto* Owner = World->SpawnActor<AActor>();
		auto* Director = NewObject<UTaggedSpawnDirectorComponent>(Owner);
		Owner->AddInstanceComponent(Director);
		Director->RegisterComponent();
		if (!Director->HasBeenInitialized())
		{
			static_cast<UActorComponent*>(Director)->InitializeComponent();
		}
		Director->Config = NewObject<UTaggedSpawnConfig>(Director);
		auto* Validation = NewObject<UTaggedSpawnValidationSettings>(Director);
		Validation->bEnableValidation = false;
		Director->Config->Settings.TestValidation = Validation;
		Director->Config->Settings.LevelBudget = 810;
		Director->Config->Settings.TypeRules.Add(Type).bRequireSize = true;
		auto* Data = NewObject<UDataTable>(Director);
		Data->RowStruct = FTaggedSpawnHideRow::StaticStruct();
		FTaggedSpawnHideRow Row;
		Row.ActorClass = AStaticMeshActor::StaticClass();
		Row.SizeWeights.Add(Size, 1);
		Row.Weights.CategoryWeights.Add(Category, 1);
		Data->AddRow(TEXT("Container"), Row);
		auto& Source = Director->Config->Sources.AddDefaulted_GetRef();
		Source.SpawnType = Type;
		Source.Table = Data;

		auto* Zone = World->SpawnActor<ATaggedSpawnZone>();
		Zone->Zone.ZoneID = TEXT("A");
		auto* Point = World->SpawnActor<ATaggedSpawnPoint>();
		Point->Settings.SpawnType = Type;
		Point->Settings.CategoryTags.AddTag(Category);
		Point->Settings.SizeTags.AddTag(Size);
		Point->SetActorLocation(FVector(1, 2, 3));
		Point->ZoneOverride = Zone;
		FTaggedSpawnRequest Request;
		Request.RequestID = FGuid(0, 1, 0, 1);
		Request.SpawnID = TEXT("Container");
		Request.Mode = Tags::RequestAdditional();
		Request.Count = 2;
		TestTrue(TEXT("queued"), Director->SubmitSpawnRequest(Request));
		TestFalse(TEXT("duplicate ignored"), Director->SubmitSpawnRequest(Request));
		Request.RequestID = FGuid(0, 1, 0, 2);
		Request.SpawnID = TEXT("Missing");
		TestTrue(TEXT("unknown catalog item accepted for reporting"), Director->SubmitSpawnRequest(Request));
		Request.RequestID = FGuid(0, 1, 0, 3);
		Request.SpawnID = TEXT("Container");
		Request.Mode = Tags::RequestEnsureMinimum();
		Request.Count = 1;
		TestTrue(TEXT("minimum queued"), Director->SubmitSpawnRequest(Request));
		const auto Stats = Director->Simulate(1, 10);
		TestEqual(TEXT("dry run"), Stats.TotalPlacements, int64(10));
		TestEqual(TEXT("legacy API reads config"), Stats.UnspentBudget, int64(8100));
		FTaggedSpawnGenerate Options;
		Options.Seed = 123;
		Options.LevelBudget = -1;
		TestEqual(TEXT("override disabled"), Director->SimulateWithOptions(Options, 1).UnspentBudget, int64(810));
		Options.bOverrideLevelBudget = true;
		TestFalse(TEXT("reject negative override"), Director->SimulateWithOptions(Options, 1).Errors.IsEmpty());
		Options.LevelBudget = 0;
		const auto Zero = Director->SimulateWithOptions(Options, 3);
		TestEqual(TEXT("zero is explicit"), Zero.UnspentBudget, int64(0));
		TestEqual(TEXT("free requests still fit"), Zero.TotalPlacements, int64(3));
		Options.LevelBudget = 75;
		TestEqual(TEXT("override for this run"), Director->SimulateWithOptions(Options, 2).UnspentBudget, int64(150));
		TestTrue(TEXT("still collecting"), Director->GenerationState == Tags::StateCollectingRequests());
		TestTrue(TEXT("generation started"), Director->StartGenerationWithOptions(Options));
		TestFalse(TEXT("cannot start twice"), Director->StartGeneration(2));
		const auto& Completed = Director->LastResult;
		TestEqual(TEXT("effective budget"), Completed.LevelBudget, 75);
		TestEqual(TEXT("effective seed"), Completed.Seed, 123);
		TestEqual(TEXT("config unchanged"), Director->Config->Settings.LevelBudget, 810);
		if (TestEqual(TEXT("all results reported"), Completed.Requests.Num(), 3))
		{
			TestTrue(TEXT("partial"), Completed.Requests[0].Status == Tags::ResultPartialSuccess());
			TestTrue(TEXT("failed"), Completed.Requests[1].Status == Tags::ResultFailed());
			TestTrue(TEXT("minimum satisfied"), Completed.Requests[2].Status == Tags::ResultSuccess());
		}
		if (TestEqual(TEXT("one physical actor"), Completed.Results.Num(), 1))
		{
			const auto& Item = Completed.Results[0];
			TestTrue(TEXT("class and transform"), IsValid(Item.Actor) && Item.Actor->IsA<AStaticMeshActor>() &&
				Item.Actor->GetActorTransform().Equals(Point->GetActorTransform()));
		}
		World->DestroyWorld(false);
		return true;
	}
}
#endif
