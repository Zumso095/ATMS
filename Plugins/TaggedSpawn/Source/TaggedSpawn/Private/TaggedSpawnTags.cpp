#include "TaggedSpawnTags.h"
#include "TaggedSpawnValidationSettings.h"

const UTaggedSpawnValidationSettings& FTaggedSpawnSettings::GetTagValidation() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (const auto* Override = TestValidation.Get())
	{
		return *Override;
	}
#endif
	return *GetDefault<UTaggedSpawnValidationSettings>();
}

namespace TaggedSpawn::Validation
{
	static FString CheckTag(const TCHAR* Field, FGameplayTag Tag, const FGameplayTagContainer& Roots)
	{
		for (FGameplayTag Root : Roots)
		{
			if (Tag != Root && Tag.MatchesTag(Root))
			{
				return {};
			}
		}
		return FString::Printf(TEXT("%s: '%s' must be a child of [%s]"), Field, *Tag.ToString(),
			Roots.IsEmpty() ? TEXT("no roots configured") : *Roots.ToStringSimple());
	}

	static FString CheckMap(const TCHAR* Field, const TMap<FGameplayTag, float>& Weights,
		const FGameplayTagContainer& Roots)
	{
		for (const auto& Pair : Weights)
		{
			FString Error = CheckTag(Field, Pair.Key, Roots);
			if (!Error.IsEmpty()) return Error;
		}
		return {};
	}

	static FString CheckContainer(const TCHAR* Field, const FGameplayTagContainer& Tags,
		const FGameplayTagContainer& Roots)
	{
		for (FGameplayTag Tag : Tags)
		{
			FString Error = CheckTag(Field, Tag, Roots);
			if (!Error.IsEmpty()) return Error;
		}
		return {};
	}

	static FGameplayTagContainer AllCategories(const UTaggedSpawnValidationSettings& Settings)
	{
		FGameplayTagContainer Roots;
		for (const auto& Pair : Settings.CategoryRootsByType)
		{
			Roots.AppendTags(Pair.Value);
		}
		return Roots;
	}

	static FString CheckSingleTags(const UTaggedSpawnValidationSettings& Settings,
		FGameplayTag Value, FGameplayTag Placement)
	{
		if (Value.IsValid())
		{
			FString Error = CheckTag(TEXT("ValueTag"), Value, Settings.ValueRoots);
			if (!Error.IsEmpty()) return Error;
		}
		return Placement.IsValid() ? CheckTag(TEXT("PlacementTag"), Placement, Settings.PlacementRoots) : FString();
	}
}

FString UTaggedSpawnValidationSettings::CheckType(FGameplayTag Type) const
{
	if (!bEnableValidation) return {};
	FString Error = TaggedSpawn::Validation::CheckTag(TEXT("SpawnType"), Type, SpawnTypeRoots);
	if (!Error.IsEmpty()) return Error;
	const FGameplayTagContainer* Roots = CategoryRootsByType.Find(Type);
	if (!Roots || Roots->IsEmpty())
	{
		return FString::Printf(TEXT("CategoryRootsByType: missing category roots for '%s'"), *Type.ToString());
	}
	return {};
}

FString UTaggedSpawnValidationSettings::CheckMultipliers(const TMap<FGameplayTag, float>& Weights, FGameplayTag Type) const
{
	if (!bEnableValidation || Weights.IsEmpty()) return {};
	const FGameplayTagContainer* Categories = CategoryRootsByType.Find(Type);
	FGameplayTagContainer Roots = Categories ? *Categories : TaggedSpawn::Validation::AllCategories(*this);
	Roots.AppendTags(SizeRoots);
	Roots.AppendTags(ValueRoots);
	Roots.AppendTags(PlacementRoots);
	return TaggedSpawn::Validation::CheckMap(TEXT("TagMultipliers"), Weights, Roots);
}

FString UTaggedSpawnValidationSettings::CheckSettings(const FTaggedSpawnSettings& Settings) const
{
	if (!bEnableValidation) return {};
	for (const auto& Pair : Settings.TypeRules)
	{
		FString Error = CheckType(Pair.Key);
		if (Error.IsEmpty()) Error = CheckMultipliers(Pair.Value.TagMultipliers, Pair.Key);
		if (!Error.IsEmpty())
		{
			return FString::Printf(TEXT("TypeRules[%s] %s"), *Pair.Key.ToString(), *Error);
		}
	}
	return CheckMultipliers(Settings.TagMultipliers);
}

