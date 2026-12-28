#include "TaggedSpawnDirectorComponent.h"

#if !UE_BUILD_SHIPPING
#include "TaggedSpawn.h"
#include "TaggedSpawnTags.h"
#include "TaggedSpawnZone.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "TimerManager.h"

namespace TaggedSpawn::Debug
{
	static UTaggedSpawnDirectorComponent* FindDirector(UWorld* World)
	{
		// Editor console commands may arrive with the editor world rather than the PIE world.
		if ((!World || !World->IsGameWorld()) && GEngine)
		{
			World = nullptr;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* Candidate = Context.World();
				if (!Candidate || !Candidate->IsGameWorld() || Candidate->GetNetMode() == NM_Client) continue;
				if (World)
				{
					UE_LOG(LogTaggedSpawn, Warning, TEXT("Choose one server world for TaggedSpawn"));
					return nullptr;
				}
				World = Candidate;
			}
		}
		if (World && World->GetNetMode() != NM_Client && World->GetGameState())
		{
			if (auto* Director = World->GetGameState()->FindComponentByClass<UTaggedSpawnDirectorComponent>()) return Director;
		}
		UE_LOG(LogTaggedSpawn, Warning, TEXT("TaggedSpawn needs a server GameState with a spawn director"));
		return nullptr;
	}

	static FAutoConsoleCommandWithWorldAndArgs DrawCommand(TEXT("TaggedSpawn.Debug"),
		TEXT("0 off, 1 points, 2 details, 3 zones, dump log. Optional exact spawn type tag."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (auto* Director = FindDirector(World)) Director->DebugCommand(Args);
		}));

	static FAutoConsoleCommandWithWorldAndArgs SimulateCommand(TEXT("TaggedSpawn.Simulate"),
		TEXT("<rounds> [seed] [budget] [csv] | stop. Generates plans without spawning actors."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (auto* Director = FindDirector(World)) Director->SimulationCommand(Args);
		}));

	static FColor Color(FGameplayTag Outcome)
	{
		if (Outcome == Tags::PointSpawned()) return FColor::Green;
		if (Outcome == Tags::PointRequested()) return FColor(60, 160, 255);
		if (Outcome == Tags::PointChance()) return FColor::Yellow;
		if (Outcome == Tags::PointBudget()) return FColor::Orange;
		if (Outcome == Tags::PointLimit()) return FColor(195, 85, 255);
		if (Outcome == Tags::PointDisabled()) return FColor(145, 145, 145);
		return FColor::Red;
	}

	struct FMarker
	{
		FVector Location;
		FString Text;
		FColor Color;
		bool bZone;
	};

	struct FCounts
	{
		int32 Total = 0;
		int32 Created = 0;
		TMap<FGameplayTag, int32> ByType;
	};
}

void UTaggedSpawnDirectorComponent::CaptureDebug(const FTaggedSpawnGenerationInput& Input, const FTaggedSpawnPlan& Plan)
{
	DebugBudgets = Plan.Budgets;
	DebugPoints.Reset(Input.Points.Num());
	for (int32 Index = 0; Index < Input.Points.Num(); ++Index)
	{
		const auto& P = Input.Points[Index];
		DebugPoints.Add(FDebugPoint{P.PointID, P.DebugName, P.Transform.GetLocation(), P.ZoneID, P.SpawnType, Plan.Trace[Index]});
	}
}

void UTaggedSpawnDirectorComponent::FinishDebug()
{
	TSet<FGuid> Created;
	for (const auto& Result : LastResult.Results) Created.Add(Result.PointID);
	for (auto& Point : DebugPoints)
	{
		if (!Point.Trace.SpawnID.IsNone() && !Created.Contains(Point.PointID))
		{
			Point.Trace.Outcome = TaggedSpawn::Tags::PointFailed();
		}
	}
}

