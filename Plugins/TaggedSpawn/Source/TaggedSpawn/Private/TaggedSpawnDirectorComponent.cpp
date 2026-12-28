#include "TaggedSpawnDirectorComponent.h"
#include "TaggedSpawn.h"
#include "TaggedSpawnGenerator.h"
#include "TaggedSpawnPoint.h"
#include "TaggedSpawnTags.h"
#include "TaggedSpawnZone.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "TimerManager.h"

using namespace TaggedSpawn::Tags;

void UTaggedSpawnMessageLibrary::BroadcastSpawnBatch(const UObject* WorldContextObject, int32 Seed,
	const TArray<FTaggedSpawnRequest>& Requests, const TArray<FTaggedSpawnModifier>& Modifiers)
{
	FTaggedSpawnGenerate Options;
	Options.Seed = Seed;
	BroadcastSpawnBatchWithOptions(WorldContextObject, Options, Requests, Modifiers);
}

void UTaggedSpawnMessageLibrary::BroadcastSpawnBatchWithOptions(const UObject* WorldContextObject,
	const FTaggedSpawnGenerate& Options, const TArray<FTaggedSpawnRequest>& Requests,
	const TArray<FTaggedSpawnModifier>& Modifiers)
{
	const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	if (!World || !World->IsGameWorld() || World->GetNetMode() == NM_Client ||
		!UGameplayMessageSubsystem::HasInstance(World))
	{
		return;
	}
	auto& Router = UGameplayMessageSubsystem::Get(World);
	for (const auto& Request : Requests) Router.BroadcastMessage(MessageRequest(), Request);
	for (const auto& Modifier : Modifiers) Router.BroadcastMessage(MessageModifier(), Modifier);
	Router.BroadcastMessage(MessageGenerate(), Options);
}

UTaggedSpawnDirectorComponent::UTaggedSpawnDirectorComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	bWantsInitializeComponent = true;
}

bool UTaggedSpawnDirectorComponent::IsServer() const
{
	return GetOwner() && GetOwner()->HasAuthority() && GetWorld() && GetWorld()->IsGameWorld() &&
		GetWorld()->GetNetMode() != NM_Client;
}

void UTaggedSpawnDirectorComponent::InitializeComponent()
{
	Super::InitializeComponent();
	GenerationState = StateIdle();
	if (!IsServer())
	{
		return;
	}
	GenerationState = StateCollectingRequests();
	if (UGameplayMessageSubsystem::HasInstance(this))
	{
		Router = &UGameplayMessageSubsystem::Get(this);
		Listeners.Add(Router->RegisterListener<FTaggedSpawnRequest>(MessageRequest(), this, &ThisClass::OnRequest));
		Listeners.Add(Router->RegisterListener<FTaggedSpawnModifier>(MessageModifier(), this, &ThisClass::OnModifier));
		Listeners.Add(Router->RegisterListener<FTaggedSpawnGenerate>(MessageGenerate(), this, &ThisClass::OnGenerate));
	}
}

void UTaggedSpawnDirectorComponent::ReleaseListeners()
{
	if (Router.IsValid())
	{
		for (auto& Handle : Listeners)
		{
			Router->UnregisterListener(Handle);
		}
	}
	Listeners.Reset();
	Router.Reset();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ReadinessTimer);
#if !UE_BUILD_SHIPPING
		World->GetTimerManager().ClearTimer(DebugTimer);
		World->GetTimerManager().ClearTimer(SimulationTimer);
#endif
	}
}

void UTaggedSpawnDirectorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ReleaseListeners();
	Super::EndPlay(EndPlayReason);
}

void UTaggedSpawnDirectorComponent::UninitializeComponent()
{
	ReleaseListeners();
	Super::UninitializeComponent();
}

void UTaggedSpawnDirectorComponent::OnRequest(FGameplayTag, const FTaggedSpawnRequest& Message)
{
	if (!SubmitSpawnRequest(Message))
	{
		UE_LOG(LogTaggedSpawn, Warning, TEXT("Rejected request %s"), *Message.RequestID.ToString());
	}
}