FString UTaggedSpawnValidationSettings::CheckEntryTags(const FTaggedSpawnEntry& Entry) const
{
	if (!bEnableValidation) return {};
	using namespace TaggedSpawn::Validation;
	// Standalone Data Tables do not have a type. Sources supplies it during catalog validation.
	const FGameplayTagContainer* Categories = CategoryRootsByType.Find(Entry.SpawnType);
	if (Entry.SpawnType.IsValid() && !Categories) return CheckType(Entry.SpawnType);
	FString Error = CheckMap(TEXT("CategoryWeights"), Entry.CategoryWeights,
		Categories ? *Categories : AllCategories(*this));
	if (Error.IsEmpty()) Error = CheckMap(TEXT("SizeWeights"), Entry.SizeWeights, SizeRoots);
	if (Error.IsEmpty()) Error = CheckSingleTags(*this, Entry.ValueTag, Entry.PlacementTag);
	return Error;
}

FString UTaggedSpawnValidationSettings::CheckPointTags(const FTaggedSpawnPointSettings& Point) const
{
	if (!bEnableValidation) return {};
	using namespace TaggedSpawn::Validation;
	FString Error = CheckType(Point.SpawnType);
	if (!Error.IsEmpty()) return Error;
	Error = CheckContainer(TEXT("CategoryTags"), Point.CategoryTags, CategoryRootsByType.FindChecked(Point.SpawnType));
	if (Error.IsEmpty()) Error = CheckContainer(TEXT("SizeTags"), Point.SizeTags, SizeRoots);
	if (Error.IsEmpty()) Error = CheckSingleTags(*this, Point.ValueTag, Point.PlacementTag);
	return Error;
}

FString UTaggedSpawnValidationSettings::CheckZoneTags(const FTaggedSpawnZoneData& Zone) const
{
	if (!bEnableValidation) return {};
	FString Error = TaggedSpawn::Validation::CheckContainer(TEXT("ZoneTags"), Zone.ZoneTags, ZoneRoots);
	return Error.IsEmpty() ? CheckMultipliers(Zone.TagMultipliers) : Error;
}

namespace TaggedSpawn
{
	bool ValidWeights(const TMap<FGameplayTag, float>& Weights)
	{
		for (const auto& Pair : Weights)
		{
			if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.f)
			{
				return false;
			}
		}
		return true;
	}

	const TCHAR* CheckEntry(const FTaggedSpawnEntry& Entry, const FTaggedSpawnTypeRules& Rules)
	{
		if (Entry.CategoryWeights.IsEmpty() || Entry.CategoryWeights.Num() > 5 || !ValidWeights(Entry.CategoryWeights))
		{
			return TEXT("expected 1 to 5 valid weighted categories");
		}
		if (!FMath::IsFinite(Entry.BaseWeight) || Entry.BaseWeight <= 0 || Entry.MaxPerZone < 0)
		{
			return TEXT("base weight must be positive and the zone limit non-negative");
		}
		if (Rules.bRequireSize != !Entry.SizeWeights.IsEmpty() || !ValidWeights(Entry.SizeWeights))
		{
			return TEXT("size weights do not match type rules");
		}
		if (Rules.bRequirePlacement != Entry.PlacementTag.IsValid() || Entry.PlacementWeight < 0 ||
			!FMath::IsFinite(Entry.PlacementWeight) || (!Rules.bRequirePlacement && Entry.PlacementWeight != 0))
		{
			return TEXT("invalid placement tag or weight");
		}
		if (Rules.bUseValueWeight != Entry.ValueTag.IsValid())
		{
			return TEXT("value tag does not match type rules");
		}
		if (Entry.ZoneBudgetBonus < 0 || (Entry.ZoneBudgetBonus > 0 && !Rules.bCanModifyZoneBudget))
		{
			return TEXT("invalid zone budget bonus for this type");
		}
		return nullptr;
	}

	const TCHAR* CheckPoint(const FTaggedSpawnPointSettings& Point, const FTaggedSpawnTypeRules& Rules)
	{
		if (!FMath::IsFinite(Point.SpawnChance) || Point.SpawnChance < 0 || Point.SpawnChance > 1)
		{
			return TEXT("spawn chance must be in [0, 1]");
		}
		if (Point.CategoryTags.IsEmpty() || Rules.bRequireSize != !Point.SizeTags.IsEmpty() ||
			Rules.bRequirePlacement != Point.PlacementTag.IsValid() || Rules.bUseValueWeight != Point.ValueTag.IsValid())
		{
			return TEXT("missing categories or incompatible size, placement or value tags");
		}
		return nullptr;
	}

	FString CheckEntry(const FTaggedSpawnEntry& Entry, const FTaggedSpawnTypeRules& Rules,
		const UTaggedSpawnValidationSettings& Validation)
	{
		FString Error = Validation.CheckEntryTags(Entry);
		if (!Error.IsEmpty()) return Error;
		const TCHAR* Problem = CheckEntry(Entry, Rules);
		return Problem ? FString(Problem) : FString();
	}

	FString CheckPoint(const FTaggedSpawnPointSettings& Point, const FTaggedSpawnTypeRules& Rules,
		const UTaggedSpawnValidationSettings& Validation)
	{
		FString Error = Validation.CheckPointTags(Point);
		if (!Error.IsEmpty()) return Error;
		const TCHAR* Problem = CheckPoint(Point, Rules);
		return Problem ? FString(Problem) : FString();
	}

	static double Multiplier(const TMap<FGameplayTag, float>& Multipliers, FGameplayTag Tag)
	{
		const float* Value = Multipliers.Find(Tag);
		return Value ? *Value : 1.0;
	}

	double CandidateWeight(const FTaggedSpawnEntry& Entry, const FTaggedSpawnPointSettings& Point,
		const FTaggedSpawnZoneData& Zone, const FTaggedSpawnSettings& Settings)
	{
		const FTaggedSpawnTypeRules* Rules = Settings.TypeRules.Find(Entry.SpawnType);
		if (!Rules || Entry.SpawnType != Point.SpawnType ||
			(Rules->bRequirePlacement && Entry.PlacementTag != Point.PlacementTag))
		{
			return 0;
		}
		auto Contribution = [&](FGameplayTag Tag, double Weight)
		{
			return Weight * Multiplier(Settings.TagMultipliers, Tag) *
				Multiplier(Rules->TagMultipliers, Tag) * Multiplier(Zone.TagMultipliers, Tag);
		};

		double Total = Entry.BaseWeight;
		auto AddMatches = [&](const TMap<FGameplayTag, float>& Weights, const FGameplayTagContainer& Tags)
		{
			// Sum in lexical order even when the input table was assembled in a different order.
			TArray<FGameplayTag, TInlineAllocator<8>> Matches;
			for (const auto& Pair : Weights)
			{
				if (Tags.HasTagExact(Pair.Key))
				{
					Matches.Add(Pair.Key);
				}
			}
			Matches.Sort([](FGameplayTag A, FGameplayTag B) { return A.GetTagName().LexicalLess(B.GetTagName()); });
			for (FGameplayTag Tag : Matches)
			{
				Total += Contribution(Tag, Weights.FindChecked(Tag));
			}
			return !Matches.IsEmpty();
		};

		if (!AddMatches(Entry.CategoryWeights, Point.CategoryTags) ||
			(Rules->bRequireSize && !AddMatches(Entry.SizeWeights, Point.SizeTags)))
		{
			return 0;
		}
		if (Rules->bRequirePlacement)
		{
			Total += Contribution(Entry.PlacementTag, Entry.PlacementWeight);
		}
		if (Rules->bUseValueWeight && Entry.ValueTag == Point.ValueTag)
		{
			Total += Contribution(Entry.ValueTag, Settings.ValueMatchWeight);
		}
		return Total;
	}
}

