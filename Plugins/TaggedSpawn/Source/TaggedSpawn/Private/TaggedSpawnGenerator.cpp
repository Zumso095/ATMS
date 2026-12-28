#include "TaggedSpawnGenerator.h"
#include "TaggedSpawnTags.h"
#include "TaggedSpawnValidationSettings.h"
#include "Math/RandomStream.h"

namespace TaggedSpawn::Private
{
	struct FZone
	{
		const FTaggedSpawnZoneData* Data = nullptr;
		int64 Bonus = 0;
		FTaggedSpawnZoneBudget Budget;
		TMap<FName, int32> Counts;
	};

	struct FPhase
	{
		FGameplayTag Type;
		const FTaggedSpawnTypeRules* Rules = nullptr;
		TArray<const FTaggedSpawnEntry*> Entries;
		TArray<const FTaggedSpawnPointData*> Points;
		TMap<FName, FTaggedSpawnZoneData> ModifiedZones;
		TMap<FName, double> ChanceFactors;
	};

	static bool Prepare(const FTaggedSpawnGenerationInput& Input, TArray<FZone>& Zones,
		TArray<FPhase>& Phases, FTaggedSpawnPlan& Plan)
	{
		const FTaggedSpawnSettings& Settings = Input.Settings;
		const auto& Validation = Settings.GetTagValidation();
		const FString SettingsError = Validation.CheckSettings(Settings);
		if (!SettingsError.IsEmpty())
		{
			Plan.Errors.Add(SettingsError);
			return false;
		}
		if (Input.Zones.IsEmpty() || Settings.TypeRules.IsEmpty() || Settings.LevelBudget < 0 ||
			!ValidWeights(Settings.TagMultipliers) || !FMath::IsFinite(Settings.ValueMatchWeight) ||
			Settings.ValueMatchWeight < 0)
		{
			Plan.Errors.Add(TEXT("Invalid level settings, missing zones or missing type rules"));
			return false;
		}
		TMap<FGameplayTag, int32> PhaseIndices;
		TOptional<int32> FirstSpendingOrder;
		for (const auto& Pair : Settings.TypeRules)
		{
			if (!Pair.Key.IsValid() || !ValidWeights(Pair.Value.TagMultipliers))
			{
				Plan.Errors.Add(TEXT("Invalid spawn type or type multiplier"));
				continue;
			}
			if (Pair.Value.bConsumesBudget && (!FirstSpendingOrder.IsSet() ||
				Pair.Value.GenerationOrder < FirstSpendingOrder.GetValue()))
			{
				FirstSpendingOrder = Pair.Value.GenerationOrder;
			}
			PhaseIndices.Add(Pair.Key, Phases.Num());
			FPhase& Phase = Phases.AddDefaulted_GetRef();
			Phase.Type = Pair.Key;
			Phase.Rules = &Pair.Value;
		}

		TSet<FName> ZoneIDs;
		for (const FTaggedSpawnZoneData& Data : Input.Zones)
		{
			const FString TagError = Validation.CheckZoneTags(Data);
			if (!TagError.IsEmpty())
			{
				Plan.Errors.Add(FString::Printf(TEXT("Zone %s: %s"), *Data.ZoneID.ToString(), *TagError));
				continue;
			}
			if (Data.ZoneID.IsNone() || ZoneIDs.Contains(Data.ZoneID) || !ValidWeights(Data.TagMultipliers) ||
				!FMath::IsFinite(Data.BudgetWeightMin) || !FMath::IsFinite(Data.BudgetWeightMax) ||
				Data.BudgetWeightMin < 0 || Data.BudgetWeightMax < Data.BudgetWeightMin)
			{
				Plan.Errors.Add(FString::Printf(TEXT("Invalid or duplicate zone: %s"), *Data.ZoneID.ToString()));
				continue;
			}
			ZoneIDs.Add(Data.ZoneID);
			Zones.AddDefaulted_GetRef().Data = &Data;
		}

		TSet<FName> SpawnIDs;
		for (const FTaggedSpawnEntry& Entry : Input.Catalog)
		{
			const int32* Index = PhaseIndices.Find(Entry.SpawnType);
			if (!Index || Entry.SpawnID.IsNone() || SpawnIDs.Contains(Entry.SpawnID))
			{
				Plan.Errors.Add(FString::Printf(TEXT("Unknown type '%s', missing or duplicate ID: %s"),
					*Entry.SpawnType.ToString(), *Entry.SpawnID.ToString()));
				continue;
			}
			SpawnIDs.Add(Entry.SpawnID);
			FPhase& Phase = Phases[*Index];
			const FString Problem = CheckEntry(Entry, *Phase.Rules, Validation);
			if (!Problem.IsEmpty())
			{
				Plan.Errors.Add(FString::Printf(TEXT("%s: %s"), *Entry.SpawnID.ToString(), *Problem));
			}
			if (Phase.Rules->bConsumesBudget && Entry.Price < 0)
			{
				Plan.Errors.Add(FString::Printf(TEXT("%s: unresolved price"), *Entry.SpawnID.ToString()));
			}
			Phase.Entries.Add(&Entry);
		}

		TSet<FGuid> PointIDs;
		for (int32 Index = 0; Index < Input.Points.Num(); ++Index)
		{
			const auto& Point = Input.Points[Index];
			if (!Plan.Trace.IsEmpty())
			{
				Plan.Trace[Index].Outcome = Point.bEnabled ? Tags::PointInvalid() : Tags::PointDisabled();
			}
			if (!Point.bEnabled || Point.bUnassigned)
			{
				continue;
			}
			if (!Point.PointID.IsValid() || PointIDs.Contains(Point.PointID))
			{
				Plan.Errors.Add(FString::Printf(TEXT("Invalid or duplicate point ID: %s"), *Point.PointID.ToString()));
				continue;
			}
			PointIDs.Add(Point.PointID);
			const int32* PhaseIndex = PhaseIndices.Find(Point.SpawnType);
			FString Problem;
			if (!PhaseIndex)
			{
				Problem = Validation.CheckType(Point.SpawnType);
				if (Problem.IsEmpty())
				{
					Problem = FString::Printf(TEXT("SpawnType '%s' missing from TypeRules"), *Point.SpawnType.ToString());
				}
			}
			else if (!ZoneIDs.Contains(Point.ZoneID) || !Point.Transform.IsValid())
			{
				Problem = TEXT("invalid zone or transform");
			}
			else
			{
				Problem = CheckPoint(Point, *Phases[*PhaseIndex].Rules, Validation);
			}
			if (!Problem.IsEmpty())
			{
				Plan.Warnings.Add(FString::Printf(TEXT("Skipping point %s (%s): %s"), *Point.DebugName,
					*Point.PointID.ToString(), *Problem));
				continue;
			}
			Phases[*PhaseIndex].Points.Add(&Point);
		}

		// No random draws until all identifiers are in a canonical order.
		Zones.Sort([](const FZone& A, const FZone& B) { return A.Data->ZoneID.LexicalLess(B.Data->ZoneID); });
		Phases.Sort([](const FPhase& A, const FPhase& B)
		{
			if (A.Rules->GenerationOrder != B.Rules->GenerationOrder)
			{
				return A.Rules->GenerationOrder < B.Rules->GenerationOrder;
			}
			return A.Type.GetTagName().LexicalLess(B.Type.GetTagName());
		});
		for (FPhase& Phase : Phases)
		{
			if (Phase.Rules->bCanModifyZoneBudget && FirstSpendingOrder.IsSet() &&
				FirstSpendingOrder.GetValue() <= Phase.Rules->GenerationOrder)
			{
				Plan.Errors.Add(TEXT("Budget bonus types must precede spending types"));
			}
			Phase.Entries.Sort([](const FTaggedSpawnEntry& A, const FTaggedSpawnEntry& B)
			{
				return A.SpawnID.LexicalLess(B.SpawnID);
			});
			Phase.Points.Sort([](const FTaggedSpawnPointData& A, const FTaggedSpawnPointData& B)
			{
				return A.PointID < B.PointID;
			});
		}
		return Plan.IsValid();
	}

