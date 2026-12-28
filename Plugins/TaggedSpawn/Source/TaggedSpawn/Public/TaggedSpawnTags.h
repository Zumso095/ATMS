#pragma once

#include "TaggedSpawnTypes.h"

namespace TaggedSpawn
{
	TAGGEDSPAWN_API bool ValidWeights(const TMap<FGameplayTag, float>& Weights);
	/** Returns a description of the first issue, or nullptr. Price resolution is a separate step. */
	TAGGEDSPAWN_API const TCHAR* CheckEntry(const FTaggedSpawnEntry& Entry, const FTaggedSpawnTypeRules& Rules);
	TAGGEDSPAWN_API const TCHAR* CheckPoint(const FTaggedSpawnPointSettings& Point, const FTaggedSpawnTypeRules& Rules);
	/** Combine project tag branches with structural checks. An empty string means valid. */
	TAGGEDSPAWN_API FString CheckEntry(const FTaggedSpawnEntry& Entry, const FTaggedSpawnTypeRules& Rules,
		const UTaggedSpawnValidationSettings& Validation);
	TAGGEDSPAWN_API FString CheckPoint(const FTaggedSpawnPointSettings& Point, const FTaggedSpawnTypeRules& Rules,
		const UTaggedSpawnValidationSettings& Validation);

	/** Exact tag matching. Zero means incompatible. All compatible entries have positive base weight. */
	TAGGEDSPAWN_API double CandidateWeight(const FTaggedSpawnEntry& Entry, const FTaggedSpawnPointSettings& Point,
		const FTaggedSpawnZoneData& Zone, const FTaggedSpawnSettings& Settings);
}

namespace TaggedSpawn::Tags
{
	TAGGEDSPAWN_API FGameplayTag MessageRequest();
	TAGGEDSPAWN_API FGameplayTag MessageModifier();
	TAGGEDSPAWN_API FGameplayTag MessageGenerate();
	TAGGEDSPAWN_API FGameplayTag MessageRequestResult();
	TAGGEDSPAWN_API FGameplayTag MessageCompleted();
	TAGGEDSPAWN_API FGameplayTag RequestAdditional();
	TAGGEDSPAWN_API FGameplayTag RequestEnsureMinimum();
	TAGGEDSPAWN_API FGameplayTag ResultSuccess();
	TAGGEDSPAWN_API FGameplayTag ResultPartialSuccess();
	TAGGEDSPAWN_API FGameplayTag ResultFailed();
	TAGGEDSPAWN_API FGameplayTag StateIdle();
	TAGGEDSPAWN_API FGameplayTag StateCollectingRequests();
	TAGGEDSPAWN_API FGameplayTag StateGenerating();
	TAGGEDSPAWN_API FGameplayTag StateSpawning();
	TAGGEDSPAWN_API FGameplayTag StateCompleted();
	TAGGEDSPAWN_API FGameplayTag StateFailed();
	TAGGEDSPAWN_API FGameplayTag PointSpawned();
	TAGGEDSPAWN_API FGameplayTag PointRequested();
	TAGGEDSPAWN_API FGameplayTag PointChance();
	TAGGEDSPAWN_API FGameplayTag PointNoMatch();
	TAGGEDSPAWN_API FGameplayTag PointBudget();
	TAGGEDSPAWN_API FGameplayTag PointLimit();
	TAGGEDSPAWN_API FGameplayTag PointDisabled();
	TAGGEDSPAWN_API FGameplayTag PointInvalid();
	TAGGEDSPAWN_API FGameplayTag PointFailed();
}
