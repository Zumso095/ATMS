#include "Telekinesis/LomTKPickupAdapter.h"
#include "AI/LomHunterCombatComponent.h"
#include "Telekinesis/LomTKBeamComponent.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Components/ActorComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/LomInventoryItemDefinition.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Telekinesis/LomGameplayAbility_Telekinesis.h"
#include "Telekinesis/LomJellyTKPilot.h"
#include "Telekinesis/LomTKCarryRules.h"
#include "TimerManager.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogLomTKPickup, Log, All);

namespace LomTKPickupAdapter
{
	static constexpr TCHAR PickupPath[] = TEXT("/Game/Jelly/Items/Base/B_Pickupable.B_Pickupable_C");
	static constexpr TCHAR CartPath[] = TEXT("/Game/Jelly/Items/Base/B_Pickupable_Cart.B_Pickupable_Cart_C");

	enum class EPickupKind : uint8 { Unsupported, Loot, Cart };

	static EPickupKind ClassKind(const UClass* Class)
	{
		// DNA tanks, sabotage items and gadget pickups derive from the standard pickup.
		static const FName Loot(TEXT("B_Pickupable_C")), Cart(TEXT("B_Pickupable_Cart_C"));
		for (; Class; Class = Class->GetSuperClass())
		{
			if (Class->GetFName() == Cart && Class->GetPathName() == CartPath) return EPickupKind::Cart;
			if (Class->GetFName() == Loot && Class->GetPathName() == PickupPath) return EPickupKind::Loot;
		}
		return EPickupKind::Unsupported;
	}

	static EPickupKind ActorKind(const AActor* Actor)
	{
		return IsValid(Actor) ? ClassKind(Actor->GetClass()) : EPickupKind::Unsupported;
	}

	/** The smoothed copy shows only the root mesh. Liquid, spare tanks and labels would trail behind it. */
	static bool HasExtraMeshes(const AActor& Pickup)
	{
		TInlineComponentArray<UMeshComponent*> Meshes(&Pickup);
		return Meshes.ContainsByPredicate([&Pickup](const UMeshComponent* Mesh) { return Mesh != Pickup.GetRootComponent(); });
	}

	struct FPickupData
	{
		EPickupKind Kind = EPickupKind::Unsupported;
		UClass* Definition = nullptr;
		FLomTKPhysicsProfile Rest;
		FLomTKPhysicsProfile Held;
		FBox Bounds = FBox(ForceInit);
	};

	static UClass* LoadDefinition(FName Item)
	{
		// Never use console input as an asset path.
		static const TMap<FName, FString> Items = {
			{TEXT("lock"), TEXT("ID_A_Lock")}, {TEXT("gold"), TEXT("ID_A_GoldBar")},
			{TEXT("box"), TEXT("ID_A_MetalBox")}, {TEXT("desk"), TEXT("ID_A_OfficeDesk")},
			{TEXT("chest"), TEXT("ID_A_Chest")}, {TEXT("barrel"), TEXT("ID_A_PlasticBarrel")},
			{TEXT("microwave"), TEXT("ID_A_MicroWave")}, {TEXT("hammer"), TEXT("ID_A_Hammer1")},
			{TEXT("cart"), TEXT("ID_A_Cart")}
		};
		const FString* Name = Items.Find(Item);
		if (!Name) return nullptr;
		const FString Path = FString::Printf(TEXT("/Game/AllienTookMyStaff/ItemsS/%s.%s_C"), **Name, **Name);
		return LoadClass<ULomInventoryItemDefinition>(nullptr, *Path);
	}

	static bool ReadNumber(const UObject* Data, FName Name, float& Out)
	{
		const FProperty* Field = Data->GetClass()->FindPropertyByName(Name);
		if (const auto* Single = CastField<FFloatProperty>(Field))
		{
			Out = Single->GetPropertyValue_InContainer(Data);
			return FMath::IsFinite(Out);
		}
		if (const auto* Real = CastField<FDoubleProperty>(Field))
		{
			const double Value = Real->GetPropertyValue_InContainer(Data);
			if (!FMath::IsFinite(Value) || FMath::Abs(Value) > MAX_flt) return false;
			Out = static_cast<float>(Value);
			return true;
		}
		return false;
	}

	static bool ReadProfiles(const UObject* Data, FLomTKPhysicsProfile& Rest, FLomTKPhysicsProfile& Held)
	{
		// AnagullrDamping is the serialized Blueprint field name.
		if (!ReadNumber(Data, TEXT("Mass"), Rest.MassKg)
			|| !ReadNumber(Data, TEXT("LinearDamping"), Rest.LinearDamping)
			|| !ReadNumber(Data, TEXT("AnagullrDamping"), Rest.AngularDamping)
			|| !ReadNumber(Data, TEXT("TKMass"), Held.MassKg)
			|| !ReadNumber(Data, TEXT("TKLinearDamping"), Held.LinearDamping)
			|| !ReadNumber(Data, TEXT("TKAngularDamping"), Held.AngularDamping)) return false;
		// Zero means "not set", as in B_Pickupable.ApplyItemPhysics. Gadgets rely on it.
		const auto Default = [](float& Value, float Fallback) { if (Value == 0.f) Value = Fallback; };
		Default(Rest.LinearDamping, 2.f);
		Default(Rest.AngularDamping, 5.f);
		Default(Held.LinearDamping, 10.f);
		Default(Held.AngularDamping, 18.f);
		return Rest.IsValid() && Held.IsValid();
	}

	static EPickupKind DefinitionKind(const UObject* Data)
	{
		// Read the soft path without loading a class during scanning or legacy aim assist.
		FSoftObjectPath ActorPath;
		const FProperty* ActorClass = Data->GetClass()->FindPropertyByName(TEXT("PickupActorClass"));
		if (const auto* SoftClass = CastField<FSoftClassProperty>(ActorClass))
		{
			ActorPath = SoftClass->GetPropertyValue_InContainer(Data).ToSoftObjectPath();
		}
		else
		{
			const auto* Path = CastField<FStructProperty>(ActorClass);
			if (!Path || !Path->Struct || Path->Struct->GetFName() != TEXT("SoftClassPath")) return EPickupKind::Unsupported;
			ActorPath = *Path->ContainerPtrToValuePtr<FSoftClassPath>(Data);
		}
		if (ActorPath.IsNull()) return EPickupKind::Loot;
		static const FSoftObjectPath CartClass(CartPath);
		if (ActorPath == CartClass) return EPickupKind::Cart;
		// A placed pickup has already loaded its own class.
		return ClassKind(Cast<UClass>(ActorPath.ResolveObject()));
	}

	static UStaticMesh* LoadMesh(const UObject* Data)
	{
		if (const auto* Soft = FindFProperty<FSoftObjectProperty>(Data->GetClass(), TEXT("Mesh")))
		{
			return Cast<UStaticMesh>(Soft->GetPropertyValue_InContainer(Data).LoadSynchronous());
		}
		if (const auto* Path = FindFProperty<FStructProperty>(Data->GetClass(), TEXT("Mesh")))
		{
			if (!Path->Struct || Path->Struct->GetFName() != TEXT("SoftObjectPath")) return nullptr;
			return Cast<UStaticMesh>(Path->ContainerPtrToValuePtr<FSoftObjectPath>(Data)->TryLoad());
		}
		const auto* Hard = FindFProperty<FObjectProperty>(Data->GetClass(), TEXT("Mesh"));
		return Hard ? Cast<UStaticMesh>(Hard->GetObjectPropertyValue_InContainer(Data)) : nullptr;
	}