	// Input order is canonical (ZoneID). Round once, after all transfers in a batch.
	static TArray<int32> SplitBudget(TArray<double> Weights, int32 Budget)
	{
		double Sum = 0;
		for (double Weight : Weights)
		{
			Sum += Weight;
		}
		if (Sum <= 0)
		{
			return {};
		}

		TArray<int32> Shares;
		TArray<int32> Indices;
		int32 Left = Budget;
		for (int32 Index = 0; Index < Weights.Num(); ++Index)
		{
			const double Share = (Weights[Index] / Sum) * Budget;
			const int32 Whole = FMath::FloorToInt32(Share);
			Shares.Add(Whole);
			Weights[Index] = Share - Whole;
			Left -= Whole;
			Indices.Add(Index);
		}
		Indices.Sort([&](int32 A, int32 B)
		{
			return Weights[A] == Weights[B] ? A < B : Weights[A] > Weights[B];
		});
		for (int32 I = 0; I < Left; ++I)
		{
			++Shares[Indices[I]];
		}
		return Shares;
	}

	static bool Allocate(TArray<FZone>& Zones, int32 Budget, FRandomStream& Random)
	{
		TArray<double> Weights;
		for (const FZone& Zone : Zones)
		{
			const double Min = Zone.Data->BudgetWeightMin;
			const double Max = Zone.Data->BudgetWeightMax;
			Weights.Add(Min == Max ? Min : Min + (Max - Min) * Random.GetFraction());
		}
		const TArray<int32> Shares = SplitBudget(MoveTemp(Weights), Budget);
		if (Shares.IsEmpty())
		{
			return false;
		}
		for (int32 I = 0; I < Zones.Num(); ++I)
		{
			auto& Balance = Zones[I].Budget;
			Balance.Initial = Balance.AfterBonuses = Balance.Remaining = Shares[I];
		}
		return true;
	}

