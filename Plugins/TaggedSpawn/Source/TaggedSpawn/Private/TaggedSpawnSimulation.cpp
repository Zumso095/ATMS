#include "TaggedSpawnGenerator.h"
#include "TaggedSpawn.h"
#include "TaggedSpawnDirectorComponent.h"
#include "TaggedSpawnTags.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TimerManager.h"

namespace TaggedSpawn::Simulation
{
	// Both the blocking API and the interactive, time-sliced command advance the same sequence.
	struct FRun
	{
		FTaggedSpawnGenerationInput Input;
		FTaggedSpawnSimulation Report;
		int32 Target;

		FRun(FTaggedSpawnGenerationInput&& Source, int32 Iterations)
			: Input(MoveTemp(Source)), Target(Iterations)
		{
			Report.FirstSeed = Input.Seed;
			Report.LevelBudget = Input.Settings.LevelBudget;
			if (Target < 1) Report.Errors.Add(TEXT("Provide a positive iteration count"));
			for (const auto& Entry : Input.Catalog)
			{
				Report.CopiesByID.Add(Entry.SpawnID, 0);
				Report.RoundsWithID.Add(Entry.SpawnID, 0);
			}
			for (const auto& Zone : Input.Zones) Report.Zones.Add(Zone.ZoneID);
			for (const auto& Point : Input.Points)
			{
				auto& Stats = Report.Points.AddDefaulted_GetRef();
				Stats.PointID = Point.PointID;
				Stats.Label = Point.DebugName;
				Stats.ZoneID = Point.ZoneID;
				Stats.SpawnType = Point.SpawnType;
			}
		}

		bool Done() const { return Report.Iterations >= Target || !Report.Errors.IsEmpty(); }

		void Advance()
		{
			Input.Seed = static_cast<int32>(static_cast<uint32>(Report.FirstSeed) + static_cast<uint32>(Report.Iterations));
			FTaggedSpawnPlan Plan = FTaggedSpawnGenerator::Generate(Input, true);
			if (!Plan.IsValid())
			{
				Report.Errors = MoveTemp(Plan.Errors);
				return;
			}

			TMap<FName, int32> Counts;
			TMap<TPair<FName, FName>, int32> ZoneCounts;
			for (const auto& Placed : Plan.Entries)
			{
				++Counts.FindOrAdd(Placed.SpawnID);
				++Report.CopiesByID.FindChecked(Placed.SpawnID);
				Report.TotalCost += Placed.Cost;
				auto& Zone = Report.Zones.FindChecked(Placed.ZoneID);
				++Zone.Placements;
				++Zone.ByType.FindOrAdd(Placed.SpawnType);
				++Zone.CopiesByID.FindOrAdd(Placed.SpawnID);
				++ZoneCounts.FindOrAdd(TPair<FName, FName>(Placed.ZoneID, Placed.SpawnID));
			}
			for (const auto& Pair : ZoneCounts)
			{
				auto& Zone = Report.Zones.FindChecked(Pair.Key.Key);
				const FName ID = Pair.Key.Value;
				++Zone.RoundsWithID.FindOrAdd(ID);
				int32& Min = Zone.MinCopies.FindOrAdd(ID, Pair.Value);
				int32& Max = Zone.MaxCopies.FindOrAdd(ID, Pair.Value);
				Min = FMath::Min(Min, Pair.Value);
				Max = FMath::Max(Max, Pair.Value);
			}
			for (auto& Pair : Report.RoundsWithID)
			{
				const int32 Count = Counts.FindRef(Pair.Key);
				if (Count) ++Pair.Value;
				int32& Min = Report.MinCopies.FindOrAdd(Pair.Key, Count);
				int32& Max = Report.MaxCopies.FindOrAdd(Pair.Key, Count);
				Min = FMath::Min(Min, Count);
				Max = FMath::Max(Max, Count);
			}
			for (const auto& Pair : Plan.Budgets)
			{
				auto& Zone = Report.Zones.FindChecked(Pair.Key);
				Zone.Initial += Pair.Value.Initial;
				Zone.AfterBonuses += Pair.Value.AfterBonuses;
				Zone.Remaining += Pair.Value.Remaining;
				Report.UnspentBudget += Pair.Value.Remaining;
			}
			for (int32 I = 0; I < Plan.Trace.Num(); ++I)
			{
				auto& Point = Report.Points[I];
				const auto& Trace = Plan.Trace[I];
				++Report.Outcomes.FindOrAdd(Trace.Outcome);
				++Point.Outcomes.FindOrAdd(Trace.Outcome);
				if (!Trace.SpawnID.IsNone()) ++Point.FilledRounds;
				if (!Report.Iterations && Trace.Outcome != Tags::PointDisabled() && Trace.Outcome != Tags::PointInvalid())
				{
					++Report.Zones.FindChecked(Point.ZoneID).ActivePoints;
				}
			}
			Report.TotalPlacements += Plan.Entries.Num();
			++Report.Iterations;
			// Include absent rounds in minima without scanning zones x catalog on every pass.
			if (Done())
			{
				for (auto& Zone : Report.Zones)
				{
					for (auto& Min : Zone.Value.MinCopies)
					{
						if (Zone.Value.RoundsWithID.FindChecked(Min.Key) < Report.Iterations) Min.Value = 0;
					}
				}
			}
		}
	};
}

