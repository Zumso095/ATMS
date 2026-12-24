#include "Game/LomJellyRunComponent.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "TimerManager.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogJellyRun, Log, All);

namespace LomJellyRun
{
	static bool IsCurrentMode(const AGameModeBase* Mode)
	{
		if (!IsValid(Mode) || Mode->IsActorBeingDestroyed() || !Mode->HasAuthority()) return false;
		const UWorld* World = Mode->GetWorld();
		return IsValid(World) && !World->bIsTearingDown && World->GetNetMode() != NM_Client
			&& World->GetAuthGameMode() == Mode && !World->IsInSeamlessTravel() && World->NextURL.IsEmpty();
	}

	static ULomJellyRunComponent* GetOrCreate(AGameModeBase* Mode)
	{
		auto* Run = Mode->FindComponentByClass<ULomJellyRunComponent>();
		if (!Run)
		{
			Run = NewObject<ULomJellyRunComponent>(Mode);
			Run->RegisterComponent();
		}
		return IsValid(Run) && Run->IsRegistered() ? Run : nullptr;
	}

	static FTimerHandle* Timer(AGameModeBase& Mode, FName Name)
	{
		const auto* Property = FindFProperty<FStructProperty>(Mode.GetClass(), Name);
		if (Property && Property->Struct == FTimerHandle::StaticStruct())
			return Property->ContainerPtrToValuePtr<FTimerHandle>(&Mode);
		UE_LOG(LogJellyRun, Error, TEXT("Missing timer %s.%s"), *Mode.GetName(), *Name.ToString());
		return nullptr;
	}

	static bool Flag(const UObject* Object, FName Name)
	{
		if (!IsValid(Object)) return false;
		const auto* Property = FindFProperty<FBoolProperty>(Object->GetClass(), Name);
		if (!Property) UE_LOG(LogJellyRun, Error, TEXT("Missing flag %s.%s"), *Object->GetName(), *Name.ToString());
		return Property && Property->GetPropertyValue_InContainer(Object);
	}

	static bool AllReady(const AGameModeBase& Mode)
	{
		const AGameStateBase* State = Mode.GetWorld()->GetGameState();
		if (!Flag(&Mode, TEXT("IsMissionStarting")) || !IsValid(State) || State->PlayerArray.IsEmpty()) return false;
		for (const APlayerState* Player : State->PlayerArray)
		{
			if (!Flag(Player, TEXT("bIsReadyToStart"))) return false;
		}
		return true;
	}

	static FGameplayTag DeathTag()
	{
		return FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Death"));
	}

	// Dead bodies lose possession to spectators. Use the same pawn class and tag as DeathCheck.
	static bool DeadTeam(UWorld* World, UClass* PawnClass, TArray<UAbilitySystemComponent*>& Team)
	{
		if (!IsValid(PawnClass) || !PawnClass->IsChildOf(APawn::StaticClass())) return false;
		for (TActorIterator<APawn> It(World, PawnClass); It; ++It)
		{
			auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(*It, true);
			if (!IsValid(ASC) || !ASC->HasMatchingGameplayTag(DeathTag())) return false;
			Team.Add(ASC);
		}
		return !Team.IsEmpty();
	}
}

bool ULomJellyRunLibrary::TryCommitRunStart(AGameModeBase* GameMode)
{
	if (!LomJellyRun::IsCurrentMode(GameMode)) return false;
	auto* Check = LomJellyRun::Timer(*GameMode, TEXT("CheckTimer"));
	auto* Start = LomJellyRun::Timer(*GameMode, TEXT("StartMissionTimer"));
	auto* Run = LomJellyRun::GetOrCreate(GameMode);
	return Run && Check && Start && Run->CommitStart(LomJellyRun::AllReady(*GameMode), *Check, *Start);
}

bool ULomJellyRunLibrary::TryFinishEvacuation(AGameModeBase* GameMode)
{
	if (!LomJellyRun::IsCurrentMode(GameMode)) return false;
	auto* Leaving = LomJellyRun::Timer(*GameMode, TEXT("Leaving"));
	auto* Run = LomJellyRun::GetOrCreate(GameMode);
	return Run && Leaving && Run->CommitOutcome(ULomJellyRunComponent::EDecision::Evacuated, *Leaving);
}

void ULomJellyRunLibrary::ScheduleDefeatCheck(AGameModeBase* GameMode)
{
	if (!LomJellyRun::IsCurrentMode(GameMode)) return;
	if (auto* Run = LomJellyRun::GetOrCreate(GameMode))
	{
		// The event comes from a live alien. Never synchronously load content on the death path.
		Run->Schedule(FSoftClassPath(TEXT("/Game/Jelly/Character/CH_Allien.CH_Allien_C")).ResolveClass());
	}
}

bool ULomJellyRunComponent::CommitStart(bool bReady, FTimerHandle& CheckTimer, FTimerHandle& StartTimer)
{
	if (!bReady || Decision != EDecision::Open) return false;
	Decision = EDecision::Starting;
	CancelDefeat();
	GetWorld()->GetTimerManager().ClearTimer(CheckTimer);
	GetWorld()->GetTimerManager().ClearTimer(StartTimer);
	UE_LOG(LogJellyRun, Display, TEXT("RUN-02 committed start mode=%s"), *GetNameSafe(GetOwner()));
	return true;
}