	static const ULomInventoryItemDefinition* ItemDefaults(UClass* Definition)
	{
		if (!IsValid(Definition) || !Definition->IsChildOf(ULomInventoryItemDefinition::StaticClass())) return nullptr;
		return Definition->GetDefaultObject<ULomInventoryItemDefinition>();
	}

	static const ULomInventoryItemFragment* ReadDefinition(const ULomInventoryItemDefinition* Item, FPickupData& Out)
	{
		// Decide before binding, including diagnostic spawns.
		if (!IsValid(Item) || Item->TelekinesisMode != ELomItemTelekinesisMode::SharedPhysics) return nullptr;
		const ULomInventoryItemFragment* Specific = nullptr;
		const ULomInventoryItemFragment* Pickup = nullptr;
		for (const auto* Fragment : Item->Fragments)
		{
			if (!IsValid(Fragment)) continue;
			const FName Type = Fragment->GetClass()->GetFName();
			if (Type == TEXT("B_J_SpecificData_C") && !Specific) Specific = Fragment;
			if (Type == TEXT("B_InventoryFragment_PickUpData_C") && !Pickup) Pickup = Fragment;
		}
		if (!Specific || !Pickup) return nullptr;
		Out.Kind = DefinitionKind(Pickup);
		if (Out.Kind == EPickupKind::Unsupported || !ReadProfiles(Specific, Out.Rest, Out.Held)) return nullptr;
		// Shared physics counts players by the rest mass. An item that is heavy at rest and light when
		// held would become too heavy for one player, so it stays on the original ability. Loot and
		// carts keep their own rule.
		const auto* Loot = FindFProperty<FBoolProperty>(Specific->GetClass(), TEXT("IsLoot"));
		if (Out.Kind == EPickupKind::Loot && Loot && !Loot->GetPropertyValue_InContainer(Specific)
			&& LomTKCarryRules::RequiredGrabbers(Out.Rest.MassKg) > LomTKCarryRules::RequiredGrabbers(Out.Held.MassKg)) return nullptr;
		Out.Definition = Item->GetClass();
		return Pickup;
	}

	static bool ReadWorldPickup(const AActor* Actor, const ULomInventoryItemDefinition* Item, FPickupData& Out)
	{
		// A cart ID assigned to a plain pickup must not change that actor's physics.
		return ReadDefinition(Item, Out) && ActorKind(Actor) == Out.Kind;
	}

	bool SupportsWorldItem(UClass* Definition)
	{
		const auto* Item = ItemDefaults(Definition);
		return IsValid(Item) && SupportsWorldItem(*Item);
	}

	bool SupportsWorldItem(const ULomInventoryItemDefinition& Item)
	{
		FPickupData Data;
		return ReadDefinition(&Item, Data) != nullptr;
	}

	bool AllowsLegacyItem(const ULomInventoryItemDefinition& Item, bool bSharedTarget)
	{
		return Item.TelekinesisMode == ELomItemTelekinesisMode::Legacy
			|| (Item.TelekinesisMode == ELomItemTelekinesisMode::SharedPhysics && !bSharedTarget);
	}

	static FGameplayAbilitySpecHandle WorldGrant(APawn* Pawn)
	{
		if (!IsValid(Pawn) || !Pawn->HasActorBegunPlay() || !Pawn->IsPlayerControlled()) return {};
		auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Pawn, true);
		if (!IsValid(ASC) || ASC->GetAvatarActor() != Pawn) return {};
		const auto* Spec = ULomGameplayAbility_Telekinesis::FindUniqueGrant(ASC);
		return Spec ? Spec->Handle : FGameplayAbilitySpecHandle();
	}

	static bool HasSharedInput(UWorld* World)
	{
		// A grant may precede the first discovery pass. On the server this also
		// protects a shared item from legacy grabs by players without the grant.
		for (auto It = World->GetPlayerControllerIterator(); It; ++It)
		{
			auto* PC = It->Get();
			if (IsValid(PC) && WorldGrant(PC->GetPawn()).IsValid()) return true;
		}
		// Only the owner receives its grant handle. Other clients can still see
		// the replicated input component, or a body awaiting unbinding.
		if (World->GetNetMode() == NM_Client)
		{
			for (TActorIterator<APawn> It(World); It; ++It)
				if (auto* Pilot = It->FindComponentByClass<ULomJellyTKPilot>(); Pilot && Pilot->IsWorldInput()) return true;
		}
		for (TActorIterator<ALomTKJellyPickupBody> It(World); It; ++It)
			if (It->IsWorldPickup() && !It->IsActorBeingDestroyed()) return true;
		return false;
	}

	static UClass* ItemClass(const AActor* Pickup)
	{
		const auto* Field = FindFProperty<FClassProperty>(Pickup->GetClass(), TEXT("InventoryItemDef"));
		return Field ? Cast<UClass>(Field->GetObjectPropertyValue_InContainer(Pickup)) : nullptr;
	}

	void ReadHolderSettings(const AActor* Item, float& Heavy, TSubclassOf<UGameplayEffect>& Effect)
	{
		const auto* Definition = IsValid(Item) ? ItemDefaults(ItemClass(Item)) : nullptr;
		if (!Definition) return;
		for (const auto* Data : Definition->Fragments)
		{
			if (!IsValid(Data) || Data->GetClass()->GetFName() != TEXT("B_J_SpecificData_C")) continue;
			float Value = 0.f;
			if (ReadNumber(Data, TEXT("Heavy"), Value)) Heavy = Value;
			const auto* Property = FindFProperty<FClassProperty>(Data->GetClass(), TEXT("Effect"));
			if (Property) Effect = Cast<UClass>(Property->GetObjectPropertyValue_InContainer(Data));
			return;
		}
	}

	static bool ResolveItem(FName Item, FPickupData& Out)
	{
		const auto* Pickup = ReadDefinition(ItemDefaults(LoadDefinition(Item)), Out);
		if (!Pickup)
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("TK07 unavailable item, invalid loot profiles or custom actor: %s"), *Item.ToString());
			return false;
		}
		// Only placement/spawn loads synchronously. The pickup's own ApplyMesh may still finish later.
		const UStaticMesh* Asset = LoadMesh(Pickup);
		if (IsValid(Asset))
		{
			Out.Bounds = Asset->GetBoundingBox();
			if (Out.Bounds.IsValid && !Out.Bounds.Min.ContainsNaN() && !Out.Bounds.Max.ContainsNaN()
				&& Out.Bounds.GetSize().GetMin() > 0.) return true;
		}
		UE_LOG(LogLomTKPickup, Warning, TEXT("TK07 %s has no usable pickup mesh bounds"), *Item.ToString());
		return false;
	}

	bool GetItemBounds(FName Item, FBox& Bounds)
	{
		FPickupData Data;
		if (!ResolveItem(Item, Data)) return false;
		Bounds = Data.Bounds;
		return true;
	}

	static UActorComponent* GetPickupComponent(AActor* Pickup, FName Name)
	{
		const auto* Field = FindFProperty<FObjectProperty>(Pickup->GetClass(), Name);
		auto* Component = Field ? Cast<UActorComponent>(Field->GetObjectPropertyValue_InContainer(Pickup)) : nullptr;
		return IsValid(Component) && Component->GetOwner() == Pickup ? Component : nullptr;
	}

	static UStaticMeshComponent* ReadyWorldMesh(AActor* Pickup)
	{
		if (!IsValid(Pickup) || !Pickup->HasActorBegunPlay() || Pickup->IsActorBeingDestroyed()
			|| !Pickup->GetIsReplicated() || Pickup->GetOwner() || Pickup->IsHidden()) return nullptr;
		auto* Mesh = Cast<UStaticMeshComponent>(GetPickupComponent(Pickup, TEXT("StaticMesh")));
		return Mesh && Mesh == Pickup->GetRootComponent() && Mesh->IsRegistered() && Mesh->GetStaticMesh()
			&& !Mesh->GetAttachParent() && Mesh->IsSimulatingPhysics() && Mesh->IsQueryCollisionEnabled()
			&& Mesh->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block ? Mesh : nullptr;
	}

	static UStaticMeshComponent* PreparePickup(AActor* Pickup, bool bWorld)
	{
		if (!IsValid(Pickup) || Pickup->IsTemplate() || Pickup->IsActorBeingDestroyed()
			|| ActorKind(Pickup) == EPickupKind::Unsupported || !Pickup->GetIsReplicated() || Pickup->GetOwner())
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK expected a live, unowned, replicated B_Pickupable"));
			return nullptr;
		}

		auto* Mesh = Cast<UStaticMeshComponent>(GetPickupComponent(Pickup, TEXT("StaticMesh")));
		if (!Mesh || Mesh != Pickup->GetRootComponent() || Mesh->GetAttachParent())
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK incompatible pickup %s root=%s mesh=%s"),
				*Pickup->GetName(), *GetNameSafe(Pickup->GetRootComponent()), *GetNameSafe(Mesh));
			return nullptr;
		}
		if (!Pickup->HasActorBegunPlay() || !Mesh->IsRegistered()) return nullptr;

		// The legacy ability also traces Visibility. Only this instance opts out.
		const auto* CanGrab = FindFProperty<FBoolProperty>(Pickup->GetClass(), TEXT("CanGrab"));
		if (!CanGrab) return nullptr;
		CanGrab->SetPropertyValue_InContainer(Pickup, false);

		if (Mesh->GetIsReplicated()) Mesh->SetIsReplicated(false);
		EPhysicsReplicationMode Mode = EPhysicsReplicationMode::PredictiveInterpolation;