void UTaggedSpawnDirectorComponent::OnModifier(FGameplayTag, const FTaggedSpawnModifier& Message)
{
	if (!SubmitSpawnModifier(Message))
	{
		UE_LOG(LogTaggedSpawn, Warning, TEXT("Rejected modifier %s"), *Message.ModifierID.ToString());
	}
}

void UTaggedSpawnDirectorComponent::OnGenerate(FGameplayTag, const FTaggedSpawnGenerate& Message)
{
	StartGenerationWithOptions(Message);
}

bool UTaggedSpawnDirectorComponent::SubmitSpawnRequest(const FTaggedSpawnRequest& Request)
{
	if (!IsServer() || GenerationState != StateCollectingRequests() || !Request.RequestID.IsValid() ||
		Request.Count < 1 || (Request.Mode != RequestAdditional() && Request.Mode != RequestEnsureMinimum()) ||
		(Request.SpawnID.IsNone() && Request.SpecificClass.IsNull() && Request.RequiredTags.IsEmpty()) ||
		Requests.ContainsByPredicate([&](const auto& R) { return R.RequestID == Request.RequestID; }))
	{
		return false;
	}
	Requests.Add(Request);
	return true;
}

bool UTaggedSpawnDirectorComponent::SubmitSpawnModifier(const FTaggedSpawnModifier& Modifier)
{
	if (!IsServer() || GenerationState != StateCollectingRequests() || !Modifier.ModifierID.IsValid() ||
		!TaggedSpawn::ValidWeights(Modifier.TagMultipliers) || !FMath::IsFinite(Modifier.ChanceMultiplier) ||
		Modifier.ChanceMultiplier < 0 || Modifiers.ContainsByPredicate([&](const auto& M) { return M.ModifierID == Modifier.ModifierID; }))
	{
		return false;
	}
	Modifiers.Add(Modifier);
	return true;
}

int32 UTaggedSpawnDirectorComponent::ResolveItemDefinition_Implementation(UObject*, TSoftClassPtr<AActor>&) const
{
	return -1;
}

bool UTaggedSpawnDirectorComponent::PrepareItem_Implementation(AActor*, UObject*)
{
	return false;
}

bool UTaggedSpawnDirectorComponent::IsItemReady_Implementation(AActor*) const
{
	return false;
}

bool UTaggedSpawnDirectorComponent::Collect(const FTaggedSpawnGenerate& Options, FResolved& Out, TArray<FString>& Errors) const
{
	if (!IsServer() || !IsValid(Config))
	{
		Errors.Add(TEXT("Server world and spawn config required"));
		return false;
	}
	FTaggedSpawnGenerationInput& Input = Out.Input;
	Input.Seed = Options.Seed;
	Input.Settings = Config->Settings;
	if (Options.bOverrideLevelBudget)
	{
		if (Options.LevelBudget < 0)
		{
			Errors.Add(TEXT("Level budget override cannot be negative"));
			return false;
		}
		Input.Settings.LevelBudget = Options.LevelBudget;
	}
	Input.Requests = Requests;
	Input.Modifiers = Modifiers;
	TArray<FTaggedSpawnCatalogRecord> Records;
	if (!Config->BuildCatalog(Records, Errors))
	{
		return false;
	}
	for (auto& Record : Records)
	{
		auto& Entry = Record.Entry;
		if (!Record.ItemDefinition.IsNull())
		{
			UClass* Definition = Record.ItemDefinition.LoadSynchronous();
			if (!Definition || !DefaultItemActorClass)
			{
				Errors.Add(FString::Printf(TEXT("%s: missing definition or default pickup class"), *Entry.SpawnID.ToString()));
				continue;
			}
			TSoftClassPtr<AActor> Pickup;
			Entry.Price = ResolveItemDefinition(Definition->GetDefaultObject(), Pickup);
			if (Entry.Price < 0)
			{
				Errors.Add(FString::Printf(TEXT("%s: cannot read base price"), *Entry.SpawnID.ToString()));
				continue;
			}
			Out.Classes.Add(Entry.SpawnID, Pickup);
			Out.Items.Add(Entry.SpawnID, Record.ItemDefinition);
			Entry.SourceClass = Record.ItemDefinition;
		}
		else
		{
			Out.Classes.Add(Entry.SpawnID, Record.ActorClass);
			Entry.SourceClass = TSoftClassPtr<UObject>(Record.ActorClass.ToSoftObjectPath());
		}
		Input.Catalog.Add(MoveTemp(Entry));
	}

	TArray<ATaggedSpawnZone*> Zones;
	for (TActorIterator<ATaggedSpawnZone> It(GetWorld()); It; ++It)
	{
		Zones.Add(*It);
		Input.Zones.Add(It->Zone);
	}
	for (TActorIterator<ATaggedSpawnPoint> It(GetWorld()); It; ++It)
	{
		FTaggedSpawnPointData Point;
		if (!It->GetSpawnPointData(Zones, Point))
		{
			// Keep skipped markers visible without adding them to the random selection.
			Point.PointID = It->PointID;
			Point.DebugName = It->GetActorNameOrLabel();
			Point.Transform = It->GetActorTransform();
			Point.SpawnType = It->Settings.SpawnType;
			Point.bEnabled = It->Settings.bEnabled;
			Point.bUnassigned = Point.bEnabled;
		}
		Input.Points.Add(MoveTemp(Point));
	}
	return Errors.IsEmpty();
}

