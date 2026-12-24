#include "AI/Debug/LomGameplayDebuggerCategory_AI.h"

#if WITH_GAMEPLAY_DEBUGGER
#include "AI/LomAIHabitat.h"
#include "AI/LomIdleActivity.h"
#include "AIController.h"
#include "Components/BoxComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameplayDebuggerCategoryReplicator.h"
#include "HAL/IConsoleManager.h"
#include "Navigation/PathFollowingComponent.h"
#include "SmartObjectComponent.h"
#include "SmartObjectSubsystem.h"
#include "StateTree.h"
#include "StateTreeInstanceData.h"
#include "UObject/UnrealType.h"

namespace LomAIDebug
{
	static FAutoConsoleCommandWithWorldAndArgs Toggle(TEXT("Jelly.AI.Debug"),
		TEXT("Jelly.AI.Debug [1|0|dump] - toggle Jelly AI or log a snapshot on the authority"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FLomGameplayDebuggerCategory_AI::Command));

	// Inspect only reflected StateTree instance storage, including Blueprint controller components.
	static FString StatePath(AActor& Actor)
	{
		for (const UActorComponent* Component : Actor.GetComponents())
		{
			if (!IsValid(Component)) continue;
			for (TFieldIterator<FStructProperty> It(Component->GetClass()); It; ++It)
			{
				if (It->Struct != FStateTreeInstanceData::StaticStruct()) continue;
				const auto* Data = It->ContainerPtrToValuePtr<FStateTreeInstanceData>(Component);
				const auto* Execution = Data->GetExecutionState();
				if (!Execution) continue;
				TArray<FString> Names;
				for (const FStateTreeExecutionFrame& Frame : Execution->ActiveFrames)
				{
					if (!Frame.StateTree) continue;
					for (const FStateTreeStateHandle Handle : Frame.ActiveStates)
					{
						if (const auto* State = Frame.StateTree->GetStateFromHandle(Handle))
						{
							Names.Add(State->Name.ToString());
						}
					}
				}
				if (!Names.IsEmpty()) return FString::Join(Names, TEXT(" > "));
			}
		}
		return FString();
	}
}

FLomGameplayDebuggerCategory_AI::FLomGameplayDebuggerCategory_AI()
{
	bShowOnlyWithDebugActor = false;
	CollectDataInterval = 0.2f;
}

TSharedRef<FGameplayDebuggerCategory> FLomGameplayDebuggerCategory_AI::MakeInstance()
{
	return MakeShared<FLomGameplayDebuggerCategory_AI>();
}

void FLomGameplayDebuggerCategory_AI::Command(const TArray<FString>& Args, UWorld* World)
{
	if (!World || !World->IsGameWorld()) return;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC) return;
	if (!Args.IsEmpty() && Args[0].Equals(TEXT("dump"), ESearchCase::IgnoreCase))
	{
		if (PC->HasAuthority())
		{
			FLomGameplayDebuggerCategory_AI Snapshot;
			Snapshot.Gather(*PC, nullptr, true);
		}
		else UE_LOG(LogTemp, Warning, TEXT("[Jelly AI] Run dump on the server"));
		return;
	}
	for (TActorIterator<AGameplayDebuggerCategoryReplicator> It(World); It; ++It)
	{
		if (It->GetReplicationOwner() != PC) continue;
		for (int32 Index = 0; Index < It->GetNumCategories(); ++Index)
		{
			if (It->GetCategory(Index)->GetCategoryName() != FName(TEXT("Jelly AI"))) continue;
			const bool bEnable = Args.IsEmpty() ? !(It->IsEnabled() && It->IsCategoryEnabled(Index)) : Args[0].ToBool();
			if (bEnable) It->SetEnabled(true);
			It->SetCategoryEnabled(Index, bEnable);
			UE_LOG(LogTemp, Display, TEXT("[Jelly AI] Category %s"), It->IsCategoryEnabled(Index) ? TEXT("on") : TEXT("off"));
			return;
		}
	}
	UE_LOG(LogTemp, Warning, TEXT("[Jelly AI] Gameplay Debugger not ready"));
}

FColor FLomGameplayDebuggerCategory_AI::SlotColor(ESmartObjectSlotState State)
{
	switch (State)
	{
	case ESmartObjectSlotState::Free: return FColor::Green;
	case ESmartObjectSlotState::Claimed: return FColor::Yellow;
	case ESmartObjectSlotState::Occupied: return FColor::Red;
	default: return FColor::Silver;
	}
}

FString FLomGameplayDebuggerCategory_AI::TimerLabel(float Seconds, bool bApproaching)
{
	if (Seconds < 0.f) return FString();
	return FString::Printf(TEXT("  %s%.1fs"), bApproaching ? TEXT("timeout ") : TEXT(""), Seconds);
}

void FLomGameplayDebuggerCategory_AI::CollectData(APlayerController* OwnerPC, AActor* DebugActor)
{
	if (OwnerPC) Gather(*OwnerPC, DebugActor, false);
}