#if UE_BUILD_DEVELOPMENT && !WITH_EDITOR
		if (FParse::Param(FCommandLine::Get(), TEXT("JellyTKDefaultPhysics"))) Mode = EPhysicsReplicationMode::Default;
#endif
		Pickup->SetPhysicsReplicationMode(Mode);
		Pickup->SetReplicateMovement(true);

		// OnRep_BaseMesh -> ApplyMesh loads asynchronously. Never simulate a placeholder
		// or derive a mass from it. The bound pilot retries when the client is ready.
		if (!Mesh->GetStaticMesh() || !Mesh->IsSimulatingPhysics())
		{
			return nullptr;
		}
		if (!Mesh->IsQueryCollisionEnabled())
		{
			Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		}
		const float MassKg = Mesh->GetMass();
		if (!FMath::IsFinite(MassKg) || MassKg <= 0.f)
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK pickup has invalid mass %.3f kg"), MassKg);
			return nullptr;
		}
		if (!bWorld)
		{
			Mesh->SetUseCCD(true);
			Mesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
			Mesh->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		}
		if (!Pickup->IsReplicatingMovement() || !Mesh->IsQueryCollisionEnabled() || !Mesh->IsSimulatingPhysics()
			|| Mesh->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block
			|| Mesh->GetIsReplicated())
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK failed to isolate pickup physics on %s"), *Pickup->GetName());
			return nullptr;
		}
		return Mesh;
	}

	ALomTelekinesisBody* SpawnItem(UWorld* World, const FTransform& Transform, FName Item)
	{
		if (!IsValid(World) || World->bIsTearingDown || !World->IsGameWorld() || World->GetNetMode() == NM_Client || !Transform.IsValid())
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK pickup spawn needs a server game world and valid transform"));
			return nullptr;
		}
		FPickupData Data;
		if (!ResolveItem(Item, Data)) return nullptr;
		UClass* PickupClass = LoadClass<AActor>(nullptr, Data.Kind == EPickupKind::Cart ? CartPath : PickupPath);
		const auto* Definition = PickupClass ? FindFProperty<FClassProperty>(PickupClass, TEXT("InventoryItemDef")) : nullptr;
		if (!Definition || !Definition->MetaClass || !Data.Definition->IsChildOf(Definition->MetaClass))
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK cannot set B_Pickupable.InventoryItemDef to %s"), *Data.Definition->GetName());
			return nullptr;
		}

		constexpr auto Handling = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* Pickup = World->SpawnActorDeferred<AActor>(PickupClass, Transform, nullptr, nullptr, Handling);
		if (!IsValid(Pickup))
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK deferred B_Pickupable spawn failed"));
			return nullptr;
		}
		Definition->SetObjectPropertyValue_InContainer(Pickup, Data.Definition);
		Pickup->FinishSpawning(Transform);
		if (!IsValid(Pickup) || Definition->GetObjectPropertyValue_InContainer(Pickup) != Data.Definition)
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK pickup lost during spawn or InventoryItemDef changed"));
			if (IsValid(Pickup)) Pickup->Destroy();
			return nullptr;
		}

		ALomTelekinesisBody* Body = World->SpawnActorDeferred<ALomTKJellyPickupBody>(
			ALomTKJellyPickupBody::StaticClass(), Transform, nullptr, nullptr, Handling);
		if (!IsValid(Body) || !Body->BindExternalPickup(Pickup, Data.Rest, Data.Held))
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK cannot bind pilot to spawned pickup"));
			if (IsValid(Body)) Body->Destroy();
			if (IsValid(Pickup)) Pickup->Destroy();
			return nullptr;
		}
		Body->FinishSpawning(Transform);
		if (!IsValid(Body) || !IsValid(Pickup))
		{
			UE_LOG(LogLomTKPickup, Warning, TEXT("JellyTK pilot or pickup lost during FinishSpawning"));
			if (IsValid(Body)) Body->Destroy();
			if (IsValid(Pickup)) Pickup->Destroy();
			return nullptr;
		}
		Pickup->ForceNetUpdate();
		UE_LOG(LogLomTKPickup, Display, TEXT("TK07 item=%s id=%s restKg=%.2f linear=%.2f angular=%.2f heldKg=%.2f tkLinear=%.2f tkAngular=%.2f"),
			*Item.ToString(), *Data.Definition->GetName(), Data.Rest.MassKg, Data.Rest.LinearDamping, Data.Rest.AngularDamping,
			Data.Held.MassKg, Data.Held.LinearDamping, Data.Held.AngularDamping);
		return Body;
	}

	ALomTelekinesisBody* SpawnLock(UWorld* World, const FTransform& Transform)
	{
		return SpawnItem(World, Transform, TEXT("lock"));
	}
}