	static void ApplyBonuses(TArray<FZone>& Zones)
	{
		if (Zones.Num() < 2 || !Zones.ContainsByPredicate([](const FZone& Zone) { return Zone.Bonus > 0; }))
		{
			return;
		}

		// Only the opening balance can fund other zones. Credits stay separate until settlement.
		struct FTransfer
		{
			double Available = 0;
			double Needed = 0;
			double Credit = 0;
			double PerDonor = 0;
			double PaidFraction = 0;
		};
		TArray<FTransfer> Transfers;
		int32 Total = 0;
		int32 Donors = 0;
		for (FZone& Zone : Zones)
		{
			FTransfer& Transfer = Transfers.AddDefaulted_GetRef();
			Transfer.Available = Zone.Budget.Remaining;
			Transfer.Needed = static_cast<double>(Zone.Bonus);
			Zone.Bonus = 0;
			Total += Zone.Budget.Remaining;
			Donors += Zone.Budget.Remaining > 0 ? 1 : 0;
		}
		while (Donors > 0)
		{
			// Each recipient asks every solvent zone except itself for an equal share.
			double TotalPerDonor = 0;
			for (FTransfer& Transfer : Transfers)
			{
				const int32 Others = Donors - (Transfer.Available > 0 ? 1 : 0);
				Transfer.PerDonor = Others > 0 ? Transfer.Needed / Others : 0;
				TotalPerDonor += Transfer.PerDonor;
			}

			// A short donor pays the same fraction of every claim. Retry only outstanding claims.
			double PaidFractions = 0;
			int32 NextDonors = 0;
			for (FTransfer& Transfer : Transfers)
			{
				const double Due = TotalPerDonor - Transfer.PerDonor;
				const double Paid = FMath::Min(Transfer.Available, Due);
				Transfer.PaidFraction = Due > 0 ? Paid / Due : 0;
				PaidFractions += Transfer.PaidFraction;
				Transfer.Available -= Paid;
				NextDonors += Transfer.Available > 0 ? 1 : 0;
			}
			for (FTransfer& Transfer : Transfers)
			{
				const double Received = Transfer.PerDonor * (PaidFractions - Transfer.PaidFraction);
				Transfer.Credit += Received;
				Transfer.Needed = FMath::Max(0., Transfer.Needed - Received);
			}
			if (NextDonors == Donors)
			{
				break;
			}
			Donors = NextDonors;
		}
		if (Total == 0)
		{
			return;
		}

		TArray<double> Balances;
		for (const FTransfer& Transfer : Transfers)
		{
			Balances.Add(Transfer.Available + Transfer.Credit);
		}
		const TArray<int32> Shares = SplitBudget(MoveTemp(Balances), Total);
		for (int32 I = 0; I < Zones.Num(); ++I)
		{
			auto& Balance = Zones[I].Budget;
			Balance.AfterBonuses += Shares[I] - Balance.Remaining;
			Balance.Remaining = Shares[I];
		}
	}

