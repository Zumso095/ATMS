#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomAIIdentity.h"
#include "AI/LomAIStimulusLibrary.h"
#include "AI/LomAICharacter.h"
#include "AI/LomIdleActivity.h"
#include "AI/LomAIController.h"
#include "AI/LomPigAIController.h"
#include "GameplayEffect.h"
#include "Components/StateTreeAIComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameplayMessageSubsystem.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/ScopeExit.h"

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
		TestEqual(*Name, ULomAIIdentity::IsGuardThreat(NPC), Name == TEXT("Hunter") || Name == TEXT("Dog"));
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