bool ULomTKPickupLibrary::IsPickupSoundSource(AActor* Pickup)
{
	if (!IsValid(Pickup) || Pickup->IsActorBeingDestroyed()) return false;
	const UWorld* World = Pickup->GetWorld();
	if (!World || World->bIsTearingDown) return false;

	// Shared pickups are server driven. Only defer to a remote legacy holder
	// while the pickup has a live owning connection, including after release.
	if (World->GetNetMode() != NM_Client)
	{
		const auto* OwnerConnection = Pickup->GetNetConnection();
		return !Pickup->GetIsReplicated() || !IsValid(OwnerConnection)
			|| OwnerConnection->GetConnectionState() != USOCK_Open;
	}

	// A simulated copy can hit the floor too. A connection to the server alone
	// does not make this client the owner of the pickup.
	if (!Pickup->GetIsReplicated() || !IsValid(Cast<ULocalPlayer>(Pickup->GetNetOwningPlayer()))) return false;
	const auto* Driver = World->GetNetDriver();
	return IsValid(Driver) && IsValid(Driver->ServerConnection)
		&& Driver->ServerConnection->GetConnectionState() == USOCK_Open;
}

static ULomJellyTKPilot* LocalRotationPilot(AActor* Avatar)
{
	const auto* Pawn = Cast<APawn>(Avatar);
	if (!IsValid(Pawn) || !Pawn->IsLocallyControlled()) return nullptr;
	auto* Pilot = Pawn->FindComponentByClass<ULomJellyTKPilot>();
	return IsValid(Pilot) && Pilot->UsesWorldTargets() && Pilot->IsGripConfirmed()
		&& Pilot->GetHeldBody()->CanRotate() ? Pilot : nullptr;
}

bool ULomTKPickupLibrary::HasRotatablePickup(AActor* Avatar, bool bLegacyHeld)
{
	return bLegacyHeld || LocalRotationPilot(Avatar) != nullptr;
}

bool ULomTKPickupLibrary::RotateSharedPickup(AActor* Avatar, FVector2D Axis)
{
	if (auto* Pilot = LocalRotationPilot(Avatar))
	{
		Pilot->RotateGrip(Axis);
		return true;
	}
	auto* Pilot = IsValid(Avatar) ? Avatar->FindComponentByClass<ULomJellyTKPilot>() : nullptr;
	return Pilot && Pilot->ForwardLegacyRotation(Axis);
}

AActor* ULomTKPickupLibrary::ResolveJellyThrow(AActor* Avatar, AActor* LegacyItem, bool bStart)
{
	if (!IsValid(Avatar)) return nullptr;
	auto* Pilot = Avatar->FindComponentByClass<ULomJellyTKPilot>();
	return Pilot && Pilot->UsesWorldTargets() ? Pilot->ResolveThrowTarget(LegacyItem, bStart) : LegacyItem;
}

void ULomTKPickupLibrary::SubmitJellyThrow(AActor* Avatar, AActor* Target, double Impulse, FGameplayEffectSpecHandle Cost)
{
	if (!IsValid(Avatar) || !Avatar->HasAuthority() || !Cost.IsValid()) return;
	auto* Pilot = Avatar->FindComponentByClass<ULomJellyTKPilot>();
	auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Avatar, true);
	if (!Pilot || !IsValid(ASC)) return;
	// Keep the ability's original GE (including its negative-mana policy) with the vote.
	// Expired or cancelled votes never execute it.
	const bool bAccepted = Pilot->SubmitChargedThrow(Target, Impulse,
		FSimpleDelegate::CreateWeakLambda(ASC, [ASC, Cost, Source = TWeakObjectPtr<AActor>(Avatar), Item = TWeakObjectPtr<AActor>(Target)]()
		{
			if (Item.IsValid())
			{
				ULomThrowSignals::ReportPlayerThrow(Source.Get(), Item.Get(), Item->GetVelocity());
			}
			ASC->ApplyGameplayEffectSpecToSelf(*Cost.Data.Get());
		}));
	UE_LOG(LogLomTKPickup, Log, TEXT("JellyTK GA_J_ThrowItem target=%s impulse=%.1f accepted=%d"),
		*GetNameSafe(Target), Impulse, bAccepted);
}

void ULomTKPickupLibrary::EndJellyThrow(UGameplayAbility* Ability)
{
	if (!IsValid(Ability) || !Ability->IsInstantiated()) return;
	// WaitInputRelease forwards the release event, not the owner's local key-up.
	// Do not broadcast a second release or affect abilities on other tags.
	if (auto* Spec = Ability->GetCurrentAbilitySpec()) Spec->InputPressed = false;
	auto* Avatar = Ability->GetAvatarActorFromActorInfo();
	auto* Pilot = IsValid(Avatar) ? Avatar->FindComponentByClass<ULomJellyTKPilot>() : nullptr;
	if (Pilot) Pilot->EndThrowCharge();
}

bool ULomTKPickupLibrary::AllowsLegacyTelekinesis(const AActor* Candidate)
{
	if (!IsValid(Candidate) || Candidate->IsActorBeingDestroyed()) return false;
	const auto Kind = LomTKPickupAdapter::ActorKind(Candidate);
	const auto* Item = LomTKPickupAdapter::ItemDefaults(LomTKPickupAdapter::ItemClass(Candidate));
	// Doors and other non-item targets have no inventory definition. A standard pickup
	// without its replicated ID yet must wait rather than briefly accepting a disabled item.
	if (!IsValid(Item)) return Kind == LomTKPickupAdapter::EPickupKind::Unsupported;

	// The old ability can run before the first world scan, and CanGrab can be reset
	// when a player steps off an item. Check the definition on both peers every grab.
	bool bSharedTarget = false;
	UWorld* World = Candidate->GetWorld();
	LomTKPickupAdapter::FPickupData Data;
	if (Kind != LomTKPickupAdapter::EPickupKind::Unsupported && ULomJellyTKPilot::IsWorldEnabled(World)
		&& LomTKPickupAdapter::ReadWorldPickup(Candidate, Item, Data))
	{
		bSharedTarget = LomTKPickupAdapter::HasSharedInput(World);
	}
	return LomTKPickupAdapter::AllowsLegacyItem(*Item, bSharedTarget);
}

ALomTKJellyPickupBody* ULomTKPickupLibrary::FindBinding(AActor* Pickup)
{
	if (!IsValid(Pickup) || !Pickup->GetWorld()) return nullptr;
	auto* World = Pickup->GetWorld()->GetSubsystem<ULomJellyTKWorld>();
	auto* Body = World ? World->Bindings.FindRef(Pickup).Get() : nullptr;
	return Body && !Body->IsActorBeingDestroyed() && Body->GetExternalPickup() == Pickup ? Body : nullptr;
}

bool ULomTKPickupLibrary::HasSharedPickupBinding(AActor* Pickup)
{
	return FindBinding(Pickup) != nullptr;
}

bool ULomTKPickupLibrary::IsLoosePickup(AActor* Pickup)
{
	if (!IsValid(Pickup) || Pickup->IsHidden() || Pickup->GetAttachParentActor()) return false;
	if (const auto* Body = FindBinding(Pickup)) return !Body->HasCarryingGrip();
	const auto* CanGrab = FindFProperty<FBoolProperty>(Pickup->GetClass(), TEXT("CanGrab"));
	return CanGrab && CanGrab->GetPropertyValue_InContainer(Pickup);
}

