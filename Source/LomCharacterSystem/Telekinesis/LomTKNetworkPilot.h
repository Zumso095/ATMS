#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST && (WITH_DEV_AUTOMATION_TESTS || UE_BUILD_DEVELOPMENT)
class ALomTelekinesisBody;
class ULomJellyTKPilot;

namespace LomTKNetworkPilot
{
	namespace Manual
	{
		// Only destroy the objects created by this command, even after a pawn change.
		struct FSession
		{
			TWeakObjectPtr<UWorld> Server;
			TWeakObjectPtr<ALomTelekinesisBody> Beam;
			TWeakObjectPtr<ULomJellyTKPilot> Pilots[2];
		};
		extern FSession Session;
		bool IsLobby(UWorld* World);
		UWorld* ReadyServer(TArray<APawn*>& Pawns);
		bool FindSpawn(UWorld* World, APawn* A, APawn* B, FTransform& Spawn, const FBox& Bounds);
	}

	void StopPilot(UWorld* Server);
	ALomTelekinesisBody* StartPilot(UWorld* Server, APawn* First, APawn* Second, FName Item = NAME_None);
}
#endif