FTaggedSpawnSimulation FTaggedSpawnGenerator::Simulate(FTaggedSpawnGenerationInput Input, int32 Iterations)
{
	TaggedSpawn::Simulation::FRun Run(MoveTemp(Input), Iterations);
	while (!Run.Done()) Run.Advance();
	return MoveTemp(Run.Report);
}

#if !UE_BUILD_SHIPPING
namespace TaggedSpawn::Simulation
{
	static FString Quote(FString Value)
	{
		// Labels may be user-authored and opened in a spreadsheet.
		if (!Value.IsEmpty() && FString(TEXT("=+-@\t\r\n")).Contains(Value.Left(1))) Value.InsertAt(0, TEXT('\''));
		Value.ReplaceInline(TEXT("\""), TEXT("\"\""));
		return TEXT("\"") + Value + TEXT("\"");
	}

	static double Percent(int64 Count, int64 Total) { return Total ? 100.0 * Count / Total : 0.0; }

	static void Publish(const FTaggedSpawnSimulation& Report, bool bCSV)
	{
		const double N = Report.Iterations;
		const int64 Empty = int64(Report.Points.Num()) * Report.Iterations - Report.TotalPlacements
			- Report.Outcomes.FindRef(Tags::PointDisabled()) - Report.Outcomes.FindRef(Tags::PointInvalid());
		UE_LOG(LogTaggedSpawn, Display, TEXT("Simulation seed=%d rounds=%d budget=%d avg placed=%.2f spent=%.2f remaining=%.2f"),
			Report.FirstSeed, Report.Iterations, Report.LevelBudget, Report.TotalPlacements / N,
			Report.TotalCost / N, Report.UnspentBudget / N);

		FString Zones = TEXT("Zone,ActivePoints,AvgInitial,AvgTransfer,AvgBudget,AvgSpent,AvgRemaining,AvgPlaced,FillPct,SpentPct\r\n");
		FString Types = TEXT("Zone,Type,AvgPlaced\r\n");
		FString Items = TEXT("Zone,SpawnID,RoundsWithItem,ChancePct,AvgCopies,MinCopies,MaxCopies\r\n");
		FString Points = TEXT("PointID,Label,Zone,Type,FilledRounds,FillPct,Spawned,Requested,Chance,NoMatch,Budget,Limit,Disabled,Invalid\r\n");
		FString Outcomes = TEXT("Seed,Rounds,LevelBudget,Outcome,Count,ShareOfActiveEmptyPct\r\n");
		TArray<FName> IDs;
		Report.CopiesByID.GetKeys(IDs);
		IDs.Sort(FNameLexicalLess());
		for (FName ID : IDs)
		{
			const auto Rounds = Report.RoundsWithID.FindChecked(ID);
			const double Probability = Percent(Rounds, Report.Iterations);
			const double Average = Report.CopiesByID.FindChecked(ID) / N;
			const int32 Min = Report.MinCopies.FindChecked(ID), Max = Report.MaxCopies.FindChecked(ID);
			UE_LOG(LogTaggedSpawn, Display, TEXT("Item %s chance=%.2f%% avg=%.2f min=%d max=%d"), *ID.ToString(), Probability, Average, Min, Max);
			if (bCSV) Items.Appendf(TEXT(",%s,%d,%.4f,%.4f,%d,%d\r\n"), *Quote(ID.ToString()), Rounds, Probability, Average, Min, Max);
		}
		for (const auto& Pair : Report.Zones)
		{
			const auto& Z = Pair.Value;
			const int64 Spent = Z.AfterBonuses - Z.Remaining;
			const double Fill = Percent(Z.Placements, int64(Z.ActivePoints) * Report.Iterations);
			UE_LOG(LogTaggedSpawn, Display, TEXT("Zone %s avg budget=%.2f spent=%.2f remaining=%.2f fill=%.2f%%"),
				*Pair.Key.ToString(), Z.AfterBonuses / N, Spent / N, Z.Remaining / N, Fill);
			if (!bCSV) continue;
			const FString Name = Quote(Pair.Key.ToString());
			Zones.Appendf(TEXT("%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\r\n"), *Name, Z.ActivePoints,
				Z.Initial / N, (Z.AfterBonuses - Z.Initial) / N, Z.AfterBonuses / N, Spent / N, Z.Remaining / N,
				Z.Placements / N, Fill, Percent(Spent, Z.AfterBonuses));
			for (const auto& Type : Z.ByType)
			{
				Types.Appendf(TEXT("%s,%s,%.4f\r\n"), *Name, *Quote(Type.Key.ToString()), Type.Value / N);
			}
			for (FName ID : IDs)
			{
				const int32 Rounds = Z.RoundsWithID.FindRef(ID);
				Items.Appendf(TEXT("%s,%s,%d,%.4f,%.4f,%d,%d\r\n"), *Name, *Quote(ID.ToString()), Rounds,
					Percent(Rounds, Report.Iterations), Z.CopiesByID.FindRef(ID) / N, Z.MinCopies.FindRef(ID), Z.MaxCopies.FindRef(ID));
			}
		}
		for (const auto& Pair : Report.Outcomes)
		{
			const auto Tag = Pair.Key;
			const bool bEmpty = Tag == Tags::PointChance() || Tag == Tags::PointNoMatch() ||
				Tag == Tags::PointLimit() || Tag == Tags::PointBudget();
			const FString Share = bEmpty ? FString::Printf(TEXT("%.4f"), Percent(Pair.Value, Empty)) : FString();
			UE_LOG(LogTaggedSpawn, Display, TEXT("%s count=%lld %s"), *Tag.ToString(), Pair.Value,
				bEmpty ? *(Share + TEXT("% of active empty points")) : TEXT(""));
			if (bCSV) Outcomes.Appendf(TEXT("%d,%d,%d,%s,%lld,%s\r\n"), Report.FirstSeed, Report.Iterations,
				Report.LevelBudget, *Tag.ToString(), Pair.Value, *Share);
		}
		if (!bCSV) return;
		for (const auto& P : Report.Points)
		{
			Points.Appendf(TEXT("%s,%s,%s,%s,%d,%.4f"), *P.PointID.ToString(), *Quote(P.Label), *Quote(P.ZoneID.ToString()),
				*Quote(P.SpawnType.ToString()), P.FilledRounds, Percent(P.FilledRounds, Report.Iterations));
			for (auto Tag : {Tags::PointSpawned(), Tags::PointRequested(), Tags::PointChance(), Tags::PointNoMatch(),
				Tags::PointBudget(), Tags::PointLimit(), Tags::PointDisabled(), Tags::PointInvalid()})
			{
				Points.Appendf(TEXT(",%d"), P.Outcomes.FindRef(Tag));
			}
			Points += TEXT("\r\n");
		}
		const FString Directory = FPaths::ProjectSavedDir() / TEXT("TaggedSpawn") /
			(FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S-")) + FGuid::NewGuid().ToString().Left(8));
		auto Save = [&](const TCHAR* File, const FString& Data)
		{
			return FFileHelper::SaveStringToFile(Data, *(Directory / File), FFileHelper::EEncodingOptions::ForceUTF8);
		};
		if (IFileManager::Get().MakeDirectory(*Directory, true) && Save(TEXT("Zones.csv"), Zones) &&
			Save(TEXT("Items.csv"), Items) && Save(TEXT("Points.csv"), Points) &&
			Save(TEXT("Outcomes.csv"), Outcomes) && Save(TEXT("Types.csv"), Types))
		{
			UE_LOG(LogTaggedSpawn, Display, TEXT("Simulation CSV: %s"), *Directory);
		}
		else UE_LOG(LogTaggedSpawn, Warning, TEXT("Could not write all simulation CSV files to %s"), *Directory);
	}
}

void UTaggedSpawnDirectorComponent::SimulationCommand(const TArray<FString>& Args)
{
	using namespace TaggedSpawn::Simulation;
	if (!IsServer()) return;
	auto& Timers = GetWorld()->GetTimerManager();
	if (Args.Num() == 1 && Args[0].Equals(TEXT("stop"), ESearchCase::IgnoreCase))
	{
		Timers.ClearTimer(SimulationTimer);
		UE_LOG(LogTaggedSpawn, Display, TEXT("Simulation stopped"));
		return;
	}
	if (Timers.IsTimerActive(SimulationTimer))
	{
		UE_LOG(LogTaggedSpawn, Warning, TEXT("Simulation running. Use TaggedSpawn.Simulate stop first"));
		return;
	}
	const bool bCSV = !Args.IsEmpty() && Args.Last().Equals(TEXT("csv"), ESearchCase::IgnoreCase);
	const int32 Count = Args.Num() - int32(bCSV);
	FTaggedSpawnGenerate Options;
	Options.Seed = LastResult.Seed;
	Options.bOverrideLevelBudget = LastResult.Status.IsValid() && GenerationState == TaggedSpawn::Tags::StateCompleted();
	Options.LevelBudget = LastResult.LevelBudget;
	int32 Iterations = 0;
	auto Parse = [&](int32 Index, int32& Value)
	{
		const auto& Arg = Args[Index];
		const FString Digits = Arg.StartsWith(TEXT("-")) ? Arg.Mid(1) : Arg;
		if (Digits.IsEmpty() || Digits.Len() > 10) return false;
		for (TCHAR Char : Digits) if (!FChar::IsDigit(Char)) return false;
		const int64 Number = FCString::Atoi64(*Arg);
		if (Number > MAX_int32 || Number < MIN_int32) return false;
		Value = static_cast<int32>(Number);
		return true;
	};
	if (Count < 1 || Count > 3 || !Parse(0, Iterations) || Iterations <= 0 ||
		(Count >= 2 && !Parse(1, Options.Seed)) || (Count == 3 && !Parse(2, Options.LevelBudget)))
	{
		UE_LOG(LogTaggedSpawn, Warning, TEXT("TaggedSpawn.Simulate <rounds> [seed] [budget] [csv] | stop"));
		return;
	}
	if (Count == 3) Options.bOverrideLevelBudget = true;
	FResolved Data;
	TArray<FString> Errors;
	if (!Collect(Options, Data, Errors))
	{
		for (const auto& Error : Errors) UE_LOG(LogTaggedSpawn, Warning, TEXT("%s"), *Error);
		return;
	}
	auto Run = MakeShared<FRun>(MoveTemp(Data.Input), Iterations);
	UE_LOG(LogTaggedSpawn, Display, TEXT("Starting simulation of %d rounds"), Iterations);
	FTimerManagerTimerParameters Params;
	Params.bLoop = true;
	Params.bMaxOncePerFrame = true;
	Timers.SetTimer(SimulationTimer, FTimerDelegate::CreateWeakLambda(this, [this, Run, bCSV]()
	{
		// Yield between plans. One large plan can still exceed this slice.
		const double Until = FPlatformTime::Seconds() + 0.004;
		do { Run->Advance(); } while (!Run->Done() && FPlatformTime::Seconds() < Until);
		if (!Run->Done()) return;
		if (Run->Report.Errors.IsEmpty()) Publish(Run->Report, bCSV);
		for (const auto& Error : Run->Report.Errors) UE_LOG(LogTaggedSpawn, Warning, TEXT("%s"), *Error);
		GetWorld()->GetTimerManager().ClearTimer(SimulationTimer);
	}), 0.01f, Params);
}
#endif