void ULomTKPickupLibrary::UnloadForPickup(AActor* Pickup)
{
	if (!IsValid(Pickup) || !Pickup->GetWorld()) return;
	auto* World = Pickup->GetWorld()->GetSubsystem<ULomJellyTKWorld>();
	auto* Cart = World ? World->Carriers.FindRef(Pickup).Get() : nullptr;
	if (!Cart) return;
	Cart->Unload(Pickup);
	if (Cart->HasAuthority())
	{
		Cart->FlushNetDormancy();
		Cart->Cargo.RemoveAll([Pickup](const FLomTKCartItem& Entry) { return Entry.Item == Pickup; });
		Cart->bReseatCargo = true;
		Cart->ForceNetUpdate();
	}
}

bool ULomTKPickupLibrary::IsSharedCart(AActor* Cart)
{
	auto* Body = FindBinding(Cart);
	return Body && Body->bCanRoll;
}

bool ULomTKPickupLibrary::UpdateSharedCart(AActor* Cart, const TArray<AActor*>& Items, FVector InsideOffset, FVector InsideExtent)
{
	auto* Body = FindBinding(Cart);
	if (!Body || !Body->bCanRoll) return false;
	Body->UpdateCargo(Items, InsideOffset, InsideExtent);
	return true;
}

void ALomTKJellyPickupBody::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ALomTKJellyPickupBody, Cargo);
}

AActor* ALomTKJellyPickupBody::GetCarriedItem(int32 Index) const
{
	AActor* Item = Cargo.IsValidIndex(Index) ? Cargo[Index].Item.Get() : nullptr;
	return IsValid(Item) && LocalCargo.Contains(Item) ? Item : nullptr;
}

bool ALomTKJellyPickupBody::HasCarryingGrip() const
{
	// A confirmed local grip can switch the physics profile before the
	// replicated anchors reach this client. A partial heavy grip cannot lift.
	return bRestorePawn || GetGripCount() >= GetMinGrabbers();
}

void ALomTKJellyPickupBody::UpdateCargo(const TArray<AActor*>& Items, const FVector& Center, const FVector& Extent)
{
	auto* Cart = GetExternalPickup();
	auto* World = GetWorld()->GetSubsystem<ULomJellyTKWorld>();
	if (!World || !IsValid(Cart) || !SavedMesh.IsValid()) return;
	if (Cargo.IsEmpty() && LocalCargo.IsEmpty() && (!HasAuthority() || Items.IsEmpty())) return;
	const FTransform Frame = Cart->GetActorTransform();
	const auto IsCargo = [this](const AActor* Item)
	{
		return Cargo.ContainsByPredicate([Item](const FLomTKCartItem& Entry) { return Entry.Item == Item; });
	};
	// Release before restoring movement. On clients the replicated list can arrive
	// independently of the grip, the item actor and its asynchronously loaded mesh.
	for (auto It = LocalCargo.CreateIterator(); It; ++It)
	{
		auto* Item = It.Key().Get();
		if (!Item)
		{
			World->Carriers.Remove(It.Key());
			It.RemoveCurrent();
		}
	}
	if (HasAuthority())
	{
		const bool bTipped = Frame.GetUnitAxis(EAxis::Z).Z < .25;
		for (int32 Index = Cargo.Num() - 1; Index >= 0; --Index)
		{
			auto* Item = Cargo[Index].Item.Get();
			const auto* Body = World->Bindings.FindRef(Item).Get();
			if (!IsValid(Item) || bTipped || Item->GetOwner() || Item->IsHidden()
				|| Item->GetAttachParentActor() || (Body && Body->HasCarryingGrip())
				|| (!Cargo[Index].bSharedPickup && !ULomTKPickupLibrary::IsLoosePickup(Item)))
			{
				if (IsValid(Item)) Unload(Item);
				FlushNetDormancy();
				Cargo.RemoveAt(Index);
				bReseatCargo = true;
				ForceNetUpdate();
			}
		}
		if (Frame.GetUnitAxis(EAxis::Z).Z > .6)
		{
			for (auto* Item : Items)
			{
				if (!IsValid(Item) || Item == Cart || Item->GetOwner() || Item->IsHidden()
					|| Item->GetAttachParentActor() || World->Carriers.FindRef(Item).IsValid() || IsCargo(Item)
					|| LomTKPickupAdapter::ActorKind(Item) != LomTKPickupAdapter::EPickupKind::Loot) continue;
				auto* CargoMesh = LomTKPickupAdapter::ReadyWorldMesh(Item);
				if (!CargoMesh) continue;
				const auto* Body = World->Bindings.FindRef(Item).Get();
				if (Body && Body->HasCarryingGrip()) continue;
				// A new Shared Physics pickup needs its own binding before simulation
				// can be suspended, otherwise discovery would wait for it forever.
				if (!Body)
				{
					LomTKPickupAdapter::FPickupData Data;
					if (LomTKPickupAdapter::ReadWorldPickup(Item, LomTKPickupAdapter::ItemDefaults(
						LomTKPickupAdapter::ItemClass(Item)), Data)) continue;
					const auto* CanGrab = FindFProperty<FBoolProperty>(Item->GetClass(), TEXT("CanGrab"));
					if (!CanGrab || !CanGrab->GetPropertyValue_InContainer(Item)) continue;
				}

				// The trace also sees pickups grazing the outside of a wall. Require
				// their centre over the opening and a downward crossing of the rim.
				const FTransform Relative = CargoMesh->GetComponentTransform().GetRelativeTransform(Frame);
				const FBox Box = CargoMesh->GetStaticMesh()->GetBoundingBox().TransformBy(Relative);
				const FVector Offset = (Box.GetCenter() - Center).GetAbs();
				if (Offset.X > Extent.X || Offset.Y > Extent.Y || Box.Min.Z > Center.Z + Extent.Z
					|| Box.GetCenter().Z < Center.Z - Extent.Z || Box.Min.Z < Center.Z - Extent.Z - 5.) continue;
				const FVector Speed = CargoMesh->GetPhysicsLinearVelocity() - SavedMesh->GetPhysicsLinearVelocityAtPoint(CargoMesh->Bounds.Origin);
				if (FVector::DotProduct(Speed, Frame.GetUnitAxis(EAxis::Z)) > 20.) continue;
				FlushNetDormancy();
				auto& Entry = Cargo.AddDefaulted_GetRef();
				Entry.Item = Item;
				Entry.bSharedPickup = Body != nullptr;
				Entry.Rotation = Relative.Rotator();
				Entry.Position = Relative.GetLocation();
				bReseatCargo = true;
				ForceNetUpdate();
			}
		}
		// Rebuild the stack only on membership changes. Removing a lower item
		// must not leave a floating pickup or change the order of its neighbours.
		if (bReseatCargo)
		{
			bReseatCargo = false;
			TArray<FBox, TInlineAllocator<8>> Bases;
			for (int32 I = 0; I < Cargo.Num(); ++I)
			{
				auto& Seat = Cargo[I];
				auto* Load = IsValid(Seat.Item) ? Cast<UStaticMeshComponent>(Seat.Item->GetRootComponent()) : nullptr;
				if (!Load || !Load->GetStaticMesh()) continue;
				const FTransform Pose(Seat.Rotation, Seat.Position, Load->GetComponentScale() / Frame.GetScale3D());
				const FBox Box = Load->GetStaticMesh()->GetBoundingBox().TransformBy(Pose);
				double Floor = Center.Z - Extent.Z;
				for (const FBox& Base : Bases)
					if (Base.IntersectXY(Box)) Floor = FMath::Max(Floor, Base.Max.Z);
				if (Floor >= Center.Z + Extent.Z)
				{
					Unload(Seat.Item);
					Cargo.RemoveAt(I--);
					continue;
				}
				const FVector Drop(0., 0., Floor - Box.Min.Z + .25);
				Seat.Position += Drop;
				Bases.Add(Box.ShiftBy(Drop));
			}
		}
	}

	TArray<AActor*, TInlineAllocator<4>> Departures;
	for (const auto& Pair : LocalCargo)
		if (!IsCargo(Pair.Key.Get())) Departures.Add(Pair.Key.Get());
	for (auto* Item : Departures) Unload(Item);

	for (auto& Entry : Cargo)
	{
		auto* Item = Entry.Item.Get();
		if (!IsValid(Item) || LocalCargo.Contains(Item) || Item->GetOwner() || Item->IsHidden()) continue;
		auto* CargoMesh = Cast<UStaticMeshComponent>(Item->GetRootComponent());
		if (!CargoMesh || !CargoMesh->IsRegistered() || !CargoMesh->GetStaticMesh() || CargoMesh->GetAttachParent()) continue;
		auto* Body = World->Bindings.FindRef(Item).Get();
		if ((Entry.bSharedPickup && !Body) || (Body && Body->HasCarryingGrip())) continue;
		if (auto* Other = World->Carriers.FindRef(Item).Get(); Other && Other != this) continue;
		World->Carriers.Add(Item, this);
		auto& Local = LocalCargo.Add(Item);
		Local.Mesh = CargoMesh;
		Local.Collision = CargoMesh->GetCollisionEnabled();
		Local.Pawn = CargoMesh->GetCollisionResponseToChannel(ECC_Pawn);
		Local.bReplicateMovement = Item->IsReplicatingMovement();
		if (HasAuthority())
		{
			Item->FlushNetDormancy();
			Item->SetReplicateMovement(false);
			Item->ForceNetUpdate();
		}
		CargoMesh->SetSimulatePhysics(false);
		CargoMesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		CargoMesh->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	}
	if (!LocalCargo.IsEmpty() && !FollowHandle.IsValid())
		FollowHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::FollowCargo);
	if (LocalCargo.IsEmpty() && FollowHandle.IsValid())
	{
		FWorldDelegates::OnWorldPostActorTick.Remove(FollowHandle);
		FollowHandle.Reset();
	}
}

