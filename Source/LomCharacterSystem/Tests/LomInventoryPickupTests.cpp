#include "Inventory/LomJellyInventoryLibrary.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Abilities/GameplayAbility.h"
#include "Actor/ActorWithTagStack.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Equipment/LomQuickBarComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Inventory/LomInventoryManagerComponent.h"
#include "TimerManager.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace LomJellyInventoryTrial
{
	static bool HasAbilities(APawn* Avatar)
	{
		if (!Avatar->HasActorBegunPlay() || !Avatar->IsPlayerControlled()) return false;
		UAbilitySystemComponent* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Avatar, true);
		if (!IsValid(ASC) || ASC->GetAvatarActor() != Avatar) return false;
		bool bPickup = false;
		bool bDrop = false;
		for (const FGameplayAbilitySpec& Spec : ASC->GetActivatableAbilities())
		{
			if (!IsValid(Spec.Ability)) continue;
			const FName Name = Spec.Ability->GetClass()->GetFName();
			if (Name == TEXT("GA_J_PickupItem_C")) bPickup = !Spec.IsActive();
			if (Name == TEXT("GA_J_DropItem_C")) bDrop = !Spec.IsActive();
		}
		return bPickup && bDrop;
	}

	struct FTrial : TSharedFromThis<FTrial>
	{
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<APawn> Pawn;
		TWeakObjectPtr<ULomInventoryManagerComponent> Inventory;
		TWeakObjectPtr<ULomQuickBarComponent> Bar;
		TWeakObjectPtr<UClass> Definition;
		TWeakObjectPtr<AActorWithTagStack> Sources[2];
		TWeakObjectPtr<ULomInventoryItemInstance> Received;
		TArray<TWeakObjectPtr<AActorWithTagStack>> Drops;
		TSet<TWeakObjectPtr<AActorWithTagStack>> Existing;
		FGameplayTag Ammo = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Items.Ammo"));
		FGameplayTag Cooldown = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Items.CooldownEnd"));
		FGameplayTag Human = FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Human"));
		FGameplayTag Plant = FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Plant"));
		int32 Step = 0;

		void Finish(const TCHAR* Error)
		{
			if (World.IsValid() && !World->bIsTearingDown)
			{
				if (Received.IsValid() && Inventory.IsValid() && Received->GetItemDefinition() == Definition.Get())
				{
					Inventory->RemoveItemByInstanceFull(Received.Get());
				}
				for (auto Source : Sources) if (Source.IsValid()) Source->Destroy();
				for (auto Drop : Drops) if (Drop.IsValid()) Drop->Destroy();
			}
			if (Error)
			{
				UE_LOG(LogTemp, Error, TEXT("JellyInventory trial FAIL step=%d %s"), Step, Error);
			}
			else
			{
				UE_LOG(LogTemp, Display, TEXT("JellyInventory trial PASS pickup replacement drop, two distinct vacuums, explicit zero ammo, cooldown and DNA preserved"));
			}
		}

		void Schedule()
		{
			FTimerHandle Handle;
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([Self = AsShared()]()
			{
				Self->Advance();
			}), 0.5f, false);
		}

		AActorWithTagStack* Spawn(UClass* PickupClass, int32 Index)
		{
			const auto* Field = FindFProperty<FClassProperty>(PickupClass, TEXT("InventoryItemDef"));
			if (!Field || !Field->MetaClass || !Definition->IsChildOf(Field->MetaClass)) return nullptr;
			const FVector Location = Pawn->GetActorLocation() + Pawn->GetActorForwardVector() * 120.f
				+ Pawn->GetActorRightVector() * (Index ? 55.f : -55.f);
			const FTransform Transform(FRotator::ZeroRotator, Location);
			auto* Item = World->SpawnActorDeferred<AActorWithTagStack>(PickupClass, Transform, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!IsValid(Item)) return nullptr;
			Field->SetObjectPropertyValue_InContainer(Item, Definition.Get());
			Item->FinishSpawning(Transform);
			return IsValid(Item) ? Item : nullptr;
		}

		template<class T>
		bool Matches(T* Item, int32 Index) const
		{
			// A missing stack also reads as zero, but a later pickup would restore the default charges.
			return IsValid(Item) && Item->ContainsTagStack(Ammo) && Item->GetTagStackCount(Ammo) == (Index ? 3 : 0)
				&& Item->ContainsTagStack(Cooldown) && Item->GetTagStackCount(Cooldown) == (Index ? 654 : 321)
				&& Item->GetTagStackCount(Human) == (Index ? 0 : 57)
				&& Item->GetTagStackCount(Plant) == (Index ? 126 : 0);
		}

		bool IsVacuum(AActorWithTagStack* Item) const
		{
			const auto* Field = FindFProperty<FClassProperty>(Item->GetClass(), TEXT("InventoryItemDef"));
			return Field && Field->GetObjectPropertyValue_InContainer(Item) == Definition.Get();
		}

		void Send(int32 Index)
		{
			// Only track actors created synchronously by the tested gameplay event.
			for (TActorIterator<AActorWithTagStack> It(World.Get()); It; ++It) Existing.Add(*It);
			FGameplayEventData Event;
			if (Index < 2)
			{
				Event.EventTag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Events.Item.Pickup"));
				Event.Target = Sources[Index].Get();
				Event.EventMagnitude = 0.f;
			}
			else
			{
				Event.EventTag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Events.Item.Drop"));
				Event.OptionalObject = Received.Get();
			}
			const auto Previous = Received;
			UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(Pawn.Get(), Event.EventTag, Event);
			if (!World.IsValid() || World->bIsTearingDown || !Bar.IsValid()) return Finish(TEXT("PIE ended"));
			if (Index < 2) Received = Bar->GetItemFromSlot(0);
			for (TActorIterator<AActorWithTagStack> It(World.Get()); It; ++It)
			{
				if (!Existing.Contains(*It) && IsVacuum(*It)) Drops.Add(*It);
			}
			if (Index == 1 && Previous.IsValid() && Previous == Received) return Finish(TEXT("replacement kept original item"));
			UE_LOG(LogTemp, Display, TEXT("JellyInventory event=%s slot=%s drops=%d"),
				*Event.EventTag.ToString(), *GetNameSafe(Bar->GetItemFromSlot(0)), Drops.Num());
			++Step;
			Schedule();
		}

		void Advance()
		{
			if (!World.IsValid() || World->bIsTearingDown || !Pawn.IsValid() || !Pawn->HasAuthority() ||
				!Inventory.IsValid() || !Bar.IsValid() || !Definition.IsValid()) return Finish(TEXT("lost authoritative avatar"));
			if (Step == 0)
			{
				if (Inventory->GetInventoryItemsAmount() != 0 || Bar->GetItemFromSlot(0)) return Finish(TEXT("inventory no longer empty"));
				for (int32 Index = 0; Index < 2; ++Index)
				{
					auto* Item = Sources[Index].Get();
					if (!Item) return Finish(TEXT("pickup lost before event"));
					Item->OverrideTagStack(Ammo, Index ? 3 : 0);
					Item->OverrideTagStack(Cooldown, Index ? 654 : 321);
					Item->OverrideTagStack(Human, Index ? 0 : 57);
					Item->OverrideTagStack(Plant, Index ? 126 : 0);
					if (!Matches(Item, Index)) return Finish(TEXT("source tag setup failed"));
				}
				return Send(0);
			}

			if (Sources[0].IsValid() || (Step >= 2 && Sources[1].IsValid())) return Finish(TEXT("source survived pickup"));
			if (Drops.Num() != Step - 1) return Finish(TEXT("missing or duplicate drop"));
			for (TActorIterator<AActorWithTagStack> It(World.Get()); It; ++It)
			{
				if (!Existing.Contains(*It) && !Drops.Contains(*It) && IsVacuum(*It)) return Finish(TEXT("unexpected delayed spawn"));
			}
			for (int32 Index = 0; Index < Drops.Num(); ++Index)
			{
				if (!Matches(Drops[Index].Get(), Index)) return Finish(TEXT("world ammo, cooldown or DNA mismatch"));
			}
			if (Step < 3)
			{
				if (Inventory->GetInventoryItemsAmount() != 1 || !Received.IsValid() || Bar->GetItemFromSlot(0) != Received.Get()
					|| Inventory->GetInventoryItemInstanceByIndex(0) != Received.Get() || Received->Amount != 1
					|| Received->GetItemDefinition() != Definition.Get() || !Matches(Received.Get(), Step - 1))
				{
					return Finish(TEXT("inventory, slot, ammo, cooldown or DNA mismatch"));
				}
				if (Step == 1 && !Sources[1].IsValid()) return Finish(TEXT("second pickup missing"));
				return Send(Step);
			}
			if (Inventory->GetInventoryItemsAmount() != 0 || Bar->GetItemFromSlot(0)) return Finish(TEXT("drop left inventory entry"));
			Finish(nullptr);
		}
	};

	static void RunTrial()
	{
		static TWeakPtr<FTrial> Active;
		if (!GEngine || !IsInGameThread() || Active.IsValid()) return;
		UWorld* Server = nullptr;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!IsValid(World) || World->WorldType != EWorldType::PIE || World->bIsTearingDown ||
				World->GetNetMode() == NM_Client || !World->HasBegunPlay() ||
				World->GetPackage()->GetName() != FString(TEXT("/Game/AllienTookMyStaff/Maps/"))
					+ World->StreamingLevelsPrefix + TEXT("ExampleSceneUFO")) continue;
			if (Server) return;
			Server = World;
		}
		auto Run = MakeShared<FTrial>();
		Run->World = Server;
		if (!Server) return Run->Finish(TEXT("requires an authoritative PIE ExampleSceneUFO"));
		for (auto It = Server->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Controller = It->Get();
			APawn* Pawn = IsValid(Controller) ? Controller->GetPawn() : nullptr;
			if (!IsValid(Pawn) || !Pawn->HasAuthority() || !HasAbilities(Pawn)) continue;
			auto* Inventory = Pawn->FindComponentByClass<ULomInventoryManagerComponent>();
			auto* Bar = Pawn->FindComponentByClass<ULomQuickBarComponent>();
			if (!IsValid(Inventory) || !IsValid(Bar) || Inventory->GetInventoryItemsAmount() || Inventory->GetSlotsLimit() <= 0) continue;
			bool bEmpty = true;
			for (int32 Index = 0; Index < Bar->SlotsCount; ++Index) bEmpty &= Bar->GetItemFromSlot(Index) == nullptr;
			if (!bEmpty) continue;
			Run->Pawn = Pawn;
			Run->Inventory = Inventory;
			Run->Bar = Bar;
			break;
		}
		if (!Run->Pawn.IsValid()) return Run->Finish(TEXT("requires an empty avatar with both idle Jelly inventory grants"));
		Run->Definition = LoadClass<ULomInventoryItemDefinition>(nullptr,
			TEXT("/Game/Jelly/Items/Gadgets/NewDNAVacuum/ID_J_NewDNAVacuum.ID_J_NewDNAVacuum_C"));
		UClass* PickupClass = LoadClass<AActorWithTagStack>(nullptr, TEXT("/Game/Jelly/Items/Base/B_Pickupable.B_Pickupable_C"));
		if (!Run->Definition.IsValid() || !PickupClass) return Run->Finish(TEXT("cannot load vacuum or pickup class"));
		Active = Run;
		Run->Sources[0] = Run->Spawn(PickupClass, 0);
		Run->Sources[1] = Run->Spawn(PickupClass, 1);
		UE_LOG(LogTemp, Display, TEXT("JellyInventory trial started on %s"), *GetNameSafe(Run->Pawn.Get()));
		Run->Schedule();
	}

	static FAutoConsoleCommand TrialCommand(TEXT("Lom.JellyInventory.Trial"),
		TEXT("Exercise Jelly pickup, replacement and drop in a clean authoritative ExampleSceneUFO PIE lobby."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial));
}

#endif
