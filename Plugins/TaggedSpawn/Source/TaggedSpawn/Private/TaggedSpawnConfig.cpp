#include "TaggedSpawnConfig.h"
#include "TaggedSpawnTags.h"
#include "TaggedSpawnValidationSettings.h"
#include "GameFramework/Actor.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

namespace TaggedSpawn::Catalog
{
	static void ReadFields(const FTaggedSpawnValuableRow& Row, FTaggedSpawnCatalogRecord& Record)
	{
		Record.ItemDefinition = Row.ItemDefinition;
		Record.Entry.SizeWeights = Row.SizeWeights;
		Record.Entry.ValueTag = Row.ValueTag;
	}

	static void ReadFields(const FTaggedSpawnTrapRow& Row, FTaggedSpawnCatalogRecord& Record)
	{
		Record.ActorClass = Row.ActorClass;
		Record.Entry.PlacementTag = Row.PlacementTag;
		Record.Entry.PlacementWeight = Row.PlacementWeight;
		Record.Entry.ZoneBudgetBonus = Row.ZoneBudgetBonus;
	}

	static void ReadFields(const FTaggedSpawnHideRow& Row, FTaggedSpawnCatalogRecord& Record)
	{
		Record.ActorClass = Row.ActorClass;
		Record.Entry.SizeWeights = Row.SizeWeights;
	}

#if WITH_EDITOR
	template<typename TRow>
	static EDataValidationResult ValidateRow(const TRow& Row, FDataValidationContext& Context)
	{
		const auto* Validation = GetDefault<UTaggedSpawnValidationSettings>();
		if (!Validation->bEnableValidation) return EDataValidationResult::NotValidated;
		FTaggedSpawnCatalogRecord Record;
		Record.Entry.CategoryWeights = Row.Weights.CategoryWeights;
		ReadFields(Row, Record);
		const FString Error = Validation->CheckEntryTags(Record.Entry);
		if (!Error.IsEmpty())
		{
			Context.AddError(FText::FromString(Error));
			return EDataValidationResult::Invalid;
		}
		return EDataValidationResult::Valid;
	}
#endif
}

#if WITH_EDITOR
EDataValidationResult FTaggedSpawnValuableRow::IsDataValid(FDataValidationContext& Context) const
{
	return TaggedSpawn::Catalog::ValidateRow(*this, Context);
}

EDataValidationResult FTaggedSpawnTrapRow::IsDataValid(FDataValidationContext& Context) const
{
	return TaggedSpawn::Catalog::ValidateRow(*this, Context);
}

EDataValidationResult FTaggedSpawnHideRow::IsDataValid(FDataValidationContext& Context) const
{
	return TaggedSpawn::Catalog::ValidateRow(*this, Context);
}

EDataValidationResult UTaggedSpawnConfig::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult Result = Super::IsDataValid(Context);
	if (IsTemplate()) return Result;
	TArray<FTaggedSpawnCatalogRecord> Records;
	TArray<FString> Errors;
	if (!BuildCatalog(Records, Errors))
	{
		for (const FString& Error : Errors) Context.AddError(FText::FromString(Error));
		return EDataValidationResult::Invalid;
	}
	return Result == EDataValidationResult::Invalid ? Result : EDataValidationResult::Valid;
}
#endif

bool UTaggedSpawnConfig::BuildCatalog(TArray<FTaggedSpawnCatalogRecord>& OutRecords, TArray<FString>& OutErrors) const
{
	OutRecords.Reset();
	OutErrors.Reset();
	const auto& Validation = Settings.GetTagValidation();
	const FString SettingsError = Validation.CheckSettings(Settings);
	if (!SettingsError.IsEmpty())
	{
		OutErrors.Add(FString::Printf(TEXT("%s: %s"), *GetName(), *SettingsError));
		return false;
	}
	TSet<FName> Seen;
	for (const FTaggedSpawnTableSource& Source : Sources)
	{
		const FTaggedSpawnTypeRules* Rules = Settings.TypeRules.Find(Source.SpawnType);
		const UDataTable* Table = Source.Table;
		const FString TypeError = Validation.CheckType(Source.SpawnType);
		if (!TypeError.IsEmpty())
		{
			OutErrors.Add(FString::Printf(TEXT("Sources[%s]: %s"), *GetNameSafe(Table), *TypeError));
			continue;
		}
		if (!IsValid(Table) || !Rules || !Source.SpawnType.IsValid())
		{
			OutErrors.Add(FString::Printf(TEXT("Missing table or unknown spawn type: %s / %s"),
				*GetNameSafe(Table), *Source.SpawnType.ToString()));
			continue;
		}

		const UScriptStruct* Schema = Table->GetRowStruct();
		const bool bItem = Schema && Schema->IsChildOf(FTaggedSpawnValuableRow::StaticStruct());
		const bool bTrap = Schema && Schema->IsChildOf(FTaggedSpawnTrapRow::StaticStruct());
		const bool bHide = Schema && Schema->IsChildOf(FTaggedSpawnHideRow::StaticStruct());
		if (!bItem && !bTrap && !bHide)
		{
			OutErrors.Add(FString::Printf(TEXT("%s: unsupported spawn row type"), *Table->GetName()));
			continue;
		}

		for (const FName ID : Table->GetRowNames())
		{
			const auto* Row = Table->FindRow<FTaggedSpawnRow>(ID, TEXT("TaggedSpawn"));
			if (!Row || ID.IsNone() || Seen.Contains(ID))
			{
				OutErrors.Add(FString::Printf(TEXT("%s: missing or duplicate row %s"), *Table->GetName(), *ID.ToString()));
				continue;
			}
			Seen.Add(ID);
			FTaggedSpawnCatalogRecord& Record = OutRecords.AddDefaulted_GetRef();
			FTaggedSpawnEntry& Entry = Record.Entry;
			static_cast<FTaggedSpawnWeights&>(Entry) = Row->Weights;
			Entry.SpawnID = ID;
			Entry.SpawnType = Source.SpawnType;
			if (bItem)
			{
				TaggedSpawn::Catalog::ReadFields(*static_cast<const FTaggedSpawnValuableRow*>(Row), Record);
			}
			else if (bTrap)
			{
				TaggedSpawn::Catalog::ReadFields(*static_cast<const FTaggedSpawnTrapRow*>(Row), Record);
			}
			else
			{
				TaggedSpawn::Catalog::ReadFields(*static_cast<const FTaggedSpawnHideRow*>(Row), Record);
			}
			if (Record.ActorClass.IsNull() && Record.ItemDefinition.IsNull())
			{
				OutErrors.Add(FString::Printf(TEXT("%s: missing class reference"), *ID.ToString()));
			}
			const FString Problem = TaggedSpawn::CheckEntry(Entry, *Rules, Validation);
			if (!Problem.IsEmpty())
			{
				OutErrors.Add(FString::Printf(TEXT("%s / %s: %s"), *Table->GetName(), *ID.ToString(), *Problem));
			}
		}
	}
	if (OutRecords.IsEmpty())
	{
		OutErrors.Add(TEXT("Empty spawn catalog"));
	}
	if (!OutErrors.IsEmpty())
	{
		OutRecords.Reset();
		return false;
	}
	OutRecords.Sort([](const auto& A, const auto& B) { return A.Entry.SpawnID.LexicalLess(B.Entry.SpawnID); });
	return true;
}