void ALomTKJellyPickupBody::FollowCargo(UWorld* World, ELevelTick, float)
{
	if (World != GetWorld() || !SavedMesh.IsValid()) return;
	const FTransform Frame = GetVisualTransform();
	for (const auto& Entry : Cargo)
	{
		auto* Local = LocalCargo.Find(Entry.Item.Get());
		if (!Local || !Local->Mesh.IsValid()) continue;
		auto* CargoMesh = Local->Mesh.Get();
		if (CargoMesh->GetAttachParent()) continue;
		CargoMesh->SetWorldLocationAndRotation(Frame.TransformPosition(Entry.Position),
			Frame.TransformRotation(Entry.Rotation.Quaternion()), false, nullptr, ETeleportType::TeleportPhysics);
	}
}

void ALomTKJellyPickupBody::Unload(AActor* Item)
{
	FLocalCargo Local;
	if (!Item || !LocalCargo.RemoveAndCopyValue(Item, Local)) return;
	if (!IsValid(Item) || Item->IsActorBeingDestroyed() || GetWorld()->bIsTearingDown) return;
	if (auto* World = GetWorld()->GetSubsystem<ULomJellyTKWorld>()) World->Carriers.Remove(Item);
	if (HasAuthority()) Item->FlushNetDormancy();
	if (auto* CargoMesh = Local.Mesh.Get(); CargoMesh && CargoMesh == Item->GetRootComponent())
	{
		CargoMesh->SetCollisionResponseToChannel(ECC_Pawn, Local.Pawn);
		CargoMesh->SetCollisionEnabled(Local.Collision);
		if (!CargoMesh->GetAttachParent() && !Item->IsHidden())
		{
			// A tip can move the bed discontinuously between two post-physics poses.
			if (const auto* Seat = Cargo.FindByPredicate([Item](const FLomTKCartItem& E) { return E.Item == Item; }))
			{
				const FTransform Frame = GetVisualTransform();
				CargoMesh->SetWorldLocationAndRotation(Frame.TransformPosition(Seat->Position),
					Frame.TransformRotation(Seat->Rotation.Quaternion()), false, nullptr, ETeleportType::TeleportPhysics);
			}
			CargoMesh->SetSimulatePhysics(true);
			if (SavedMesh.IsValid() && SavedMesh->IsSimulatingPhysics())
				CargoMesh->SetPhysicsLinearVelocity(SavedMesh->GetPhysicsLinearVelocityAtPoint(CargoMesh->Bounds.Origin));
		}
	}
	if (HasAuthority())
	{
		Item->SetReplicateMovement(Local.bReplicateMovement);
		Item->ForceNetUpdate();
	}
}

void ALomTKJellyPickupBody::ClearCargo()
{
	FWorldDelegates::OnWorldPostActorTick.Remove(FollowHandle);
	FollowHandle.Reset();
	TArray<TWeakObjectPtr<AActor>> Previous;
	LocalCargo.GetKeys(Previous);
	for (const auto& Item : Previous) Unload(Item.Get());
	LocalCargo.Reset();
	if (HasAuthority()) Cargo.Reset();
	// Only the legacy cart records mass sources. Do not let HandleLeaving
	// restore an uninitialised MassBeforeCartKg after this binding ends.
	if (bCanRoll && SavedMesh.IsValid() && GetWorld() && !GetWorld()->bIsTearingDown)
	{
		if (auto* Cart = SavedMesh->GetOwner(); IsValid(Cart))
		{
			if (auto* Items = FindFProperty<FArrayProperty>(Cart->GetClass(), TEXT("ContainedItems")))
				Items->ClearValue_InContainer(Cart);
		}
	}
}

UStaticMeshComponent* ALomTKJellyPickupBody::PrepareExternalMesh(AActor* Actor)
{
	const auto Kind = LomTKPickupAdapter::ActorKind(Actor);
	bCanRoll = Kind == LomTKPickupAdapter::EPickupKind::Cart;
	if (!IsWorldPickup()) return LomTKPickupAdapter::PreparePickup(Actor, false);
	auto* Physical = LomTKPickupAdapter::ReadyWorldMesh(Actor);
	if (!Physical || Kind == LomTKPickupAdapter::EPickupKind::Unsupported) return nullptr;

	// Snapshot before suppressing legacy writes. A client may receive the replicated
	// CanGrab flag before the binding, so only authority restores that flag.
	const bool bNewBinding = SavedPickup.Get() != Actor;
	if (bNewBinding)
	{
		SavedMesh = Physical;
		SavedPickup = Actor;
		BoundDefinition = LomTKPickupAdapter::ItemClass(Actor);
		PreviousMode = Actor->GetPhysicsReplicationMode();
		bWasReplicatingMovement = Actor->IsReplicatingMovement();
		bWasReplicatingMesh = Physical->GetIsReplicated();
		if (HasAuthority()) Actor->FlushNetDormancy();
	}
	auto* Result = LomTKPickupAdapter::PreparePickup(Actor, true);
	if (Result && bNewBinding)
	{
		// Discovery may follow a legacy scan of items already resting in the cart.
		if (bCanRoll)
		{
			if (auto* Release = Actor->FindFunction(TEXT("ReleaseCartContents"))) Actor->ProcessEvent(Release, nullptr);
		}
		if (!HasAuthority())
		{
			GetWorld()->GetSubsystem<ULomJellyTKWorld>()->Bindings.Add(Actor, this);
			if (!bCanRoll && LomTKPickupAdapter::HasExtraMeshes(*Actor)) SetVisualSmoothingEnabled(false);
		}
	}
	return Result;
}

