#include "AI/LomIdleProfile.h"

float ULomIdleProfile::CollectLocalOptions(const ULomIdleActivityComponent& User, double Now, TArray<int32>& OutIndices) const
{
	OutIndices.Reset();
	float Total = 0.f;
	for (int32 Index = 0; Index < Options.Num(); ++Index)
	{
		const FLomIdleOption& Option = Options[Index];
		if (User.CanUse(Option, Now) && (!bAvoidImmediateRepeat || Option.Activity != User.LastChoice))
		{
			OutIndices.Add(Index);
			Total += Option.Weight;
		}
	}
	if (OutIndices.IsEmpty() && bAvoidImmediateRepeat && User.LastChoice.IsValid())
	{
		const int32 Repeat = Options.IndexOfByPredicate([&](const FLomIdleOption& Option)
		{
			return Option.Activity == User.LastChoice && User.CanUse(Option, Now);
		});
		if (Repeat != INDEX_NONE)
		{
			OutIndices.Add(Repeat);
			Total = Options[Repeat].Weight;
		}
	}
	return Total;
}

float ULomIdleProfile::ScoreSlot(const FGameplayTagContainer& Tags, double Distance, FGameplayTag& OutCategory) const
{
	OutCategory = FGameplayTag();
	if (SearchRadius <= 0.f || Distance > SearchRadius)
	{
		return 0.f;
	}
	float Weight = Preferences.IsEmpty() ? 1.f : 0.f;
	for (const FLomIdleObjectPreference& Rule : Preferences)
	{
		if (Rule.Weight > Weight && Tags.HasTag(Rule.Category))
		{
			Weight = Rule.Weight;
			OutCategory = Rule.Category;
		}
	}
	return Weight / (1.f + FMath::Max(0.f, DistanceBias) * float(Distance / SearchRadius));
}
