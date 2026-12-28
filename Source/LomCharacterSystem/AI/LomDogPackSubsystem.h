#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "LomDogPackSubsystem.generated.h"

class ALomDogAIController;

struct FLomDogBid
{
	int32 Dog;
	int32 Player;
	double Score;
	bool bLocked;
	// Only affects a live pursuit. Shared sightings and flank positions use raw scores.
	double Retention = 0.;
	bool bDeferForRotation = false;
};

/** World-local server coordination. Locks for committed attacks take priority over threat scores. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomDogPackSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	void Join(ALomDogAIController* AI);
	void Leave(ALomDogAIController* AI);
	APawn* Select(ALomDogAIController& AI, bool& bLead, int32& Position);
	/** Fallback for a guard without a personal bid. Only confirmed leaders supply positions. */
	static int32 SharedPlayer(const TMap<int32,int32>& Allocation, TConstArrayView<FLomDogBid> Bids);
	static TMap<int32,int32> Match(TArray<FLomDogBid> Bids);
private:
	TArray<TWeakObjectPtr<ALomDogAIController>> Dogs;
};