bool ALomTKJellyPickupBody::TryGrip(APawn* Pawn, uint32 GripId, const FVector& WorldAnchor, const FVector& Target)
{
	FVector Anchor = WorldAnchor;
	if (HasAuthority() && !bCanRoll && IsAvailableForGrip() && !WorldAnchor.ContainsNaN())
	{
		// Collision of small gadgets sticks out of the visible mesh. Once the mesh confirms the
		// contact, hold the item by the nearest visible point instead of refusing the grip.
		FVector Min, Max, Closest;
		GetMesh()->GetLocalBounds(Min, Max);
		const FBox Bounds(Min, Max);
		const FTransform& Pose = GetMesh()->GetComponentTransform();
		const FVector Local = Pose.InverseTransformPosition(WorldAnchor);
		constexpr float ContactToleranceCm = 2.f;
		if (!Bounds.IsInsideOrOn(Local))
		{
			const float Distance = GetMesh()->GetClosestPointOnCollision(WorldAnchor, Closest);
			if (FMath::IsFinite(Distance) && Distance >= 0.f && Distance <= ContactToleranceCm)
				Anchor = Pose.TransformPosition(Bounds.GetClosestPointTo(Local));
		}
	}
	return Super::TryGrip(Pawn, GripId, Anchor, Target);
}

bool ALomTKJellyPickupBody::IsAvailableForGrip() const
{
	if (!IsWorldPickup()) return Super::IsAvailableForGrip();
	const auto* Actor = GetExternalPickup();
	if (!Super::IsAvailableForGrip())
	{
		if (!IsValid(Actor) || Actor->GetOwner() || Actor->IsHidden() || Actor->IsActorBeingDestroyed()
			|| Actor->GetAttachParentActor() || Actor->GetRootComponent() != GetMesh()
			|| !GetWorld()->GetSubsystem<ULomJellyTKWorld>()->Carriers.FindRef(Actor).IsValid()) return false;
	}
	return SavedMesh.Get() == GetMesh() && GetMesh()->IsQueryCollisionEnabled()
		&& GetMesh()->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block
		&& (!HasAuthority() || (BoundDefinition.IsValid() && BoundDefinition.Get() == LomTKPickupAdapter::ItemClass(Actor)));
}

void ALomTKJellyPickupBody::OnHeldPhysicsChanged(bool bHeld)
{
	auto* Physical = SavedMesh.Get();
	if (!Physical) return;
	if (bHeld && !bRestorePawn)
	{
		ULomTKPickupLibrary::UnloadForPickup(Physical->GetOwner());
		// Keep the original standing/pushing collision while the item is unheld.
		PreviousPawnResponse = Physical->GetCollisionResponseToChannel(ECC_Pawn);
		bRestorePawn = true;
		Physical->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	}
	else if (!bHeld && bRestorePawn)
	{
		bRestorePawn = false;
		Physical->SetCollisionResponseToChannel(ECC_Pawn, PreviousPawnResponse);
	}
}

void ALomTKJellyPickupBody::SetGripGlow(bool bGlow)
{
	// Jelly's SetMatMC also rewrites Pawn collision and the physics profile. Use just its material.
	auto* Physical = SavedMesh.Get();
	if (!Physical || GetNetMode() == NM_DedicatedServer) return;
	bGlowing = bGlow;
	if (bGlow)
	{
		if (!GripOverlay.IsValid())
		{
			auto* Material = ULomTKBeamComponent::GetGlowMaterial();
			if (!Material) return;
			PreviousOverlay = Physical->GetOverlayMaterial();
			GripOverlay = Material;
			Physical->SetOverlayMaterial(Material);
		}
		// The client creates its smoothed mesh after the physics transition, possibly long after
		// the first grip on a heavy item.
		if (!HasAuthority())
			GetWorldTimerManager().SetTimerForNextTick(this, &ThisClass::UpdateVisualOverlay);
	}
	else if (GripOverlay.IsValid())
	{
		if (Physical->GetOverlayMaterial() == GripOverlay.Get())
			Physical->SetOverlayMaterial(PreviousOverlay.Get());
		if (!HasAuthority()) UpdateVisualOverlay();
		GripOverlay.Reset();
		PreviousOverlay = nullptr;
	}
}

void ALomTKJellyPickupBody::UpdateVisualOverlay()
{
	if (!GripOverlay.IsValid()) return;
	TInlineComponentArray<UStaticMeshComponent*> Meshes(this);
	for (auto* Component : Meshes)
	{
		// The beams are spline meshes on this actor and keep their own look.
		if (!IsValid(Component) || Component == GetRootComponent() || Component->IsA<USplineMeshComponent>()) continue;
		if (bGlowing) Component->SetOverlayMaterial(GripOverlay.Get());
		else if (Component->GetOverlayMaterial() == GripOverlay.Get()) Component->SetOverlayMaterial(nullptr);
	}
}

void ALomTKJellyPickupBody::ReleaseExternalMesh()
{
	// A newly resolved ExternalPickup may already point at the next replica.
	auto* Actor = SavedPickup.Get();
	ClearCargo();
	if (Actor && GetWorld() && !GetWorld()->bIsTearingDown)
	{
		if (auto* World = GetWorld()->GetSubsystem<ULomJellyTKWorld>())
		{
			if (!HasAuthority() && World->Bindings.FindRef(Actor) == this) World->Bindings.Remove(Actor);
			if (auto* Cart = World->Carriers.FindRef(Actor).Get()) Cart->Unload(Actor);
		}
	}
	if (!IsValid(Actor) || Actor->IsActorBeingDestroyed() || !GetWorld() || GetWorld()->bIsTearingDown)
	{
		SavedPickup.Reset();
		SavedMesh.Reset();
		bRestorePawn = false;
		return;
	}
	OnHeldPhysicsChanged(false);
	SetGripGlow(false);
	if (HasAuthority())
	{
		Actor->FlushNetDormancy();
		if (LomTKPickupAdapter::ReadyWorldMesh(Actor) == SavedMesh.Get() && SavedMesh.IsValid())
		{
			if (const auto* CanGrab = FindFProperty<FBoolProperty>(Actor->GetClass(), TEXT("CanGrab")))
				CanGrab->SetPropertyValue_InContainer(Actor, true);
		}
		Actor->SetReplicateMovement(bWasReplicatingMovement);
	}
	if (auto* Physical = SavedMesh.Get()) Physical->SetIsReplicated(bWasReplicatingMesh);
	Actor->SetPhysicsReplicationMode(PreviousMode);
	if (HasAuthority()) Actor->ForceNetUpdate();
	SavedPickup.Reset();
	SavedMesh.Reset();
	bRestorePawn = false;
}