	struct FCandidate
	{
		const FTaggedSpawnEntry* Entry;
		double UpperBound;
	};

	static bool PrepareModifiers(const FTaggedSpawnGenerationInput& Input, TArray<FPhase>& Phases, FTaggedSpawnPlan& Plan)
	{
		TArray<FTaggedSpawnModifier> Modifiers = Input.Modifiers;
		Modifiers.Sort([](const auto& A, const auto& B) { return A.ModifierID < B.ModifierID; });
		FGuid Last;
		for (const auto& Mod : Modifiers)
		{
			const FString TagError = Input.Settings.GetTagValidation().CheckMultipliers(Mod.TagMultipliers, Mod.AffectedType);
			if (!TagError.IsEmpty())
			{
				Plan.Errors.Add(FString::Printf(TEXT("Modifier %s: %s"), *Mod.ModifierID.ToString(), *TagError));
				return false;
			}
			if (!Mod.ModifierID.IsValid() || Mod.ModifierID == Last || !ValidWeights(Mod.TagMultipliers) ||
				!FMath::IsFinite(Mod.ChanceMultiplier) || Mod.ChanceMultiplier < 0 ||
				(Mod.AffectedType.IsValid() && !Input.Settings.TypeRules.Contains(Mod.AffectedType)))
			{
				Plan.Errors.Add(FString::Printf(TEXT("Invalid or duplicate modifier %s"), *Mod.ModifierID.ToString()));
				return false;
			}
			Last = Mod.ModifierID;
			for (FPhase& Phase : Phases)
			{
				if (Mod.AffectedType.IsValid() && Mod.AffectedType != Phase.Type)
				{
					continue;
				}
				for (const FTaggedSpawnZoneData& Zone : Input.Zones)
				{
					if (!Mod.ZoneQuery.IsEmpty() && !Mod.ZoneQuery.Matches(Zone.ZoneTags))
					{
						continue;
					}
					auto& Effective = Phase.ModifiedZones.FindOrAdd(Zone.ZoneID, Zone);
					double& Chance = Phase.ChanceFactors.FindOrAdd(Zone.ZoneID, 1.0);
					Chance *= Mod.ChanceMultiplier;
					for (const auto& Pair : Mod.TagMultipliers)
					{
						Effective.TagMultipliers.FindOrAdd(Pair.Key, 1.f) *= Pair.Value;
					}
					if (!FMath::IsFinite(Chance) || !ValidWeights(Effective.TagMultipliers))
					{
						Plan.Errors.Add(TEXT("Spawn multiplier overflow"));
						return false;
					}
				}
			}
		}
		return true;
	}

	struct FPlacement
	{
		const FTaggedSpawnSettings& Settings;
		const TArray<FTaggedSpawnPointData>& Points;
		TMap<FName, FZone*>& ByID;
		FRandomStream& Random;
		FTaggedSpawnPlan& Plan;
		TSet<FGuid> Occupied;
		TArray<FCandidate> Candidates;

