#pragma once

#include "TaggedSpawnTypes.h"

/** Pure planner. No world queries, asset loading or actor creation. */
class TAGGEDSPAWN_API FTaggedSpawnGenerator
{
public:
	static FTaggedSpawnPlan Generate(const FTaggedSpawnGenerationInput& Input, bool bCollectTrace = false);
	static FTaggedSpawnSimulation Simulate(FTaggedSpawnGenerationInput Input, int32 Iterations);

	static bool Matches(const FTaggedSpawnRequest& Request, const FTaggedSpawnEntry& Entry, const FTaggedSpawnZoneData& Zone);
	static FGameplayTagContainer GetTags(const FTaggedSpawnEntry& Entry);
};