bool ULomJellyRunComponent::CommitOutcome(EDecision Outcome, FTimerHandle& Leaving)
{
	if (Decision != EDecision::Open) return false;
	Decision = Outcome;
	CancelDefeat();
	GetWorld()->GetTimerManager().ClearTimer(Leaving);
	UE_LOG(LogJellyRun, Display, TEXT("RUN-01 committed outcome=%s mode=%s"),
		Outcome == EDecision::Evacuated ? TEXT("evacuation") : TEXT("team_defeat"), *GetNameSafe(GetOwner()));
	return true;
}

void ULomJellyRunComponent::Schedule(UClass* PawnClass)
{
	if (Decision != EDecision::Open) return;
	TArray<UAbilitySystemComponent*> Team;
	if (!LomJellyRun::DeadTeam(GetWorld(), PawnClass, Team))
	{
		CancelDefeat();
		return;
	}
	if (Team.Num() == DeathListeners.Num() && !Team.ContainsByPredicate(
		[this](UAbilitySystemComponent* ASC) { return !DeathListeners.Contains(ASC); })) return;

	CancelDefeat();
	PendingPawnClass = PawnClass;
	for (auto* ASC : Team)
	{
		DeathListeners.Add(ASC, ASC->RegisterGameplayTagEvent(LomJellyRun::DeathTag(), EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::OnDeathTagChanged));
	}
	SpawnListener = GetWorld()->AddOnActorSpawnedHandler(
		FOnActorSpawned::FDelegate::CreateUObject(this, &ThisClass::OnActorSpawned));
	GetWorld()->GetTimerManager().SetTimer(DefeatTimer,
		FTimerDelegate::CreateUObject(this, &ThisClass::DeferDefeat, Generation), 5.f, false);
	UE_LOG(LogJellyRun, Log, TEXT("RUN-01 defeat pending generation=%u bodies=%d"), Generation, Team.Num());
}

void ULomJellyRunComponent::OnDeathTagChanged(FGameplayTag, int32 Count)
{
	if (Count == 0) CancelDefeat();
}

void ULomJellyRunComponent::OnActorSpawned(AActor* Actor)
{
	// A new pawn may replace a spectator without ever clearing the old body's death tag.
	if (PendingPawnClass.IsValid() && Actor->IsA(PendingPawnClass.Get())) CancelDefeat();
}

void ULomJellyRunComponent::DeferDefeat(uint32 ExpectedGeneration)
{
	if (Generation != ExpectedGeneration || Decision != EDecision::Open) return;
	// Let an evacuation already due this frame claim the outcome first.
	DefeatTimer = GetWorld()->GetTimerManager().SetTimerForNextTick(
		FTimerDelegate::CreateUObject(this, &ThisClass::ConfirmDefeat, ExpectedGeneration));
}

void ULomJellyRunComponent::ConfirmDefeat(uint32 ExpectedGeneration)
{
	if (Generation != ExpectedGeneration || Decision != EDecision::Open) return;
	auto* Mode = Cast<AGameModeBase>(GetOwner());
	if (!LomJellyRun::IsCurrentMode(Mode))
	{
		CancelDefeat();
		return;
	}
	UFunction* Callback = Mode->FindFunction(TEXT("ConfirmTeamDefeat"));
	auto* Leaving = LomJellyRun::Timer(*Mode, TEXT("Leaving"));
	if (!Callback || Callback->NumParms || !Leaving)
	{
		UE_LOG(LogJellyRun, Error, TEXT("RUN-01 requires ConfirmTeamDefeat() and the Leaving timer on %s"), *Mode->GetName());
		CancelDefeat();
		return;
	}
	if (CommitDefeat(ExpectedGeneration, *Leaving)) Mode->ProcessEvent(Callback, nullptr);
}

bool ULomJellyRunComponent::CommitDefeat(uint32 ExpectedGeneration, FTimerHandle& Leaving)
{
	if (Generation != ExpectedGeneration || Decision != EDecision::Open) return false;
	TArray<UAbilitySystemComponent*> Team;
	if (!LomJellyRun::DeadTeam(GetWorld(), PendingPawnClass.Get(), Team)
		|| Team.ContainsByPredicate([this](UAbilitySystemComponent* ASC) { return !DeathListeners.Contains(ASC); }))
	{
		CancelDefeat();
		return false;
	}
	return CommitOutcome(EDecision::Defeated, Leaving);
}

void ULomJellyRunComponent::CancelDefeat()
{
	++Generation;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DefeatTimer);
		if (SpawnListener.IsValid()) World->RemoveOnActorSpawnedHandler(SpawnListener);
	}
	SpawnListener.Reset();
	PendingPawnClass.Reset();
	for (const auto& Pair : DeathListeners)
	{
		if (auto* ASC = Pair.Key.Get())
			ASC->RegisterGameplayTagEvent(LomJellyRun::DeathTag(), EGameplayTagEventType::NewOrRemoved).Remove(Pair.Value);
	}
	DeathListeners.Reset();
}

void ULomJellyRunComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Decision = EDecision::Closed;
	CancelDefeat();
	Super::EndPlay(EndPlayReason);
}

void ULomJellyRunComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	CancelDefeat();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