		void TryPoint(const FPhase& Phase, const FTaggedSpawnPointData& Point, const FTaggedSpawnRequest* Request)
		{
			if (Occupied.Contains(Point.PointID))
			{
				return;
			}
			const double* Factor = Phase.ChanceFactors.Find(Point.ZoneID);
			const double Chance = FMath::Clamp(Point.SpawnChance * (Factor ? *Factor : 1.), 0., 1.);
			// Phase points reference the original input array even after the shuffle.
			auto* Trace = Plan.Trace.IsEmpty() ? nullptr : &Plan.Trace[static_cast<int32>(&Point - Points.GetData())];
			if (Trace) Trace->EffectiveChance = static_cast<float>(Chance);
			if (!Request && Random.GetFraction() >= Chance)
			{
				if (Trace) Trace->Outcome = Tags::PointChance();
				return;
			}
			FZone& Zone = *ByID.FindChecked(Point.ZoneID);
			const auto* Effective = Phase.ModifiedZones.Find(Point.ZoneID);
			const bool bSpend = !Request && Phase.Rules->bConsumesBudget;
			Candidates.Reset();
			double Total = 0;
			bool bOverBudget = false;
			bool bAtLimit = false;
			for (const FTaggedSpawnEntry* Entry : Phase.Entries)
			{
				if ((!Request && Entry->bRequestOnly) ||
					(Request && !FTaggedSpawnGenerator::Matches(*Request, *Entry, *Zone.Data)))
				{
					continue;
				}
				const bool bLimited = Entry->MaxPerZone > 0 && Zone.Counts.FindRef(Entry->SpawnID) >= Entry->MaxPerZone;
				const bool bExpensive = bSpend && Entry->Price > Zone.Budget.Remaining;
				// A rejected item can only explain an empty point if it actually fits.
				if ((bLimited || bExpensive) && (!Trace || Request || !Candidates.IsEmpty() || bOverBudget)) continue;
				const double Weight = CandidateWeight(*Entry, Point, Effective ? *Effective : *Zone.Data, Settings);
				if (Weight > 0)
				{
					if (bLimited || bExpensive)
					{
						bAtLimit |= bLimited;
						bOverBudget |= !bLimited && bExpensive;
						continue;
					}
					Total += Weight;
					Candidates.Add(FCandidate{Entry, Total});
				}
			}
			if (Candidates.IsEmpty())
			{
				// Failed requests never overwrite a point's ordinary outcome.
				if (Trace && !Request)
				{
					Trace->Outcome = bOverBudget ? Tags::PointBudget() : bAtLimit ? Tags::PointLimit() : Tags::PointNoMatch();
				}
				return;
			}
			const double Roll = Random.GetFraction() * Total;
			const FCandidate* Winner = Candidates.FindByPredicate([Roll](const FCandidate& Candidate)
			{
				return Roll < Candidate.UpperBound;
			});
			const FTaggedSpawnEntry& Entry = *Winner->Entry;
			FTaggedSpawnPlanEntry& Placed = Plan.Entries.AddDefaulted_GetRef();
			Placed.PointID = Point.PointID;
			Placed.ZoneID = Point.ZoneID;
			Placed.Transform = Point.Transform;
			Placed.SpawnID = Entry.SpawnID;
			Placed.SpawnType = Entry.SpawnType;
			Placed.Cost = bSpend ? Entry.Price : 0;
			Placed.RequestID = Request ? Request->RequestID : FGuid();
			if (Trace)
			{
				Trace->Outcome = Request ? Tags::PointRequested() : Tags::PointSpawned();
				Trace->SpawnID = Placed.SpawnID;
				Trace->Cost = Placed.Cost;
			}
			Occupied.Add(Point.PointID);
			Zone.Budget.Remaining -= Placed.Cost;
			Zone.Bonus += Entry.ZoneBudgetBonus;
			++Zone.Counts.FindOrAdd(Entry.SpawnID);
		}

		void Reserve(const FTaggedSpawnRequest& Request, const TArray<FPhase>& Phases, int32 Count)
		{
			for (const FPhase& Phase : Phases)
			{
				for (const FTaggedSpawnPointData* Point : Phase.Points)
				{
					if (Count <= 0)
					{
						return;
					}
					const int32 Before = Plan.Entries.Num();
					TryPoint(Phase, *Point, &Request);
					Count -= Plan.Entries.Num() - Before;
				}
			}
			if (Count > 0)
			{
				Plan.Warnings.Add(FString::Printf(TEXT("Request %s short by %d"), *Request.RequestID.ToString(), Count));
			}
		}
	};
}

