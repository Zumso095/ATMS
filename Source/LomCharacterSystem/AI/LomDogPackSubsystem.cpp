#include "AI/LomDogPackSubsystem.h"
#include "AI/LomDogAIController.h"
#include "AI/LomDogCharacter.h"

void ULomDogPackSubsystem::Join(ALomDogAIController* AI)
{
	Dogs.RemoveAll([](const auto& Dog){ return !Dog.IsValid(); });
	if (AI && AI->HasAuthority()) Dogs.AddUnique(AI);
}

void ULomDogPackSubsystem::Leave(ALomDogAIController* AI)
{
	Dogs.RemoveAll([AI](const auto& Dog){ return !Dog.IsValid() || Dog.Get() == AI; });
}

TMap<int32,int32> ULomDogPackSubsystem::Match(TArray<FLomDogBid> Bids)
{
	Bids.StableSort([](const FLomDogBid& A, const FLomDogBid& B)
	{
		if (A.bLocked != B.bLocked) return A.bLocked;
		if (A.bDeferForRotation != B.bDeferForRotation) return !A.bDeferForRotation;
		const double PriorityA = A.Score + A.Retention;
		const double PriorityB = B.Score + B.Retention;
		if (PriorityA != PriorityB) return PriorityA > PriorityB;
		return A.Retention > B.Retention;
	});
	TMap<int32,int32> Owners;
	TSet<int32> Locked;
	for (const auto& B : Bids)
	{
		if (B.bLocked && !Owners.Contains(B.Player) && !Locked.Contains(B.Dog))
		{
			Owners.Add(B.Player, B.Dog);
			Locked.Add(B.Dog);
		}
	}
	// Try a free player first. Allow a flexible dog to yield to a dog with only one candidate.
	auto Assign = [&](auto&& Self, int32 Dog, TSet<int32>& Tried) -> bool
	{
		if (Locked.Contains(Dog) || Tried.Contains(Dog)) return false;
		Tried.Add(Dog);
		const FLomDogBid* Deferred = nullptr;
		for (const auto& B : Bids)
		{
			if (B.Dog != Dog) continue;
			if (B.bDeferForRotation) { Deferred = &B; continue; }
			if (!Owners.Contains(B.Player)) { Owners.Add(B.Player, Dog); return true; }
		}
		for (const auto& B : Bids)
		{
			if (B.Dog == Dog && !B.bDeferForRotation && Self(Self, Owners.FindChecked(B.Player), Tried))
			{
				Owners.Add(B.Player, Dog);
				return true;
			}
		}
		// A committed attacker or a dog with only one contact can make the alternative
		// unavailable. Do not leave a free player unassigned in that case.
		if (Deferred && !Owners.Contains(Deferred->Player))
		{
			Owners.Add(Deferred->Player, Dog);
			return true;
		}
		return false;
	};
	TSet<int32> Processed;
	for (const auto& B : Bids)
	{
		if (Processed.Contains(B.Dog)) continue;
		Processed.Add(B.Dog);
		TSet<int32> Tried;
		Assign(Assign, B.Dog, Tried);
	}
	TMap<int32,int32> Result;
	for (auto Pair : Owners) Result.Add(Pair.Value, Pair.Key);
	return Result;
}

int32 ULomDogPackSubsystem::SharedPlayer(const TMap<int32,int32>& Allocation, TConstArrayView<FLomDogBid> Bids)
{
	int32 Selected = INDEX_NONE;
	double Best = -DBL_MAX;
	for (const auto& Bid : Bids)
	{
		const int32* Player = Allocation.Find(Bid.Dog);
		if (!Player || *Player != Bid.Player || Bid.Score <= Best) continue;
		Best = Bid.Score;
		Selected = *Player;
	}
	return Selected;
}

APawn* ULomDogPackSubsystem::Select(ALomDogAIController& AI, bool& bLead, int32& Position)
{
	bLead = false;
	Position = 0;
	if (!AI.Dog) return nullptr;
	TArray<APawn*> Players;
	TArray<FLomDogBid> Bids;
	int32 Index = INDEX_NONE;
	for (int32 I = 0; I < Dogs.Num(); ++I)
	{
		auto* Member = Dogs[I].Get();
		if (!Member || !Member->Dog || Member->GetPackId() != AI.GetPackId()) continue;
		if (Member == &AI) Index = I;
		Member->CollectBids(I, Players, Bids);
	}
	if (Index == INDEX_NONE || Bids.IsEmpty()) return nullptr;
	auto Allocation = Match(Bids);
	if (const int32* Target = Allocation.Find(Index))
	{
		bLead = true;
		return Players[*Target];
	}
	// A flank role never produces a sight contact or a bid for attack.
	int32 Choice = INDEX_NONE;
	double Best = -DBL_MAX;
	for (const auto& Bid : Bids)
	{
		if (Bid.Dog == Index && Bid.Score > Best)
		{
			Choice = Bid.Player;
			Best = Bid.Score;
		}
	}
	if (Choice == INDEX_NONE) Choice = SharedPlayer(Allocation, Bids);
	if (!Players.IsValidIndex(Choice)) return nullptr;
	auto* Player = Players[Choice];
	const int32* LeadIndex = Allocation.FindKey(Choice);
	if (!LeadIndex || !Dogs.IsValidIndex(*LeadIndex)) return nullptr;
	auto* Leader = Dogs[*LeadIndex].Get();
	const auto* Memory = Leader ? Leader->Contacts.Find(Player) : nullptr;
	if (!Memory || !Memory->bVisible) return nullptr;
	AI.InterceptOrigin = Memory->LastPoint;
	const FVector Forward = Memory->Trail.Num() > 1 ?
		Memory->LastPoint - Memory->Trail[Memory->Trail.Num() - 2] : FVector::ZeroVector;
	AI.InterceptDirection = Forward.GetSafeNormal2D();
	if (AI.InterceptDirection.IsNearlyZero()) AI.InterceptDirection = Leader->Dog->GetActorForwardVector();
	for (int32 I = 0; I < Index; ++I)
	{
		const auto* Other = Dogs[I].Get();
		if (Other && Other->GetPackId() == AI.GetPackId() && !Allocation.Contains(I) &&
			Other->Dog && !Other->IsAIBlocked() && Other->Mode != ELomDogMode::Calm &&
			Other->Mode != ELomDogMode::Retreat && Other->Mode != ELomDogMode::Boundary) ++Position;
	}
	return Player;
}
