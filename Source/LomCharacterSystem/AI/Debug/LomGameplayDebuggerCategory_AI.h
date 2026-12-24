#pragma once

#if WITH_GAMEPLAY_DEBUGGER
#include "GameplayDebuggerCategory.h"
#include "SmartObjectSubsystem.h"

class FLomGameplayDebuggerCategory_AI final : public FGameplayDebuggerCategory
{
public:
	FLomGameplayDebuggerCategory_AI();
	static TSharedRef<FGameplayDebuggerCategory> MakeInstance();
	static void Command(const TArray<FString>& Args, UWorld* World);
	static FColor SlotColor(ESmartObjectSlotState State);
	static FString TimerLabel(float Seconds, bool bApproaching);
	virtual void CollectData(APlayerController* OwnerPC, AActor* DebugActor) override;
private:
	void Gather(APlayerController& PC, AActor* Selected, bool bLog);
};
#endif
