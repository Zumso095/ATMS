#include "Game/LomJellyMissionLibrary.h"

#include "Engine/World.h"
#include "Game/LomGameModeManagerComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "LatentActions.h"
#include "UObject/SoftObjectPath.h"

namespace LomJellyMission
{
	class FWait final : public FPendingLatentAction
	{
	public:
		FWait(AActor* Starter, bool bLocal, const FLatentActionInfo& Info)
			: Owner(Starter), InitialWorld(Starter->GetWorld()), Target(Info.CallbackTarget), Function(Info.ExecutionFunction),
			  Link(Info.Linkage), bHUD(bLocal),
			  Remaining(ULomGameModeManagerComponent::GetLoadTimeout(*Starter->GetWorld()))
		{}

		virtual void UpdateOperation(FLatentResponse& Response) override
		{
			AActor* Actor = Owner.Get();
			UWorld* World = Actor ? Actor->GetWorld() : nullptr;
			if (!World || World != InitialWorld.Get() || World->bIsTearingDown ||
				Actor->IsActorBeingDestroyed() || !World->NextURL.IsEmpty())
			{
				Response.DoneIf(true);
				return;
			}
			Remaining -= Response.ElapsedTime();
			RetryIn -= Response.ElapsedTime();
			if (RetryIn > 0.f && Remaining > 0.f) return;
			RetryIn = 0.1f;
			AGameStateBase* State = World->GetGameState();
			const auto* Mode = IsValid(State) ? State->FindComponentByClass<ULomGameModeManagerComponent>() : nullptr;
			const auto Status = IsValid(Mode) ? Mode->GetLoadState() : ELomGameModeLoadState::Idle;
			if (Status == ELomGameModeLoadState::Cancelled || Status == ELomGameModeLoadState::Failed)
			{
				Response.DoneIf(true);
				return;
			}

			if (!World->IsInSeamlessTravel() && Status == ELomGameModeLoadState::Ready && Mode->IsGameModeDefReady)
			{
				const auto* Controller = bHUD ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
				UClass* Type = FSoftClassPath(TEXT("/Game/Jelly/Quests/B_J_MissionComponent.B_J_MissionComponent_C")).ResolveClass();
				const auto* Component = Type ? State->GetComponentByClass(Type) : nullptr;
				if (IsValid(Component) && Component->IsRegistered() && Component->HasBegunPlay() &&
					(!bHUD || (IsValid(Controller) && Controller->IsLocalController() && Controller->GetLocalPlayer())))
				{
					Response.FinishAndTriggerIf(true, Function, Link, Target);
					return;
				}
			}
			if (Remaining <= 0.f)
			{
				UE_LOG(LogTemp, Warning, TEXT("Jelly mission startup timed out in %s HUD=%d state=%d"),
					*World->GetName(), bHUD, int32(Status));
				Response.DoneIf(true);
			}
		}

	private:
		TWeakObjectPtr<AActor> Owner;
		TWeakObjectPtr<UWorld> InitialWorld;
		FWeakObjectPtr Target;
		FName Function;
		int32 Link;
		bool bHUD;
		float Remaining;
		float RetryIn = 0.f;
	};
}

void ULomJellyMissionLibrary::WaitForJellyMission(AActor* Starter, bool bForHUD, FLatentActionInfo LatentInfo)
{
	if (!IsValid(Starter) || !Starter->GetWorld() || LatentInfo.CallbackTarget != Starter ||
		(bForHUD ? Starter->GetNetMode() == NM_DedicatedServer :
			(Starter->GetNetMode() == NM_Client || !Starter->HasAuthority()))) return;
	FLatentActionManager& Actions = Starter->GetWorld()->GetLatentActionManager();
	if (!Actions.FindExistingAction<LomJellyMission::FWait>(Starter, LatentInfo.UUID))
	{
		Actions.AddNewAction(Starter, LatentInfo.UUID, new LomJellyMission::FWait(Starter, bForHUD, LatentInfo));
	}
}