namespace TaggedSpawn::Tags
{
	FGameplayTag MessageRequest() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Message.Request")); }
	FGameplayTag MessageModifier() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Message.Modifier")); }
	FGameplayTag MessageGenerate() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Message.Generate")); }
	FGameplayTag MessageRequestResult() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Message.RequestResult")); }
	FGameplayTag MessageCompleted() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Message.Completed")); }
	FGameplayTag RequestAdditional() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Request.Additional")); }
	FGameplayTag RequestEnsureMinimum() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Request.EnsureMinimum")); }
	FGameplayTag ResultSuccess() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Result.Success")); }
	FGameplayTag ResultPartialSuccess() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Result.PartialSuccess")); }
	FGameplayTag ResultFailed() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Result.Failed")); }
	FGameplayTag StateIdle() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.State.Idle")); }
	FGameplayTag StateCollectingRequests() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.State.CollectingRequests")); }
	FGameplayTag StateGenerating() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.State.Generating")); }
	FGameplayTag StateSpawning() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.State.Spawning")); }
	FGameplayTag StateCompleted() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.State.Completed")); }
	FGameplayTag StateFailed() { return FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.State.Failed")); }
	FGameplayTag PointSpawned() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.Spawned")); return Tag; }
	FGameplayTag PointRequested() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.Requested")); return Tag; }
	FGameplayTag PointChance() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.Chance")); return Tag; }
	FGameplayTag PointNoMatch() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.NoMatch")); return Tag; }
	FGameplayTag PointBudget() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.Budget")); return Tag; }
	FGameplayTag PointLimit() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.Limit")); return Tag; }
	FGameplayTag PointDisabled() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.Disabled")); return Tag; }
	FGameplayTag PointInvalid() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.Invalid")); return Tag; }
	FGameplayTag PointFailed() { static const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("TaggedSpawn.Point.Failed")); return Tag; }
}