FTaggedSpawnSimulation UTaggedSpawnDirectorComponent::Simulate(int32 Seed, int32 Iterations) const
{
	FTaggedSpawnGenerate Options;
	Options.Seed = Seed;
	return SimulateWithOptions(Options, Iterations);
}

FTaggedSpawnSimulation UTaggedSpawnDirectorComponent::SimulateWithOptions(const FTaggedSpawnGenerate& Options, int32 Iterations) const
{
	FResolved Data;
	FTaggedSpawnSimulation Report;
	if (!Collect(Options, Data, Report.Errors))
	{
		return Report;
	}
	return FTaggedSpawnGenerator::Simulate(MoveTemp(Data.Input), Iterations);
}

bool UTaggedSpawnDirectorComponent::StartGeneration(int32 Seed)
{
	FTaggedSpawnGenerate Options;
	Options.Seed = Seed;
	return StartGenerationWithOptions(Options);
}

bool UTaggedSpawnDirectorComponent::StartGenerationWithOptions(const FTaggedSpawnGenerate& Options)
{
	if (!IsServer() || GenerationState != StateCollectingRequests())
	{
		return false;
	}
	GenerationState = StateGenerating();
#if !UE_BUILD_SHIPPING
	GenerationStartSeconds = FPlatformTime::Seconds();
#endif
	LastResult = FTaggedSpawnCompleted();
	LastResult.Seed = Options.Seed;
	FResolved Data;
	if (!Collect(Options, Data, LastResult.Errors))
	{
		Complete(true);
		return false;
	}
	LastResult.LevelBudget = Data.Input.Settings.LevelBudget;
#if !UE_BUILD_SHIPPING
	const double PlanStart = FPlatformTime::Seconds();
#endif
	const FTaggedSpawnPlan Plan = FTaggedSpawnGenerator::Generate(Data.Input, !UE_BUILD_SHIPPING);
#if !UE_BUILD_SHIPPING
	UE_LOG(LogTaggedSpawn, Display, TEXT("Budget %d, collect %.3f ms, plan %.3f ms"),
		LastResult.LevelBudget, (PlanStart - GenerationStartSeconds) * 1000., (FPlatformTime::Seconds() - PlanStart) * 1000.);
#endif
	LastResult.Warnings = Plan.Warnings;
	if (!Plan.IsValid())
	{
		LastResult.Errors = Plan.Errors;
		Complete(true);
		return false;
	}
	GenerationState = StateSpawning();
#if !UE_BUILD_SHIPPING
	CaptureDebug(Data.Input, Plan);
#endif
	Execute(Data, Plan);
	return GenerationState != StateFailed();
}

