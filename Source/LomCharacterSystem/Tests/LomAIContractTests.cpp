#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomAIIdentity.h"
#include "AI/LomAIStimulusLibrary.h"
#include "AI/LomAICharacter.h"
#include "AI/LomIdleActivity.h"
#include "AI/LomAIController.h"
#include "AI/LomPigAIController.h"
#include "Abilities/GameplayAbility.h"
#include "GameplayEffect.h"
#include "Components/StateTreeAIComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameplayMessageSubsystem.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAnimalConcernTest, "Lom.AI.Contracts.AnimalConcern",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAnimalConcernTest::RunTest(const FString& Parameters)
{
	FLomAnimalConcern Meter;
	Meter.WalkSeconds = 10.f;
	const float Walk = Meter.Contribution(0.f, true, false, false, false, 1.f);
	const float Near = Meter.Contribution(1.f, true, false, false, false, 1.f);
	TestTrue(TEXT("Proximity accelerates concern"), Near > Walk);
	TestTrue(TEXT("Sprint is faster"), Meter.Contribution(0.f, true, true, false, false, 1.f) > Walk);
	TestEqual(TEXT("Held sprint input while standing"), Meter.Contribution(1.f, false, true, false, false, 1.f), 0.f);
	TestTrue(TEXT("Carrying an object is an action"), Meter.Contribution(0.f, false, false, true, false, 1.f) > 0.f);
	TestFalse(TEXT("Two players below threshold"), Meter.Advance(Near + Walk, true, 1.f));
	TestEqual(TEXT("Linear addition"), Meter.Level, .3f);
	Meter.Advance(0.f, true, 4.f);
	TestEqual(TEXT("Still player holds concern"), Meter.Level, .3f);
	TestFalse(TEXT("Reveal contributes once"), Meter.Advance(Meter.Contribution(0.f, false, false, false, true, .2f), true, .2f));
	TestTrue(TEXT("Throw crosses threshold"), Meter.Advance(Meter.ThrowBoost, true, 0.f));
	TestFalse(TEXT("No repeated trigger at saturation"), Meter.Advance(Near, true, .2f));
	Meter.Advance(0.f, false, Meter.CooldownSeconds * .5f);
	TestEqual(TEXT("Cooling after exit"), Meter.Level, .5f);
	Meter.Advance(0.f, false, Meter.CooldownSeconds);
	TestEqual(TEXT("Cooling clamps at zero"), Meter.Level, 0.f);
	Meter.Reset();
	TestEqual(TEXT("Possession reset preserves tuning"), Meter.WalkSeconds, 10.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAIContractTest, "Lom.AI.Contracts.IdentityAndSnap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAIContractTest::RunTest(const FString& Parameters)
{
	auto* Instance = NewObject<UGameInstance>(GEngine);
	Instance->InitializeStandalone();
	auto* World = Instance->GetWorld();
	ON_SCOPE_EXIT
	{
		Instance->Shutdown();
		if (World)
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};
	if (!World || !UGameplayMessageSubsystem::HasInstance(World)) return false;
	auto* Source = World->SpawnActor<AActor>();
	auto* Target = World->SpawnActor<APawn>();
	ON_SCOPE_EXIT
	{
		if (IsValid(Target)) Target->Destroy();
		if (IsValid(Source)) Source->Destroy();
	};
	if (!Source || !Target) return false;
	Target->Tags.Add(TEXT("Cat"));
	TestTrue(TEXT("Legacy predator"), ULomAIIdentity::IsFarmPredator(Target));
	TestTrue(TEXT("Cat alarms farm animals"), ULomAIIdentity::IsGuardThreat(Target));
	Target->Tags = {TEXT("Jelly.AI.Species.Worker"), TEXT("Hostile")};
	Source->Tags = {TEXT("Jelly.AI.Species.Chicken")};
	TestTrue(TEXT("Worker's noise is excluded for livestock"), ULomAIIdentity::IgnoresHumanNPC(Source, Target));
	Source->Tags.Reset();
	TestFalse(TEXT("Other listeners retain their policy"), ULomAIIdentity::IgnoresHumanNPC(Source, Target));
	TestTrue(TEXT("Human worker"), ULomAIIdentity::IsHumanNPC(Target));
	TestFalse(TEXT("Even hostile workers cannot start Guard"), ULomAIIdentity::IsGuardThreat(Target));
	Target->Tags = {TEXT("Jelly.AI.Faction.Player")};
	TestTrue(TEXT("Player starts Guard"), ULomAIIdentity::IsGuardThreat(Target));
	Target->Tags = {TEXT("Jelly.AI.Species.Pig"), TEXT("Jelly.AI.Faction.Neutral")};
	TestFalse(TEXT("Neutral animal"), ULomAIIdentity::IsGuardThreat(Target));
	auto* EffectClass = LoadClass<UGameplayEffect>(nullptr,
		TEXT("/Game/Jelly/AI/Enemies/BUDDY/GE_J_KnockAI.GE_J_KnockAI_C"));
	if (!TestNotNull(TEXT("Original Snap effect"), EffectClass)) return false;
	World->InitializeActorsForPlay(FURL());
	auto* Animal = World->SpawnActorDeferred<ALomAICharacter>(ALomAICharacter::StaticClass(), FTransform::Identity,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Animal) return false;
	ON_SCOPE_EXIT
	{
		if (IsValid(Animal)) Animal->Destroy();
	};
	Animal->AutoPossessAI = EAutoPossessAI::Disabled;
	Animal->FinishSpawning(FTransform::Identity);
	auto* ASC = Animal->GetAbilitySystemComponent();
	if (!TestNotNull(TEXT("AI ability system"), ASC)) return false;
	const auto Invisible = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Ability.Invisible"));
	ASC->AddLooseGameplayTag(Invisible);
	TestTrue(TEXT("Base invisibility protects against livestock"), ULomAIStimulusLibrary::IsInvisibleTo(Source, Animal));
	Source->Tags = {TEXT("Jelly.AI.Species.Dog")};
	TestFalse(TEXT("Basic cloak does not fool dogs"), ULomAIStimulusLibrary::IsInvisibleTo(Source, Animal));
	auto* Cloak = LoadClass<UGameplayAbility>(nullptr, TEXT("/Game/Jelly/Character/Ability/Invisible/GA_J_Ivisible.GA_J_Ivisible_C"));
	if (!TestNotNull(TEXT("Cloak ability"), Cloak)) return false;
	FGameplayAbilitySpec Upgrade(Cloak, 2);
	Upgrade.GetDynamicSpecSourceTags().AddTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Input.Invise")));
	const auto Handle = ASC->GiveAbility(Upgrade);
	TestTrue(TEXT("Upgraded cloak protects against dogs"), ULomAIStimulusLibrary::IsInvisibleTo(Source, Animal));
	ASC->RemoveLooseGameplayTag(Invisible);
	TestFalse(TEXT("Grant without active cloak never hides a player"), ULomAIStimulusLibrary::IsInvisibleTo(Source, Animal));
	ASC->ClearAbility(Handle);
	Source->Tags.Reset();
	const auto Sprint = FGameplayTag::RequestGameplayTag(TEXT("GameplayCue.Sprint"));
	auto SprintBonus = [&] { return ULomAIStimulusLibrary::VisibleAggroRate(Source, Animal, 100., 0., 0., 30., 0.); };
	TestEqual(TEXT("Max speed alone gives no sprint aggro"), SprintBonus(), 0.);
	ASC->AddLooseGameplayTag(Sprint);
	TestEqual(TEXT("Stationary sprint gives no bonus"), SprintBonus(), 0.);
	Animal->GetCharacterMovement()->Velocity = FVector(400., 0., 0.);
	TestEqual(TEXT("Moving sprint increases aggro"), SprintBonus(), 30.);
	ASC->RemoveLooseGameplayTag(Sprint);
	TestEqual(TEXT("Motion without sprint gives no bonus"), SprintBonus(), 0.);
	Animal->GetCharacterMovement()->Velocity = FVector::ZeroVector;
	const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.Knock"));
	auto Apply = [&] { return ASC->ApplyGameplayEffectToSelf(EffectClass->GetDefaultObject<UGameplayEffect>(), 1.f, ASC->MakeEffectContext()); };
	const auto First = Apply();
	const auto Second = Apply();
	TestTrue(TEXT("Snap grants Knock"), ASC->HasMatchingGameplayTag(Tag));
	ASC->RemoveActiveGameplayEffect(First);
	TestTrue(TEXT("Second effect still blocks"), ASC->HasMatchingGameplayTag(Tag));
	ASC->RemoveActiveGameplayEffect(Second);
	TestFalse(TEXT("Last removal unblocks"), ASC->HasMatchingGameplayTag(Tag));
	TestTrue(TEXT("DNA subchannel"), ULomAIStimulusLibrary::IsGadgetAction(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Message.Action.DNASucked.Bird"))));
	TestFalse(TEXT("Jump is not a gadget"), ULomAIStimulusLibrary::IsGadgetAction(FGameplayTag::RequestGameplayTag(TEXT("Jelly.Message.Action.Jump"))));
	TestEqual(TEXT("Generic aggro without GAS"), ULomAIStimulusLibrary::VisibleAggroRate(Source, Target, 100., 10., 0., 0., 0.), 10.);
	TestEqual(TEXT("Self excluded"), ULomAIStimulusLibrary::VisibleAggroRate(Source, Source, 100., 10., 1., 1., 1.), 0.);
	TestFalse(TEXT("Missing target cannot remain visible"), ULomAIStimulusLibrary::CanTrackTarget(Source, nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAIIdentityAssetsTest, "Lom.AI.Contracts.NPCDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAIIdentityAssetsTest::RunTest(const FString& Parameters)
{
	for (const FString Name : {FString(TEXT("Chicken")), FString(TEXT("Cow")), FString(TEXT("Pig")), FString(TEXT("Dog")), FString(TEXT("Hunter"))})
	{
		const FString Path = FString::Printf(TEXT("/Game/Jelly/AI/Enemies/%s/BP_J_%s.BP_J_%s_C"), *Name, *Name, *Name);
		auto* Class = LoadClass<APawn>(nullptr, *Path);
		if (!TestNotNull(*Path, Class)) continue;
		auto* NPC = Class->GetDefaultObject<APawn>();
		if (Name != TEXT("Hunter"))
		{
			TestTrue(*Name, NPC->IsA<ALomAICharacter>());
			TestTrue(*Name, NPC->AIControllerClass && NPC->AIControllerClass->IsChildOf(ALomAIController::StaticClass()));
		}
		TestEqual(*Name, ULomAIIdentity::Species(NPC).ToString(), FString(TEXT("Jelly.AI.Species.")) + Name);
		TestEqual(*Name, ULomAIIdentity::IsHumanNPC(NPC), Name == TEXT("Hunter"));
		TestEqual(*Name, ULomAIIdentity::IsGuardThreat(NPC), Name == TEXT("Dog"));
		TestEqual(*Name, ULomAIIdentity::IsFarmPredator(NPC), Name == TEXT("Dog"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAnimalKnockTest, "Lom.AI.Contracts.BlockAI",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAnimalKnockTest::RunTest(const FString& Parameters)
{
	auto* Instance = NewObject<UGameInstance>(GEngine);
	Instance->InitializeStandalone();
	auto* World = Instance->GetWorld();
	ON_SCOPE_EXIT
	{
		Instance->Shutdown();
		if (World)
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};
	if (!World) return false;
	World->InitializeActorsForPlay(FURL());
	auto* EffectClass = LoadClass<UGameplayEffect>(nullptr,
		TEXT("/Game/Jelly/AI/Enemies/BUDDY/GE_J_KnockAI.GE_J_KnockAI_C"));
	if (!TestNotNull(TEXT("GE_J_KnockAI"), EffectClass)) return false;
	const auto* Knock = EffectClass->GetDefaultObject<UGameplayEffect>();
	const auto Stunned = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State.Stunned"));

	for (const TCHAR* Species : {TEXT("Dog"), TEXT("Cow"), TEXT("Pig"), TEXT("Chicken")})
	{
		const FString Name(Species);
		const FString Path = FString::Printf(TEXT("/Game/Jelly/AI/Enemies/%s/BP_J_%s.BP_J_%s_C"), Species, Species, Species);
		auto* Class = LoadClass<ALomAICharacter>(nullptr, *Path);
		if (!TestNotNull(*Path, Class)) continue;
		auto* Pawn = World->SpawnActorDeferred<ALomAICharacter>(Class, FTransform::Identity,
			nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!TestNotNull(*Name, Pawn)) continue;
		// Covers failed setup and early continues as well as a completed run.
		// The world and its subsystems must still exist when the ASC ends play.
		AController* Controller = nullptr;
		ON_SCOPE_EXIT
		{
			if (IsValid(Controller)) Controller->Destroy();
			if (IsValid(Pawn))
			{
				Pawn->RouteEndPlay(EEndPlayReason::Destroyed);
				if (auto* Abilities = Pawn->GetAbilitySystemComponent())
					TestFalse(Name + TEXT(" ASC ended before world teardown"), Abilities->HasBegunPlay());
				Pawn->Destroy();
			}
		};
		Pawn->AutoPossessAI = EAutoPossessAI::Disabled;
		Pawn->FinishSpawning(FTransform::Identity);
		TArray<ULomIdleActivityComponent*> IdleComponents;
		Pawn->GetComponents(IdleComponents);
		TestEqual(Name + TEXT(" has exactly one Idle component before AI starts"), IdleComponents.Num(), 1);
		TestTrue(Name + TEXT(" Idle is a default subobject"), Pawn->Activities && Pawn->Activities->HasAnyFlags(RF_DefaultSubObject));
		if (!Pawn->HasActorBegunPlay()) Pawn->DispatchBeginPlay();
		Pawn->SpawnDefaultController();
		Controller = Pawn->GetController();
		auto* AI = Cast<ALomAIController>(Controller);
		auto* ASC = Pawn->GetAbilitySystemComponent();
		if (!TestNotNull(Name + TEXT(" controller"), AI) ||
			!TestNotNull(Name + TEXT(" ASC"), ASC)) continue;
		if (!AI->HasActorBegunPlay()) AI->DispatchBeginPlay();
		TArray<UStateTreeAIComponent*> Trees;
		AI->GetComponents(Trees);
		if (!TestEqual(Name + TEXT(" exactly one StateTree"), Trees.Num(), 1)) continue;
		auto* Brain = Trees[0];
		// Exercise the saved component template and the real Blueprint timer entry on the possessed pawn.
		auto* ManagerClass = LoadClass<UActorComponent>(nullptr,
			TEXT("/Game/Jelly/AI/Components/BP_AggroManagerComponent.BP_AggroManagerComponent_C"));
		auto* Manager = ManagerClass ? AI->GetComponentByClass(ManagerClass) : nullptr;
		if (TestNotNull(Name + TEXT(" default aggro manager"), Manager))
		{
			auto* Mode = FindFProperty<FBoolProperty>(ManagerClass, TEXT("UseAnimalConcern"));
			auto* Meter = FindFProperty<FStructProperty>(ManagerClass, TEXT("Concern"));
			auto* Update = Manager->FindFunction(TEXT("UpdateAggroTable"));
			const bool bNeutral = Name != TEXT("Dog");
			if (Mode) TestEqual(Name + TEXT(" manager mode"), Mode->GetPropertyValue_InContainer(Manager), bNeutral);
			if (TestTrue(TEXT("Manager contract"), Mode && Meter && Meter->Struct == FLomAnimalConcern::StaticStruct() &&
				Update && Update->ParmsSize == 0))
			{
				Manager->ProcessEvent(Update, nullptr);
				const auto* Data = Meter->ContainerPtrToValuePtr<FLomAnimalConcern>(Manager);
				TestEqual(Name + TEXT(" samples concern only for livestock"), Data->Observer.Get() == Pawn, bNeutral);
			}
		}
		TestTrue(Name + TEXT(" Blueprint-owned tree"), Brain->CreationMethod == EComponentCreationMethod::SimpleConstructionScript);
		if (!TestTrue(Name + TEXT(" running"), Brain && Brain->IsRunning())) continue;
		// Advance only this tree. No map, NavMesh, world simulation or player is needed.
		auto Step = [&] { static_cast<UActorComponent*>(Brain)->TickComponent(0.016f, LEVELTICK_All, &Brain->PrimaryComponentTick); };
		auto Apply = [&] { return ASC->ApplyGameplayEffectToSelf(Knock, 1.f, ASC->MakeEffectContext()); };
		const auto First = Apply();
		Step();
		TestTrue(Name + TEXT(" enters BlockAI"), AI->IsAIBlocked() && Pawn->GetBehaviorState() == Stunned);
		const auto Second = Apply();
		ASC->RemoveActiveGameplayEffect(First);
		Step();
		TestTrue(Name + TEXT(" remains blocked"), AI->IsAIBlocked() && Pawn->GetBehaviorState() == Stunned);
		ASC->RemoveActiveGameplayEffect(Second);
		Step();
		const FString Expected = Name == TEXT("Chicken") ? TEXT("Escape") : Name == TEXT("Dog") ? TEXT("Guard") : TEXT("Agitated");
		TestFalse(Name + TEXT(" released"), AI->IsAIBlocked());
		TestEqual(Name + TEXT(" recovery"), Pawn->GetBehaviorState().ToString(), FString(TEXT("Jelly.AI.State.")) + Expected);
		if (const auto* Pig = Cast<ALomPigAIController>(AI))
		{
			TestTrue(TEXT("Pig Agitated task takes over after BlockAI"), Pig->Phase == ELomPigPhase::Agitated);
		}
		AI->UnPossess();
		const auto Late = Apply();
		TestFalse(Name + TEXT(" detached"), AI->IsAIBlocked());
		ASC->RemoveActiveGameplayEffect(Late);
		TestFalse(Name + TEXT(" stopped on unpossess"), Brain->IsRunning());
		AI->Possess(Pawn);
		Trees.Reset();
		AI->GetComponents(Trees);
		TestTrue(Name + TEXT(" reuses configured brain"), Trees.Num() == 1 && Trees[0] == Brain && Brain->IsRunning());
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAnimalImpactRoutingTest, "Lom.AI.Contracts.AnimalImpacts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAnimalImpactRoutingTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("Other NPCs must opt in"), GetDefault<ALomAICharacter>()->bReactToThrownItems);
	for (const TCHAR* Species : {TEXT("Chicken"), TEXT("Cow"), TEXT("Pig"), TEXT("Dog")})
	{
		const FString Name(Species);
		const FString Path = FString::Printf(TEXT("/Game/Jelly/AI/Enemies/%s/BP_J_%s.BP_J_%s_C"), Species, Species, Species);
		auto* Class = LoadClass<ALomAICharacter>(nullptr, *Path);
		if (!TestNotNull(*Path, Class)) continue;
		const auto* Animal = Class->GetDefaultObject<ALomAICharacter>();
		TestTrue(Name + TEXT(" listens for thrown items"), Animal->bReactToThrownItems);
		const float Threshold = (Name == TEXT("Pig") || Name == TEXT("Cow")) ? 80.f : 100.f;
		TestEqual(Name + TEXT(" preserves impact threshold"), Animal->MinimumImpactSpeed, Threshold);
		TestTrue(Name + TEXT(" movement capsule stays Pawn"), Animal->GetCapsuleComponent()->GetCollisionObjectType() == ECC_Pawn);
		const auto* Mesh = Animal->GetMesh();
		TestTrue(Name + TEXT(" has a query mesh with a physics asset"), Mesh && Mesh->GetPhysicsAsset() &&
			Mesh->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
		if (Name == TEXT("Chicken"))
			TestTrue(TEXT("Chicken implements its Blueprint reaction"), Class->IsFunctionImplementedInScript(TEXT("OnThrownItemImpact")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAnimalImpactTest, "Lom.AI.Contracts.ThrownImpact",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAnimalImpactTest::RunTest(const FString& Parameters)
{
	using Library = ULomAIStimulusLibrary;
	TestFalse(TEXT("Stationary object"), Library::MeetsImpactSpeed(0., 0., 0., 80.));
	TestTrue(TEXT("Velocity alone"), Library::MeetsImpactSpeed(100., 0., 2., 100.));
	TestTrue(TEXT("Object stopped at impact"), Library::MeetsImpactSpeed(0., 210., 2., 100.));
	TestFalse(TEXT("Heavy object below threshold"), Library::MeetsImpactSpeed(20., 210., 3., 100.));
	return true;
}

#endif