FTaggedSpawnPlan FTaggedSpawnGenerator::Generate(const FTaggedSpawnGenerationInput& Input, bool bCollectTrace)
{
	using namespace TaggedSpawn::Private;
	FTaggedSpawnPlan Plan;
	if (bCollectTrace) Plan.Trace.SetNum(Input.Points.Num());
	TArray<FPhase> Phases;
	TArray<FZone> Zones;
	if (!Prepare(Input, Zones, Phases, Plan))
	{
		return Plan;
	}
	FRandomStream Random(Input.Seed);
	if (!Allocate(Zones, Input.Settings.LevelBudget, Random))
	{
		Plan.Errors.Add(TEXT("Total zone weight must be positive"));
		return Plan;
	}
	TMap<FName, FZone*> ByID;
	for (FZone& Zone : Zones)
	{
		ByID.Add(Zone.Data->ZoneID, &Zone);
	}

	if (!PrepareModifiers(Input, Phases, Plan))
	{
		return Plan;
	}
	auto Requests = Input.Requests;
	Requests.Sort([](const auto& A, const auto& B)
	{
		return A.Priority == B.Priority ? A.RequestID < B.RequestID : A.Priority > B.Priority;
	});
	TSet<FGuid> RequestIDs;
	for (const auto& Request : Requests)
	{
		if (!Request.RequestID.IsValid() || RequestIDs.Contains(Request.RequestID) || Request.Count <= 0 ||
			(Request.Mode != TaggedSpawn::Tags::RequestAdditional() && Request.Mode != TaggedSpawn::Tags::RequestEnsureMinimum()) ||
			(Request.SpawnID.IsNone() && Request.SpecificClass.IsNull() && Request.RequiredTags.IsEmpty()))
		{
			Plan.Errors.Add(FString::Printf(TEXT("Invalid or duplicate spawn request %s"), *Request.RequestID.ToString()));
			return Plan;
		}
		RequestIDs.Add(Request.RequestID);
	}
	for (FPhase& Phase : Phases)
	{
		for (int32 I = Phase.Points.Num() - 1; I > 0; --I)
		{
			Phase.Points.Swap(I, Random.RandRange(0, I));
		}
	}
	FPlacement Placement{Input.Settings, Input.Points, ByID, Random, Plan, {}, {}};
	for (const auto& Request : Requests)
	{
		if (Request.Mode == TaggedSpawn::Tags::RequestAdditional())
		{
			Placement.Reserve(Request, Phases, Request.Count);
		}
	}
	bool bAllocatedBonuses = false;
	for (FPhase& Phase : Phases)
	{
		if (!bAllocatedBonuses && Phase.Rules->bConsumesBudget)
		{
			ApplyBonuses(Zones);
			bAllocatedBonuses = true;
		}
		for (const auto* Point : Phase.Points)
		{
			Placement.TryPoint(Phase, *Point, nullptr);
		}
	}
	if (!bAllocatedBonuses)
	{
		ApplyBonuses(Zones);
	}
	TMap<FName, const FTaggedSpawnEntry*> Catalog;
	for (const auto& Entry : Input.Catalog)
	{
		Catalog.Add(Entry.SpawnID, &Entry);
	}
	for (const auto& Request : Requests)
	{
		if (Request.Mode == TaggedSpawn::Tags::RequestEnsureMinimum())
		{
			int32 Missing = Request.Count;
			for (const auto& Placed : Plan.Entries)
			{
				if (Matches(Request, *Catalog.FindChecked(Placed.SpawnID), *ByID.FindChecked(Placed.ZoneID)->Data))
				{
					--Missing;
				}
			}
			Placement.Reserve(Request, Phases, Missing);
		}
	}
	// Settle late traps as one batch using only unspent balances.
	ApplyBonuses(Zones);
	for (const FZone& Zone : Zones)
	{
		Plan.Budgets.Add(Zone.Data->ZoneID, Zone.Budget);
	}
	return Plan;
}

FGameplayTagContainer FTaggedSpawnGenerator::GetTags(const FTaggedSpawnEntry& Entry)
{
	FGameplayTagContainer Result = Entry.AdditionalTags;
	Result.AddTag(Entry.SpawnType);
	if (Entry.ValueTag.IsValid()) Result.AddTag(Entry.ValueTag);
	if (Entry.PlacementTag.IsValid()) Result.AddTag(Entry.PlacementTag);
	for (const auto& Pair : Entry.CategoryWeights) Result.AddTag(Pair.Key);
	for (const auto& Pair : Entry.SizeWeights) Result.AddTag(Pair.Key);
	return Result;
}

bool FTaggedSpawnGenerator::Matches(const FTaggedSpawnRequest& Request, const FTaggedSpawnEntry& Entry,
	const FTaggedSpawnZoneData& Zone)
{
	return (Request.SpawnID.IsNone() || Request.SpawnID == Entry.SpawnID)
		&& (Request.SpecificClass.IsNull() || Request.SpecificClass == Entry.SourceClass)
		&& (Request.ZoneQuery.IsEmpty() || Request.ZoneQuery.Matches(Zone.ZoneTags))
		&& (Request.RequiredTags.IsEmpty() || Request.RequiredTags.Matches(GetTags(Entry)));
}