void FLomGameplayDebuggerCategory_AI::Gather(APlayerController& PC, AActor* Selected, bool bLog)
{
	UWorld* World = PC.GetWorld();
	auto* Objects = World->GetSubsystem<USmartObjectSubsystem>();
	FVector Eye;
	FRotator Rotation;
	PC.GetPlayerViewPoint(Eye, Rotation);
	constexpr double RadiusSq = 5000. * 5000.;
	auto Point = [&](FVector Position, FColor Color, const FString& Label)
	{
		auto Shape = FGameplayDebuggerShape::MakePoint(Position, 9.f, Color);
		Shape.Description = Label;
		AddShape(Shape);
	};
	struct FSlotInfo { FVector Position; FString Name; FColor Color; };
	TMap<FSmartObjectSlotHandle, FSlotInfo> Slots;
	if (Objects)
	{
		for (TObjectIterator<USmartObjectComponent> It; It && Slots.Num() < 64; ++It)
		{
			if (It->GetWorld() != World || !It->IsRegistered() || !It->GetOwner() ||
				!It->GetRegisteredHandle().IsValid() || FVector::DistSquared(Eye, It->GetComponentLocation()) > RadiusSq) continue;
			TArray<FSmartObjectSlotHandle> Handles;
			Objects->GetAllSlots(It->GetRegisteredHandle(), Handles);
			for (int32 Index = 0; Index < Handles.Num() && Slots.Num() < 64; ++Index)
			{
				const auto& Handle = Handles[Index];
				const auto Location = Objects->GetSlotLocation(Handle);
				if (!Location.IsSet()) continue;
				FString Name = FString::Printf(TEXT("Slot %d"), Index);
#if WITH_EDITORONLY_DATA
				const auto* Definition = It->GetDefinition();
				if (Definition && Definition->GetSlots().IsValidIndex(Index) && !Definition->GetSlot(Index).Name.IsNone())
				{
					Name = Definition->GetSlot(Index).Name.ToString();
				}
#endif
				const auto State = Objects->GetSlotState(Handle);
				const FVector Position = Location.GetValue() + FVector(0, 0, 12);
				const FString Full = It->GetOwner()->GetActorNameOrLabel() + TEXT(" / ") + Name;
				Slots.Add(Handle, FSlotInfo{Position, Full, SlotColor(State)});
				Point(Position, SlotColor(State), Name);
				if (bLog) UE_LOG(LogTemp, Display, TEXT("[Jelly AI] %s %s"), *Full, *UEnum::GetValueAsString(State));
			}
		}
	}
	TSet<const ALomAIHabitat*> DrawnZones;
	int32 Count = 0;
	for (TActorIterator<APawn> It(World); It && Count < 32; ++It)
	{
		APawn& Pawn = **It;
		auto* AI = Cast<AAIController>(Pawn.GetController());
		if (!AI) continue;
		const FVector Origin = Pawn.GetActorLocation();
		const bool bSelected = Selected == &Pawn || Selected == AI;
		if (!bSelected && FVector::DistSquared(Eye, Origin) > RadiusSq) continue;
		++Count;
		FString Path = LomAIDebug::StatePath(*AI);
		if (Path.IsEmpty()) Path = LomAIDebug::StatePath(Pawn);
		FString Label = Pawn.GetActorNameOrLabel() + TEXT("  ") + Path;
		if (const auto* Idle = Pawn.FindComponentByClass<ULomIdleActivityComponent>())
		{
			if (Idle->DebugSlot.IsValid())
			{
				Label += Idle->bDebugApproaching ? TEXT("\nApproach  ") : TEXT("\nInteracting  ");
				if (const auto* Info = Slots.Find(Idle->DebugSlot))
				{
					Label += Info->Name;
					AddShape(FGameplayDebuggerShape::MakeSegment(Origin, Info->Position, 2.f, Info->Color));
				}
			}
			if (Idle->CurrentActivity.IsValid()) Label += TEXT("  ") + Idle->CurrentActivity.GetTagLeafName().ToString();
			Label += TimerLabel(Idle->DebugRemaining, Idle->bDebugApproaching);
		}
		if (const auto* Movement = AI->GetPathFollowingComponent(); Movement && Movement->GetStatus() == EPathFollowingStatus::Moving)
		{
			const FVector Goal = Movement->GetCurrentTargetLocation();
			AddShape(FGameplayDebuggerShape::MakeSegment(Origin, Goal, 1.f, FColor::Cyan));
			Point(Goal, FColor::Cyan, TEXT(""));
		}
		float Radius, Height;
		Pawn.GetSimpleCollisionCylinder(Radius, Height);
		Point(Origin + FVector(0, 0, Height + 20.), bSelected ? FColor::Yellow : FColor::White, Label);
		if (bSelected) AddTextLine(Label);
		if (bLog) UE_LOG(LogTemp, Display, TEXT("[Jelly AI] %s"), *Label.Replace(TEXT("\n"), TEXT(" | ")));
		if (const auto* Home = Pawn.FindComponentByClass<ULomAIHabitatComponent>())
		{
			if (const ALomAIHabitat* Zone = Home->Zone.Get())
			{
				if (!DrawnZones.Contains(Zone) && Zone->Bounds)
				{
					DrawnZones.Add(Zone);
					const auto* Box = Zone->Bounds.Get();
					AddShape(FGameplayDebuggerShape::MakeBox(Box->GetComponentLocation(), Box->GetComponentRotation(),
						Box->GetScaledBoxExtent(), FColor::Turquoise));
				}
			}
			else if (Home->SpawnRadius > 0.f)
			{
				AddShape(FGameplayDebuggerShape::MakeCircle(Home->SpawnPoint, FVector::UpVector, Home->SpawnRadius, FColor::Turquoise));
			}
		}
	}
	const FString Summary = FString::Printf(TEXT("Jelly AI   NPC %d   Slots %d   {green}Free  {yellow}Claimed  {red}Occupied  {cyan}Move"), Count, Slots.Num());
	AddTextLine(Summary);
	if (bLog) UE_LOG(LogTemp, Display, TEXT("[Jelly AI] %s"), *Summary);
}
#endif