void UTaggedSpawnDirectorComponent::Execute(const FResolved& Data, const FTaggedSpawnPlan& Plan)
{
	TMap<FName, const FTaggedSpawnEntry*> Entries;
	TMap<FName, const FTaggedSpawnZoneData*> Zones;
	for (const auto& Entry : Data.Input.Catalog) Entries.Add(Entry.SpawnID, &Entry);
	for (const auto& Zone : Data.Input.Zones) Zones.Add(Zone.ZoneID, &Zone);
	for (const auto& Placed : Plan.Entries)
	{
		const auto& Entry = *Entries.FindChecked(Placed.SpawnID);
		const auto* Item = Data.Items.Find(Placed.SpawnID);
		UClass* Class = Data.Classes.FindChecked(Placed.SpawnID).LoadSynchronous();
		if (Item && (!Class || !Class->IsChildOf(DefaultItemActorClass) || Class->HasAnyClassFlags(CLASS_Abstract)))
		{
			Class = DefaultItemActorClass;
		}
		AActor* Actor = nullptr;
		if (Class && Class->IsChildOf(AActor::StaticClass()) && !Class->HasAnyClassFlags(CLASS_Abstract))
		{
			Actor = GetWorld()->SpawnActorDeferred<AActor>(Class, Placed.Transform, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		}
		if (Actor && Item)
		{
			UClass* Definition = Item->LoadSynchronous();
			if (!Definition || !PrepareItem(Actor, Definition->GetDefaultObject()))
			{
				Actor->Destroy();
				Actor = nullptr;
			}
		}
		if (Actor)
		{
			Actor->FinishSpawning(Placed.Transform);
			// Runtime placement has no pre-existing client copy, even for stationary props.
			if (IsValid(Actor) && GetWorld()->GetNetMode() != NM_Standalone && !Actor->GetIsReplicated())
			{
				Actor->SetReplicates(true);
			}
		}
		if (!IsValid(Actor))
		{
			const FString Problem = FString::Printf(TEXT("Could not create %s at %s"), *Placed.SpawnID.ToString(), *Placed.PointID.ToString());
			if (Entry.ZoneBudgetBonus > 0)
			{
				Abort(Problem);
				return;
			}
			LastResult.Errors.Add(Problem);
			continue;
		}

		auto& Result = LastResult.Results.AddDefaulted_GetRef();
		Result.PointID = Placed.PointID;
		Result.ZoneID = Placed.ZoneID;
		Result.ZoneTags = Zones.FindChecked(Placed.ZoneID)->ZoneTags;
		Result.InitialTransform = Placed.Transform;
		Result.SpawnID = Placed.SpawnID;
		Result.SpawnType = Placed.SpawnType;
		Result.ValueTag = Entry.ValueTag;
		Result.Tags = FTaggedSpawnGenerator::GetTags(Entry);
		Result.RequestID = Placed.RequestID;
		Result.SourceClass = Entry.SourceClass;
		Result.Actor = Actor;
		if (Item) PendingItems.Add(Placed.PointID);
		if (Entry.ZoneBudgetBonus > 0) BonusPoints.Add(Placed.PointID);
	}
	Deadline = GetWorld()->GetTimeSeconds() + FMath::Max(0.1f, InitializationTimeout);
	CheckReady();
}

void UTaggedSpawnDirectorComponent::CheckReady()
{
	const bool bExpired = GetWorld()->GetTimeSeconds() >= Deadline;
	for (int32 I = LastResult.Results.Num() - 1; I >= 0; --I)
	{
		const auto& Result = LastResult.Results[I];
		const bool bAlive = IsValid(Result.Actor);
		if (bAlive && (!PendingItems.Contains(Result.PointID) || IsItemReady(Result.Actor)))
		{
			PendingItems.Remove(Result.PointID);
			continue;
		}
		if (bAlive && !bExpired)
		{
			continue;
		}
		const FString Problem = FString::Printf(TEXT("%s at %s did not initialize"), *Result.SpawnID.ToString(), *Result.PointID.ToString());
		if (BonusPoints.Contains(Result.PointID))
		{
			Abort(Problem);
			return;
		}
		LastResult.Errors.Add(Problem);
		PendingItems.Remove(Result.PointID);
		if (bAlive) Result.Actor->Destroy();
		LastResult.Results.RemoveAt(I);
	}
	if (PendingItems.IsEmpty())
	{
		Complete(false);
	}
	else if (!GetWorld()->GetTimerManager().IsTimerActive(ReadinessTimer))
	{
		GetWorld()->GetTimerManager().SetTimer(ReadinessTimer, this, &ThisClass::CheckReady, 0.05f, true);
	}
}

void UTaggedSpawnDirectorComponent::Abort(const FString& Problem)
{
	// A missing bonus would invalidate the other zones' budgets. Roll back only this attempt's actors.
	LastResult.Errors.Add(Problem);
	for (const auto& Result : LastResult.Results)
	{
		if (IsValid(Result.Actor)) Result.Actor->Destroy();
	}
	LastResult.Results.Reset();
	Complete(true);
}

void UTaggedSpawnDirectorComponent::Complete(bool bFailed)
{
	GetWorld()->GetTimerManager().ClearTimer(ReadinessTimer);
	PendingItems.Reset();
	BonusPoints.Reset();
	bool bPartial = !LastResult.Errors.IsEmpty();
	for (const auto& Request : Requests)
	{
		auto& Outcome = LastResult.Requests.AddDefaulted_GetRef();
		Outcome.RequestID = Request.RequestID;
		Outcome.RequestedCount = Request.Count;
		for (const auto& Result : LastResult.Results)
		{
			const bool bMatch = Request.Mode == RequestAdditional() ? Result.RequestID == Request.RequestID :
				(Request.SpawnID.IsNone() || Result.SpawnID == Request.SpawnID) &&
				(Request.SpecificClass.IsNull() || Request.SpecificClass == Result.SourceClass) &&
				(Request.RequiredTags.IsEmpty() || Request.RequiredTags.Matches(Result.Tags)) &&
				(Request.ZoneQuery.IsEmpty() || Request.ZoneQuery.Matches(Result.ZoneTags));
			if (bMatch && Outcome.SpawnedActors.Num() < Request.Count)
			{
				Outcome.SpawnedActors.Add(Result.Actor);
			}
		}
		Outcome.SpawnedCount = Outcome.SpawnedActors.Num();
		Outcome.Status = Outcome.SpawnedCount == Request.Count ? ResultSuccess() :
			(Outcome.SpawnedCount == 0 ? ResultFailed() : ResultPartialSuccess());
		bPartial |= Outcome.SpawnedCount < Request.Count;
	}
	bFailed |= LastResult.Results.IsEmpty() && !LastResult.Errors.IsEmpty();
	GenerationState = bFailed ? StateFailed() : StateCompleted();
	LastResult.Status = bFailed ? ResultFailed() : (bPartial ? ResultPartialSuccess() : ResultSuccess());
#if !UE_BUILD_SHIPPING
	FinishDebug();
	UE_LOG(LogTaggedSpawn, Display, TEXT("Generation to completion %.3f ms"), (FPlatformTime::Seconds() - GenerationStartSeconds) * 1000.);
#endif
	UE_LOG(LogTaggedSpawn, Display, TEXT("Generation %d: %s, %d actors, %d requests, %d errors"),
		LastResult.Seed, *LastResult.Status.ToString(), LastResult.Results.Num(), Requests.Num(), LastResult.Errors.Num());
	for (const FString& Problem : LastResult.Errors) UE_LOG(LogTaggedSpawn, Warning, TEXT("%s"), *Problem);
	for (const FString& Warning : LastResult.Warnings) UE_LOG(LogTaggedSpawn, Warning, TEXT("%s"), *Warning);
	for (const auto& Outcome : LastResult.Requests)
	{
		if (Router.IsValid()) Router->BroadcastMessage(MessageRequestResult(), Outcome);
	}
	if (Router.IsValid()) Router->BroadcastMessage(MessageCompleted(), LastResult);
}