void UTaggedSpawnDirectorComponent::DebugCommand(const TArray<FString>& Args)
{
	using namespace TaggedSpawn::Debug;
	using namespace TaggedSpawn::Tags;
	if (!IsServer()) return;
	auto& Timers = GetWorld()->GetTimerManager();
	const FString Mode = Args.IsEmpty() ? TEXT("1") : Args[0];
	if (Mode == TEXT("0"))
	{
		Timers.ClearTimer(DebugTimer);
		UE_LOG(LogTaggedSpawn, Display, TEXT("Debug off"));
		return;
	}
	const bool bDump = Mode == TEXT("dump");
	const bool bZones = Mode == TEXT("3");
	const bool bDetails = Mode == TEXT("2") || bDump;
	if ((!bZones && !bDetails && Mode != TEXT("1")) || Args.Num() > 2 || (bZones && Args.Num() > 1))
	{
		UE_LOG(LogTaggedSpawn, Warning, TEXT("TaggedSpawn.Debug 0|1|2|3|dump [SpawnType]"));
		return;
	}
	if (DebugBudgets.IsEmpty() || !LastResult.Status.IsValid())
	{
		UE_LOG(LogTaggedSpawn, Warning, TEXT("No completed spawn plan. Check LogTaggedSpawn"));
		return;
	}
	FGameplayTag Filter;
	if (Args.Num() == 2)
	{
		Filter = FGameplayTag::RequestGameplayTag(FName(*Args[1]), false);
		if (!Filter.IsValid())
		{
			UE_LOG(LogTaggedSpawn, Warning, TEXT("Unknown type: %s"), *Args[1]);
			return;
		}
	}

	TArray<FMarker> Markers;
	TMap<FName, FCounts> Counts;
	for (const auto& P : DebugPoints)
	{
		const auto& T = P.Trace;
		const bool bPlaced = T.Outcome == PointRequested() || T.Outcome == PointSpawned();
		if (T.Outcome != PointDisabled() && T.Outcome != PointInvalid())
		{
			auto& Zone = Counts.FindOrAdd(P.ZoneID);
			++Zone.Total;
			if (bPlaced)
			{
				++Zone.Created;
				++Zone.ByType.FindOrAdd(P.Type);
			}
		}
		if (bZones || (Filter.IsValid() && P.Type != Filter)) continue;
		FString Label = T.Outcome.GetTagName().ToString();
		Label.RemoveFromStart(TEXT("TaggedSpawn.Point."));
		if (!T.SpawnID.IsNone()) Label += TEXT(" ") + T.SpawnID.ToString();
		if (bDetails)
		{
			Label = FString::Printf(TEXT("%s [%s] %s\n%s"), *P.Label, *P.ZoneID.ToString(), *P.Type.ToString(), *Label);
			if (T.Outcome != PointDisabled() && T.Outcome != PointInvalid())
			{
				Label += FString::Printf(TEXT(" | chance %.1f%% | cost %d"), T.EffectiveChance * 100.f, T.Cost);
			}
		}
		Markers.Add(FMarker{P.Location, MoveTemp(Label), Color(T.Outcome), false});
	}
	const int32 PointCount = Markers.Num();
	for (TActorIterator<ATaggedSpawnZone> It(GetWorld()); It; ++It)
	{
		const FName ID = It->Zone.ZoneID;
		const auto* Budget = DebugBudgets.Find(ID);
		if (!Budget) continue;
		const auto& B = *Budget;
		const auto& Z = Counts.FindOrAdd(ID);
		FString Label = FString::Printf(TEXT("%s | created %d/%d\nPlan: %d %+d | spent %d | left %d"),
			*ID.ToString(), Z.Created, Z.Total, B.Initial, B.AfterBonuses - B.Initial, B.AfterBonuses - B.Remaining, B.Remaining);
		if (bDetails || bZones)
		{
			for (const auto& Pair : Z.ByType) Label += FString::Printf(TEXT("\n%s: %d"), *Pair.Key.ToString(), Pair.Value);
		}
		Markers.Add(FMarker{It->GetActorLocation(), MoveTemp(Label), FColor::Cyan, true});
	}
	UE_LOG(LogTaggedSpawn, Display, TEXT("Debug mode=%s seed=%d budget=%d points=%d zones=%d"), *Mode,
		LastResult.Seed, LastResult.LevelBudget, PointCount, Markers.Num() - PointCount);
	if (bDump || GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		for (const auto& Marker : Markers) UE_LOG(LogTaggedSpawn, Display, TEXT("%s"), *Marker.Text);
		return;
	}
#if ENABLE_DRAW_DEBUG
	Timers.ClearTimer(DebugTimer);
	Timers.SetTimer(DebugTimer, FTimerDelegate::CreateWeakLambda(this, [this, Markers = MoveTemp(Markers)]()
	{
		for (const auto& Marker : Markers)
		{
			if (!Marker.bZone) DrawDebugSphere(GetWorld(), Marker.Location, 12.f, 8, Marker.Color, false, 0.21f, 0, 1.5f);
			DrawDebugString(GetWorld(), Marker.Location + FVector(0, 0, Marker.bZone ? 100 : 25), Marker.Text,
				nullptr, Marker.Color, 0.21f, true);
		}
	}), 0.2f, true, 0.f);
#endif
}
#endif