bool ALomTKJellyPickupBody::CanAssistPastHit(const AActor* Actor) const
{
	// A direct hit on a different Jelly item belongs to the existing ability.
	static const FName Base(TEXT("B_Grabbable_C"));
	for (const UClass* Class = IsValid(Actor) ? Actor->GetClass() : nullptr; Class; Class = Class->GetSuperClass())
	{
		if (Class->GetFName() == Base) return false;
	}
	return true;
}

namespace LomTKPickupAdapter
{
	static ALomTKJellyPickupBody* BindWorldItem(AActor* Pickup, const FPickupData& Data)
	{
		const FTransform Transform = Pickup->GetActorTransform();
		auto* Body = Pickup->GetWorld()->SpawnActorDeferred<ALomTKJellyPickupBody>(
			ALomTKJellyPickupBody::StaticClass(), Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!IsValid(Body)) return nullptr;
		if (!Body->BindExternalPickup(Pickup, Data.Rest, Data.Held, true))
		{
			Body->Destroy();
			return nullptr;
		}
		Body->FinishSpawning(Transform);
		if (!IsValid(Body)) return nullptr;
		if (!Body->IsAvailableForGrip())
		{
			Body->Destroy();
			return nullptr;
		}
		Pickup->ForceNetUpdate();
		return Body;
	}
}

void ULomJellyTKWorld::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (InWorld.GetNetMode() == NM_Client || !ULomJellyTKPilot::IsWorldEnabled(&InWorld)) return;
	// Possession, ASC setup and the grant can arrive in any order, also after respawn.
	InWorld.GetTimerManager().SetTimer(RefreshTimer, this, &ThisClass::Refresh, 0.25f, true);
}

void ULomJellyTKWorld::Deinitialize()
{
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(RefreshTimer);
	StopTracking();
	Super::Deinitialize();
}

void ULomJellyTKWorld::StopTracking()
{
	if (SpawnHandle.IsValid() && GetWorld()) GetWorld()->RemoveOnActorSpawnedHandler(SpawnHandle);
	SpawnHandle.Reset();
	FWorldDelegates::LevelAddedToWorld.Remove(LevelHandle);
	LevelHandle.Reset();
	if (GetWorld() && !GetWorld()->bIsTearingDown && GetWorld()->GetNetMode() != NM_Client)
	{
		for (const auto& Weak : Inputs)
			if (auto* Pilot = Weak.Get()) Pilot->DestroyComponent();
		for (const auto& Pair : Bindings)
			if (auto* Body = Pair.Value.Get()) Body->Destroy();
	}
	Inputs.Reset();
	Pending.Reset();
	Bindings.Reset();
}

void ULomJellyTKWorld::QueueActor(AActor* Actor)
{
	if (LomTKPickupAdapter::ActorKind(Actor) != LomTKPickupAdapter::EPickupKind::Unsupported
		&& !Bindings.Contains(Actor)) Pending.Add(Actor);
}

void ULomJellyTKWorld::LevelAdded(ULevel* Level, UWorld* World)
{
	if (Level && World == GetWorld())
		for (AActor* Actor : Level->Actors) QueueActor(Actor);
}

void ULomJellyTKWorld::Refresh()
{
	auto* World = GetWorld();
	if (!World || World->bIsTearingDown || !World->HasBegunPlay() || World->IsInSeamlessTravel()) return;
	TSet<TWeakObjectPtr<ULomJellyTKPilot>> CurrentInputs;
	for (auto It = World->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = It->Get();
		APawn* Pawn = IsValid(PC) ? PC->GetPawn() : nullptr;
		const auto Grant = LomTKPickupAdapter::WorldGrant(Pawn);
		if (!Grant.IsValid()) continue;
		auto* Pilot = Pawn->FindComponentByClass<ULomJellyTKPilot>();
		// A grant can be replaced between scans. Drop its old grip before
		// installing the new handle, without disturbing the manual test pilot.
		if (Pilot && Inputs.Contains(Pilot) && !Pilot->OwnsGrant(Grant))
		{
			Pilot->DestroyComponent();
			Pilot = nullptr;
		}
		if (!Pilot)
		{
			Pawn->FlushNetDormancy();
			Pilot = NewObject<ULomJellyTKPilot>(Pawn, NAME_None, RF_Transient);
			Pawn->AddInstanceComponent(Pilot);
			Pilot->RegisterComponent();
			if (!Pilot->Install(nullptr))
			{
				Pilot->DestroyComponent();
				continue;
			}
		}
		if (Pilot->IsWorldInput() && Pilot->HasPilotAbility()) CurrentInputs.Add(Pilot);
	}
	for (const auto& Weak : Inputs)
		if (!CurrentInputs.Contains(Weak) && Weak.IsValid()) Weak->DestroyComponent();
	Inputs = MoveTemp(CurrentInputs);
	if (Inputs.IsEmpty())
	{
		// Return the items to the original ability after the last grant. Keep polling for late grants.
		if (SpawnHandle.IsValid()) StopTracking();
		return;
	}
	if (!SpawnHandle.IsValid())
	{
		SpawnHandle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &ThisClass::QueueActor));
		LevelHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::LevelAdded);
		for (TActorIterator<AActor> It(World); It; ++It) QueueActor(*It);
		UE_LOG(LogLomTKPickup, Display, TEXT("TK09 world inputs=%d candidates=%d"), Inputs.Num(), Pending.Num());
	}

	for (auto It = Bindings.CreateIterator(); It; ++It)
		if (!It.Key().IsValid() || !It.Value().IsValid()) It.RemoveCurrent();

	// Deferred spawning sets InventoryItemDef after OnActorSpawned. Never edit a
	// placeholder, a frozen item, a held legacy target or an actor with an owner.
	int32 Added = 0;
	for (auto It = Pending.CreateIterator(); It; ++It)
	{
		AActor* Pickup = It->Get();
		if (!Pickup || Pickup->IsActorBeingDestroyed())
		{
			It.RemoveCurrent();
			continue;
		}
		if (!Pickup->HasActorBegunPlay()) continue;
		UClass* Definition = LomTKPickupAdapter::ItemClass(Pickup);
		if (!Definition) continue;
		LomTKPickupAdapter::FPickupData Data;
		const auto* CanGrab = FindFProperty<FBoolProperty>(Pickup->GetClass(), TEXT("CanGrab"));
		if (!CanGrab || !LomTKPickupAdapter::ReadWorldPickup(Pickup, LomTKPickupAdapter::ItemDefaults(Definition), Data))
		{
			It.RemoveCurrent();
			continue;
		}
		if (!CanGrab->GetPropertyValue_InContainer(Pickup) || !LomTKPickupAdapter::ReadyWorldMesh(Pickup)) continue;
		if (auto* Body = LomTKPickupAdapter::BindWorldItem(Pickup, Data))
		{
			Bindings.Add(Pickup, Body);
			++Added;
		}
		It.RemoveCurrent();
	}
	if (Added) UE_LOG(LogLomTKPickup, Display, TEXT("TK09 world bound=%d total=%d waiting=%d"),
		Added, Bindings.Num(), Pending.Num());
}
