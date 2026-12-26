#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Inventory/LomInventoryItemDefinition.h"
#include "Misc/AutomationTest.h"
#include "Telekinesis/LomTK01Character.h"
#include "Telekinesis/LomTKPickupAdapter.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "AbilitySystem/LomAbilitySet.h"
#include "AbilitySystemComponent.h"
#include "GameFramework/Pawn.h"
#include "Misc/ScopeExit.h"
#include "Telekinesis/LomGameplayAbility_Telekinesis.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKWorldAbilityGrantTest, "Lom.Telekinesis.World.AbilityGrant",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKWorldAbilityGrantTest::RunTest(const FString& Parameters)
{
	using FHold = ULomGameplayAbility_Telekinesis;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Isolated test world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Pawn = World->SpawnActor<APawn>();
	if (!TestNotNull(TEXT("Pawn without Jelly GameMode"), Pawn)) return false;
	auto* ASC = NewObject<UAbilitySystemComponent>(Pawn);
	Pawn->AddInstanceComponent(ASC);
	ASC->RegisterComponent();
	ASC->InitAbilityActorInfo(Pawn, Pawn);

	for (const TCHAR* Path : {
		TEXT("/Game/Jelly/Character/Ability/AbilitySet_AlleinPlayer_Lobby.AbilitySet_AlleinPlayer_Lobby"),
		TEXT("/Game/Jelly/Character/Ability/AbilitySet_AlleinPlayer_Game.AbilitySet_AlleinPlayer_Game") })
	{
		const auto* Source = LoadObject<ULomAbilitySet>(nullptr, Path);
		if (!TestNotNull(Path, Source)) continue;
		const FGrantedAbilityItem* Entry = nullptr;
		int32 Count = 0;
		for (const auto& Candidate : Source->Abilities)
		{
			if (!Candidate.AbilityClass || !Candidate.AbilityClass->IsChildOf(FHold::StaticClass())) continue;
			Entry = &Candidate;
			++Count;
		}
		if (!TestEqual(FString::Printf(TEXT("%s has exactly one TK hold"), Path), Count, 1)) continue;
		TestEqual(TEXT("Blueprint hold class"), Entry->AbilityClass->GetFName(), FName(TEXT("GA_J_Telekinetic_New_C")));
		if (!TestTrue(TEXT("Configured input is valid"), Entry->InputTag.IsValid())) continue;

		// Grant just the hold, never the other abilities, attributes or effects on the real asset.
		auto* Set = NewObject<ULomAbilitySet>();
		Set->Abilities.Add(*Entry);
		FLomAbilitySetGrantedHandles Original, Duplicate;
		TestNull(TEXT("No hold before grant"), FHold::FindUniqueGrant(ASC));
		Set->GiveAbility(ASC, nullptr, &Original);
		const auto Matches = [&]()
		{
			const auto* Spec = FHold::FindUniqueGrant(ASC);
			return Spec && Original.AbilityHandles.Num() == 1 && Spec->Handle == Original.AbilityHandles[0]
				&& Spec->Ability->GetClass() == Entry->AbilityClass.Get()
				&& Spec->GetDynamicSpecSourceTags().HasTagExact(Set->Abilities[0].InputTag);
		};
		TestTrue(TEXT("Finds the configured Blueprint and tag"), Matches());
		Set->GiveAbility(ASC, nullptr, &Duplicate);
		TestNull(TEXT("Ambiguous grants are rejected"), FHold::FindUniqueGrant(ASC));
		Duplicate.TakeFromAbilitySystem();
		TestTrue(TEXT("Removing the duplicate restores the original handle"), Matches());
		Original.TakeFromAbilitySystem();
		TestNull(TEXT("Last removal clears the grant"), FHold::FindUniqueGrant(ASC));

		const auto Jump = FGameplayTag::RequestGameplayTag(TEXT("InputTag.Jump"));
		Set->Abilities[0].InputTag = Entry->InputTag == Jump
			? FGameplayTag::RequestGameplayTag(TEXT("Jelly.Input.Scan")) : Jump;
		Set->GiveAbility(ASC, nullptr, &Original);
		TestTrue(TEXT("A late grant uses the new input tag"), Matches());
		Original.TakeFromAbilitySystem();
		TestEqual(TEXT("No residual abilities"), ASC->GetActivatableAbilities().Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKWorldItemFilter, "Lom.Telekinesis.World.ItemFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKWorldItemFilter::RunTest(const FString& Parameters)
{
	using LomTKPickupAdapter::SupportsWorldItem;
	TestFalse(TEXT("No definition"), SupportsWorldItem(nullptr));
	TestFalse(TEXT("Missing Jelly fragments"), SupportsWorldItem(ULomInventoryItemDefinition::StaticClass()));
	const auto Check = [this](const TCHAR* Path, bool bExpected)
	{
		auto* Definition = LoadClass<ULomInventoryItemDefinition>(nullptr, Path);
		if (TestNotNull(Path, Definition))
			TestEqual(Path, LomTKPickupAdapter::SupportsWorldItem(Definition), bExpected);
	};
	Check(TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_Lock.ID_A_Lock_C"), true);
	Check(TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_MetalBox.ID_A_MetalBox_C"), true);
	// The two carts intentionally have different IsLoot values.
	Check(TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_Cart.ID_A_Cart_C"), true);
	Check(TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_Cart1.ID_A_Cart1_C"), true);
	Check(TEXT("/Game/Jelly/Items/Useable/MedKit/ID_J_Medkit.ID_J_Medkit_C"), true);
	// Gadgets stay inventory items: telekinesis only moves the pickup lying in the world.
	Check(TEXT("/Game/Jelly/Items/Gadgets/Scanner/ID_J_Scanner.ID_J_Scanner_C"), true);
	Check(TEXT("/Game/Jelly/Items/Gadgets/Snap/ID_J_Snap.ID_J_Snap_C"), true);
	Check(TEXT("/Game/Jelly/Items/Gadgets/Thermal/ID_J_Thermal.ID_J_Thermal_C"), true);
	Check(TEXT("/Game/Jelly/Items/Gadgets/Camera/ID_J_Camera.ID_J_Camera_C"), true);
	Check(TEXT("/Game/Jelly/Items/Gadgets/Hologram/ID_J_Hologram.ID_J_Hologram_C"), true);
	Check(TEXT("/Game/Jelly/Items/Gadgets/DNA_Vacuum/ID_J_DNAVacuum.ID_J_DNAVacuum_C"), true);
	Check(TEXT("/Game/Jelly/Items/Gadgets/Vacuum/ID_A_Vacuum.ID_A_Vacuum_C"), true);
	Check(TEXT("/Game/Jelly/Items/Gadgets/NewDNAVacuum/ID_J_DNATank.ID_J_DNATank_C"), true);
	// This definition names its own pickup class, a child of the standard one.
	TestNotNull(TEXT("Vacuum pickup class"), LoadClass<AActor>(nullptr,
		TEXT("/Game/Jelly/Items/Gadgets/NewDNAVacuum/B_J_NewDNAVacuumPickup.B_J_NewDNAVacuumPickup_C")));
	Check(TEXT("/Game/Jelly/Items/Gadgets/NewDNAVacuum/ID_J_NewDNAVacuum.ID_J_NewDNAVacuum_C"), true);
	Check(TEXT("/Game/Jelly/Items/ID_J_TestItem.ID_J_TestItem_C"), false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomTKItemModeTest, "Lom.Telekinesis.World.ItemMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomTKItemModeTest::RunTest(const FString& Parameters)
{
	using EMode = ELomItemTelekinesisMode;
	using LomTKPickupAdapter::AllowsLegacyItem;
	using LomTKPickupAdapter::SupportsWorldItem;
	TestTrue(TEXT("Definitions default to shared physics"),
		GetDefault<ULomInventoryItemDefinition>()->TelekinesisMode == EMode::SharedPhysics);
	TestFalse(TEXT("No legacy target"), ULomTKPickupLibrary::AllowsLegacyTelekinesis(nullptr));

	UClass* Lock = LoadClass<ULomInventoryItemDefinition>(nullptr, TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_Lock.ID_A_Lock_C"));
	if (!TestNotNull(TEXT("Lock definition"), Lock)) return false;
	// Use the real loot fragments without changing the asset or its class defaults.
	auto* Item = NewObject<ULomInventoryItemDefinition>(GetTransientPackage(), Lock, NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("Transient lock"), Item)) return false;
	Item->TelekinesisMode = EMode::SharedPhysics;
	TestTrue(TEXT("Shared binds the pickup"), SupportsWorldItem(*Item));
	TestFalse(TEXT("No legacy grab on a shared target"), AllowsLegacyItem(*Item, true));
	TestTrue(TEXT("Special targets keep their existing behavior"), AllowsLegacyItem(*Item, false));

	Item->TelekinesisMode = EMode::Legacy;
	TestFalse(TEXT("Legacy skips shared binding"), SupportsWorldItem(*Item));
	TestTrue(TEXT("Legacy allows original grab"), AllowsLegacyItem(*Item, false));
	TestTrue(TEXT("Legacy takes precedence over world eligibility"), AllowsLegacyItem(*Item, true));

	Item->TelekinesisMode = EMode::Disabled;
	TestFalse(TEXT("Disabled blocks shared physics"), SupportsWorldItem(*Item));
	TestFalse(TEXT("Disabled blocks legacy even outside the pilot"), AllowsLegacyItem(*Item, false));
	TestFalse(TEXT("Disabled blocks legacy in Jelly"), AllowsLegacyItem(*Item, true));

	UClass* Cart = LoadClass<ULomInventoryItemDefinition>(nullptr, TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_Cart.ID_A_Cart_C"));
	if (!TestNotNull(TEXT("Cart definition"), Cart)) return false;
	auto* CartItem = NewObject<ULomInventoryItemDefinition>(GetTransientPackage(), Cart, NAME_None, RF_Transient);
	CartItem->TelekinesisMode = EMode::SharedPhysics;
	TestTrue(TEXT("Non-loot cart supports binding"), SupportsWorldItem(*CartItem));
	TestFalse(TEXT("Shared cart blocks legacy"), AllowsLegacyItem(*CartItem, true));
	CartItem->TelekinesisMode = EMode::Legacy;
	TestFalse(TEXT("Legacy cart skips binding"), SupportsWorldItem(*CartItem));
	TestTrue(TEXT("Legacy cart uses original ability"), AllowsLegacyItem(*CartItem, false));
	CartItem->TelekinesisMode = EMode::Disabled;
	TestFalse(TEXT("Disabled cart skips binding"), SupportsWorldItem(*CartItem));
	TestFalse(TEXT("Disabled cart blocks original ability"), AllowsLegacyItem(*CartItem, false));
	return true;
}
#endif

namespace LomTKTests
{
	bool TryClaimArena(const TSharedRef<FString>& Command);
}

namespace LomTKPickupTests
{
	// Keep expected values independent of the pilot's profile reader.
	struct FPickupCase
	{
		const TCHAR* Key;
		const TCHAR* Definition;
		float RestKg;
		float HeldKg;
	};

	static constexpr FPickupCase Cases[] = {
		{ TEXT("lock"), TEXT("ID_A_Lock"), 1.f, 1.f },
		{ TEXT("desk"), TEXT("ID_A_OfficeDesk"), 0.5f, 1.f },
		{ TEXT("box"), TEXT("ID_A_MetalBox"), 8.f, 8.f }
	};

	static bool IsArena(UWorld* World)
	{
		return IsValid(World) && World->WorldType == EWorldType::PIE && !World->bIsTearingDown
			&& World->GetPackage()->GetName() == FString(TEXT("/Game/Prototypes/TK01/"))
				+ World->StreamingLevelsPrefix + TEXT("L_TK01");
	}

	static bool IsPickup(const AActor* Actor)
	{
		if (!IsValid(Actor)) return false;
		for (const UClass* Class = Actor->GetClass(); Class; Class = Class->GetSuperClass())
		{
			if (Class->GetPathName() == TEXT("/Game/Jelly/Items/Base/B_Pickupable.B_Pickupable_C")) return true;
		}
		return false;
	}

	static bool HasDefinition(AActor* Pickup, const FPickupCase& Item)
	{
		const auto* Field = FindFProperty<FClassProperty>(Pickup->GetClass(), TEXT("InventoryItemDef"));
		const UObject* Value = Field ? Field->GetObjectPropertyValue_InContainer(Pickup) : nullptr;
		return IsValid(Value) && Value->GetPathName() == FString::Printf(
			TEXT("/Game/AllienTookMyStaff/ItemsS/%s.%s_C"), Item.Definition, Item.Definition);
	}

	static bool LegacyGripDisabled(AActor* Actor)
	{
		const auto* Field = FindFProperty<FBoolProperty>(Actor->GetClass(), TEXT("CanGrab"));
		return Field && !Field->GetPropertyValue_InContainer(Actor);
	}

	// The stock arena contains only the cube and beam. Never adopt an existing pickup.
	static int32 CountPickups(UWorld* World)
	{
		int32 Count = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (IsPickup(*It)) ++Count;
		}
		return Count;
	}

	struct FView
	{
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<ALomTelekinesisBody> Body;
		TWeakObjectPtr<AActor> Pickup;
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		double StartZ = 0;

		bool Resolve(UStaticMesh* ExpectedAsset)
		{
			if (CountPickups(World.Get()) != 1) return false;
			for (TActorIterator<ALomTelekinesisBody> It(World.Get()); It; ++It)
			{
				UStaticMeshComponent* Physical = It->GetMesh();
				if (!IsValid(Physical) || !Physical->IsRegistered() || !Physical->GetStaticMesh()) continue;
				AActor* Owner = Physical->GetOwner();
				if (!IsPickup(Owner) || Owner->GetRootComponent() != Physical || !Physical->IsSimulatingPhysics()
					|| !Owner->GetIsReplicated() || !Owner->IsReplicatingMovement() || !It->GetIsReplicated()
					|| (ExpectedAsset && Physical->GetStaticMesh() != ExpectedAsset)
					|| !LegacyGripDisabled(Owner)) continue;
				if (Body.IsValid() && Body.Get() != *It) return false;
				Body = *It;
				Pickup = Owner;
				Mesh = Physical;
				StartZ = Physical->GetComponentLocation().Z;
				return true;
			}
			return false;
		}

		bool Intact() const
		{
			return Body.IsValid() && Pickup.IsValid() && Mesh.IsValid()
				&& Body->GetMesh() == Mesh.Get() && Mesh->GetOwner() == Pickup.Get()
				&& Mesh->IsRegistered() && Mesh->GetStaticMesh() && Mesh->IsSimulatingPhysics()
				&& Pickup->GetRootComponent() == Mesh.Get() && Pickup->IsReplicatingMovement()
				&& LegacyGripDisabled(Pickup.Get());
		}

		bool PresentationMatches(bool bExpectCopy, bool bLog = false) const
		{
			// The physical mesh belongs to the pickup. Inspect both actors so the test also
			// detects a visible placeholder cube or a second pickup mesh, even with NullRHI.
			const UStaticMeshComponent* VisibleCopy = nullptr;
			int32 Copies = 0;
			const AActor* Owners[] = { Body.Get(), Pickup.Get() };
			for (const AActor* Owner : Owners)
			{
				TInlineComponentArray<UStaticMeshComponent*> Parts(Owner);
				for (const UStaticMeshComponent* Part : Parts)
				{
					if (!IsValid(Part) || !Part->IsRegistered() || !Part->IsVisible() || Part == Mesh.Get()) continue;
					if (Owner == Pickup.Get() && Part->GetStaticMesh() != Mesh->GetStaticMesh()) continue;
					VisibleCopy = Part;
					++Copies;
				}
			}
			const bool bCorrectCopy = Copies == 1 && VisibleCopy && VisibleCopy->GetStaticMesh() == Mesh->GetStaticMesh()
				&& !VisibleCopy->IsSimulatingPhysics() && VisibleCopy->GetCollisionEnabled() == ECollisionEnabled::NoCollision
				&& !VisibleCopy->GetGenerateOverlapEvents() && !VisibleCopy->GetIsReplicated();
			const UStaticMeshComponent* Display = bExpectCopy ? VisibleCopy : Mesh.Get();
			const bool bMatches = Display && Body->IsShowingVisualMesh() == bExpectCopy && Mesh->IsVisible() != bExpectCopy
				&& (bExpectCopy ? bCorrectCopy : Copies == 0)
				&& (Body->HasAuthority() || Body->IsActorTickEnabled() == bExpectCopy)
				&& Display->GetComponentTransform().Equals(Body->GetVisualTransform(), 1.e-3);
			if (bLog)
			{
				UE_LOG(LogTemp, Display, TEXT("TK06 pickup world=%s expectedCopy=%d showing=%d physicalVisible=%d copies=%d validCopy=%d tick=%d matches=%d"),
					*World->GetName(), bExpectCopy, Body->IsShowingVisualMesh(), Mesh->IsVisible(), Copies, bCorrectCopy,
					Body->IsActorTickEnabled(), bMatches);
			}
			return bMatches;
		}

		bool StateMatches(const FPickupCase& Item, int32 Grips) const
		{
			const bool bHeld = Grips > 0;
			return Body->GetGripCount() == Grips && Body->GetMinGrabbers() == 1
				&& FMath::IsNearlyEqual(Mesh->GetMass(), bHeld ? Item.HeldKg : Item.RestKg, 0.01f)
				&& FMath::IsNearlyEqual(Mesh->GetLinearDamping(), bHeld ? 10.f : 2.f, 0.01f)
				&& FMath::IsNearlyEqual(Mesh->GetAngularDamping(), !bHeld ? 5.f : Body->HangsFromGrips() ? LomTKCarryRules::HangingAngularDamping : 18.f, 0.01f)
				&& PresentationMatches(bHeld && !Body->HasAuthority());
		}

		bool Gone() const
		{
			return !Body.IsValid() && !Pickup.IsValid() && (!Mesh.IsValid() || !Mesh->IsRegistered())
				&& CountPickups(World.Get()) == 0;
		}

		void LogState() const
		{
			if (!IsArena(World.Get())) return;
			UStaticMeshComponent* Current = Body.IsValid() ? Body->GetMesh() : nullptr;
			AActor* Owner = IsValid(Current) ? Current->GetOwner() : nullptr;
			UE_LOG(LogTemp, Display, TEXT("TK01 pickup world=%s pickups=%d body=%s owner=%s asset=%s grips=%d z=%.1f"),
				*World->GetName(), CountPickups(World.Get()), *GetNameSafe(Body.Get()), *GetNameSafe(Owner),
				*GetNameSafe(IsValid(Current) ? Current->GetStaticMesh() : nullptr),
				Body.IsValid() ? Body->GetGripCount() : -1,
				IsValid(Current) ? Current->GetComponentLocation().Z : 0.);
			if (Intact())
			{
				UE_LOG(LogTemp, Display, TEXT("TK07 pickup world=%s min=%d kg=%.3f linear=%.3f angular=%.3f"),
					*World->GetName(), Body->GetMinGrabbers(), Mesh->GetMass(), Mesh->GetLinearDamping(), Mesh->GetAngularDamping());
				PresentationMatches(!Body->HasAuthority() && Body->GetGripCount() >= Body->GetMinGrabbers(), true);
			}
		}
	};

	struct FRun
	{
		explicit FRun(const FPickupCase& InItem) : Item(InItem) {}

		const FPickupCase Item;
		TSharedRef<FString> Command = MakeShared<FString>(TEXT("Lom.TK01.Pickup"));
		FView Server;
		TArray<FView> Clients;
		TArray<TWeakObjectPtr<ALomTK01Character>> Players;
		enum class EPhase { Replication, Lift, SingleGrip, Release, Destruction };
		EPhase Phase = EPhase::Replication;
		double Deadline = 0;
		FVector Target = FVector::ZeroVector;

		bool Finish(const TCHAR* Failure)
		{
			if (Failure)
			{
				UE_LOG(LogTemp, Warning, TEXT("TK01 pickup FAIL phase=%d reason=%s item=%s"), int32(Phase), Failure, Item.Key);
				Server.LogState();
				for (const FView& Client : Clients) Client.LogState();
				if (IsArena(Server.World.Get()) && Server.Body.IsValid()) Server.Body->Destroy();
				// Only the server pickup previously identified through our own body is ours to clean up.
				if (IsArena(Server.World.Get()) && Server.Pickup.IsValid()) Server.Pickup->Destroy();
			}
			else
			{
				UE_LOG(LogTemp, Display, TEXT("TK01 pickup PASS clients=%d grips=2 released=1 orphans=0 TK06 serverPhysical=1 visibleCopiesPerClient=1 restored=1 TK07 item=%s profiles=0/2/1/0"),
					Clients.Num(), Item.Key);
			}
			return false;
		}

		bool Tick(float)
		{
			if (!IsArena(Server.World.Get())) return Finish(TEXT("server left arena"));
			for (const FView& Client : Clients)
			{
				if (!IsArena(Client.World.Get())) return Finish(TEXT("client left arena"));
			}
			if (FPlatformTime::Seconds() >= Deadline) return Finish(TEXT("timeout"));
			if (Phase == EPhase::Destruction)
			{
				if (!Server.Gone()) return true;
				for (const FView& Client : Clients) if (!Client.Gone()) return true;
				return Finish(nullptr);
			}
			if (!Server.Body.IsValid()) return Finish(TEXT("server body lost"));
			for (const auto& Player : Players)
			{
				if (!Player.IsValid() || !Player->IsPlayerControlled()) return Finish(TEXT("player lost"));
			}

			if (Phase == EPhase::Replication)
			{
				if (!Server.Resolve(nullptr)) return true;
				if (!HasDefinition(Server.Pickup.Get(), Item)) return Finish(TEXT("unexpected B_Pickupable.InventoryItemDef"));
				if (!Server.StateMatches(Item, 0)) return true;
				for (FView& Client : Clients)
				{
					if (!Client.Resolve(Server.Mesh->GetStaticMesh()) || !Client.StateMatches(Item, 0)
						|| FVector::Dist(Client.Mesh->GetComponentLocation(), Server.Mesh->GetComponentLocation()) > 30.) return true;
				}
				const FVector Anchor = Server.Mesh->GetCenterOfMass();
				Target = Anchor + FVector(0, 0, 125);
				UE_LOG(LogTemp, Display, TEXT("TK01 pickup %s owner=%s mesh=%s kg=%.2f anchor=%s clients=%d"),
					Item.Definition, *Server.Pickup->GetName(), *Server.Mesh->GetStaticMesh()->GetPathName(),
					Server.Mesh->GetMass(), *Anchor.ToString(), Clients.Num());
				for (int32 I = 0; I < 2; ++I)
				{
					if (!Server.Body->TryGrip(Players[I].Get(), I + 1, Anchor, Target))
						return Finish(TEXT("server rejected grip"));
				}
				Phase = EPhase::Lift;
				return true;
			}

			if (!Server.Intact()) return Finish(TEXT("server lost pickup mesh or movement replication"));
			if (!Server.PresentationMatches(false)) return Finish(TEXT("server replaced physical pickup presentation"));
			if (Phase == EPhase::SingleGrip && !Server.StateMatches(Item, 1))
				return Finish(TEXT("server lost held state after first release"));
			for (const FView& Client : Clients)
			{
				if (!Client.Intact() || Client.Mesh->GetStaticMesh() != Server.Mesh->GetStaticMesh())
					return Finish(TEXT("client lost pickup mesh or movement replication"));
				// Both replica counts are valid in flight, but the held state must never drop.
				if (Phase == EPhase::SingleGrip && !Client.StateMatches(Item, 2) && !Client.StateMatches(Item, 1))
					return Finish(TEXT("client lost held state after first release"));
			}
			if (Phase == EPhase::Lift || Phase == EPhase::SingleGrip)
			{
				const int32 First = Phase == EPhase::Lift ? 0 : 1;
				const int32 Grips = 2 - First;
				for (int32 I = First; I < 2; ++I)
				{
					if (!Server.Body->UpdateGrip(Players[I].Get(), I + 1, Target)) return Finish(TEXT("grip expired"));
				}
				const FVector Position = Server.Mesh->GetComponentLocation();
				if (!Server.StateMatches(Item, Grips) || Server.Body->GetLastForceCount() != Grips
					|| Position.Z < Server.StartZ + 50.) return true;
				for (const FView& Client : Clients)
				{
					const FVector Replica = Client.Mesh->GetComponentLocation();
					if (!Client.StateMatches(Item, Grips) || Replica.Z < Client.StartZ + 50.
						|| FVector::Dist(Position, Replica) > 35.) return true;
				}
				UE_LOG(LogTemp, Display, TEXT("TK01 pickup lift=%.1f cm, grips=%d profile and presentation verified in all worlds"),
					Position.Z - Server.StartZ, Grips);
				// Keep updating the second grip until both clients have observed it holding alone.
				Server.Body->ReleaseGrip(Players[First].Get(), First + 1);
				Phase = Phase == EPhase::Lift ? EPhase::SingleGrip : EPhase::Release;
				return true;
			}

			if (!Server.StateMatches(Item, 0) || Server.Body->GetLastForceCount()) return true;
			// Anchors, the resting profile and presentation cleanup can arrive on different ticks.
			for (const FView& Client : Clients)
			{
				if (!Client.StateMatches(Item, 0)) return true;
			}
			if (!Server.Body->Destroy()) return Finish(TEXT("body destruction refused"));
			Phase = EPhase::Destruction;
			return true;
		}
	};

	static void RunPickup(const TArray<FString>& Args)
	{
		const FString Requested = Args.IsEmpty() ? TEXT("lock") : Args[0];
		const FPickupCase* Item = nullptr;
		for (const FPickupCase& Candidate : Cases)
		{
			if (Args.Num() <= 1 && Requested.Equals(Candidate.Key, ESearchCase::IgnoreCase))
			{
				Item = &Candidate;
				break;
			}
		}
		if (!Item)
		{
			UE_LOG(LogTemp, Warning, TEXT("Usage: Lom.TK01.Pickup [lock|desk|box]"));
			return;
		}
		const TSharedRef<FRun> Run = MakeShared<FRun>(*Item);
		if (!GEngine || !LomTKTests::TryClaimArena(Run->Command))
		{
			Run->Finish(TEXT("arena unavailable"));
			return;
		}
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!IsArena(World)) continue;
			if (!World->HasBegunPlay() || CountPickups(World) != 0)
			{
				Run->Finish(TEXT("L_TK01 not ready or already contains a pickup"));
				return;
			}
			if (World->GetNetMode() == NM_Client)
			{
				APlayerController* PC = World->GetFirstPlayerController();
				if (!PC || !PC->IsLocalController() || !Cast<ALomTK01Character>(PC->GetPawn()))
				{
					Run->Finish(TEXT("client pawn not ready"));
					return;
				}
				Run->Clients.AddDefaulted_GetRef().World = World;
			}
			else if (!Run->Server.World.IsValid() && (World->GetNetMode() == NM_DedicatedServer || World->GetNetMode() == NM_ListenServer))
			{
				Run->Server.World = World;
				for (auto It = World->GetPlayerControllerIterator(); It; ++It)
				{
					APlayerController* PC = It->Get();
					auto* Player = PC ? Cast<ALomTK01Character>(PC->GetPawn()) : nullptr;
					if (IsValid(Player) && Player->IsPlayerControlled()) Run->Players.Add(Player);
				}
			}
			else
			{
				Run->Finish(TEXT("ambiguous arena server"));
				return;
			}
		}
		UWorld* Server = Run->Server.World.Get();
		if (!Server || Run->Players.Num() != 2 || Run->Clients.Num() != (Server->GetNetMode() == NM_DedicatedServer ? 2 : 1))
		{
			Run->Finish(TEXT("requires two players in one L_TK01 PIE process"));
			return;
		}

		// Keep the whole mesh clear of the beam and floor, even with an off-centre pivot.
		const FName Key(Item->Key);
		FBox Bounds(ForceInit);
		if (!LomTKPickupAdapter::GetItemBounds(Key, Bounds) || !Bounds.IsValid)
		{
			Run->Finish(TEXT("item bounds unavailable"));
			return;
		}
		const FVector Center = Bounds.GetCenter();
		const FTransform Spawn(FVector(-FMath::Max(135., Bounds.GetExtent().X + 45.) - Center.X,
			-80. - Center.Y, 30. - Bounds.Min.Z));
		Run->Server.Body = LomTKPickupAdapter::SpawnItem(Server, Spawn, Key);
		if (!Run->Server.Body.IsValid())
		{
			Run->Finish(TEXT("SpawnItem failed"));
			return;
		}
		Run->Deadline = FPlatformTime::Seconds() + 20.;
		UE_LOG(LogTemp, Display, TEXT("TK01 pickup started body=%s clients=%d timeout=20s item=%s"),
			*Run->Server.Body->GetName(), Run->Clients.Num(), Item->Key);
		// Wall-clock timeout also covers a paused PIE world. Returning false releases the arena claim.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Run](float DeltaTime) { return Run->Tick(DeltaTime); }), 0.025f);
	}

	static FAutoConsoleCommand PickupCommand(TEXT("Lom.TK01.Pickup"),
		TEXT("Test Jelly pickup physics and presentation in two-player L_TK01 PIE. Args: lock (default), desk or box."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunPickup));
}

#endif
