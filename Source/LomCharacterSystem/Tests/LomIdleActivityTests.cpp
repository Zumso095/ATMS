#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomIdleActivity.h"
#include "AI/LomIdleProfile.h"
#include "SmartObjectRuntime.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameplayInteractionContext.h"
#include "GameplayInteractionSmartObjectBehaviorDefinition.h"
#include "Misc/ScopeExit.h"
#include "SmartObjectRequestTypes.h"
#include "SmartObjectSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomIdleActivityTest, "Lom.AI.Idle.CooldownAndCancellation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomIdleActivityTest::RunTest(const FString& Parameters)
{
	ULomIdleActivityComponent* First = NewObject<ULomIdleActivityComponent>();
	ULomIdleActivityComponent* Second = NewObject<ULomIdleActivityComponent>();
	FLomIdleOption Feed;
	TestFalse(TEXT("An empty option is ineligible"), First->CanUse(Feed, 0.));
	Feed.Activity = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Idle.Feed"));
	Feed.Cooldown = 5.f;
	FLomIdleOption Drink;
	Drink.Activity = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Idle.Drink"));
	Drink.Weight = 0.f;
	TestFalse(TEXT("A zero weight disables the activity"), First->CanUse(Drink, 0.));
	Drink.Weight = 1.f;
	const uint32 Old = First->BeginActivity(Feed, 1.);
	First->DelayActivity(Feed.Activity, 2.);
	TestFalse(TEXT("A retry cannot shorten the cooldown"), First->CanUse(Feed, 5.99));
	TestTrue(TEXT("Ready at deadline"), First->CanUse(Feed, 6.));
	TestTrue(TEXT("Cooldown is per pawn"), Second->CanUse(Feed, 1.));
	TestTrue(TEXT("Another activity is available"), First->CanUse(Drink, 1.));
	const uint32 Current = First->BeginActivity(Drink, 2.);
	First->StopActivity(Old);
	TestTrue(TEXT("A late exit cannot stop a newer activity"), First->CurrentActivity == Drink.Activity);
	First->StopActivity(Current);
	First->StopActivity(Current);
	TestFalse(TEXT("Cleanup can run twice"), First->CurrentActivity.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomIdleProfileTest, "Lom.AI.Idle.Profile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomIdleProfileTest::RunTest(const FString& Parameters)
{
	const auto* Profile = LoadObject<ULomIdleProfile>(nullptr,
		TEXT("/Game/Jelly/AI/Enemies/Chicken/Data/DA_ChickenIdle.DA_ChickenIdle"));
	if (!TestNotNull(TEXT("Chicken profile"), Profile) || !TestEqual(TEXT("Local actions"), Profile->Options.Num(), 4))
	{
		return false;
	}
	auto* First = NewObject<ULomIdleActivityComponent>();
	auto* Second = NewObject<ULomIdleActivityComponent>();
	TArray<int32> Choices;
	const auto& Previous = Profile->Options[0];
	First->BeginActivity(Previous, 0.);
	Profile->CollectLocalOptions(*First, 100., Choices);
	TestTrue(TEXT("Avoid immediate repeat after cooldown"), Choices.Num() == 3 && !Choices.Contains(0));
	TestEqual(TEXT("Independent user weights"), Profile->CollectLocalOptions(*Second, 100., Choices), 7.f);
	for (int32 Index = 1; Index < Profile->Options.Num(); ++Index)
	{
		First->DelayActivity(Profile->Options[Index].Activity, 200.);
	}
	Profile->CollectLocalOptions(*First, 100., Choices);
	TestTrue(TEXT("Repeat allowed when only option"), Choices.Num() == 1 && Choices[0] == 0);
	First->DelayActivity(Previous.Activity, 200.);
	TestEqual(TEXT("Never skip cooldown"), Profile->CollectLocalOptions(*First, 100., Choices), 0.f);
	FGameplayTag Category;
	const FGameplayTagContainer Feeder(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.SmartObjects.Feeder")));
	const float Near = Profile->ScoreSlot(Feeder, 10., Category);
	TestTrue(TEXT("Prefer closer slots"), Near > Profile->ScoreSlot(Feeder, Profile->SearchRadius, Category));
	TestEqual(TEXT("Out of range"), Profile->ScoreSlot(Feeder, Profile->SearchRadius + 1., Category), 0.f);
	TestEqual(TEXT("No unknown categories"), Profile->ScoreSlot(FGameplayTagContainer(), 0., Category), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomIdleSlotsTest, "Lom.AI.Idle.SmartObjectSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomIdleSlotsTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	auto* Objects = World->GetSubsystem<USmartObjectSubsystem>();
	if (!TestNotNull(TEXT("Smart Objects subsystem"), Objects))
	{
		return false;
	}
	World->BeginPlay();
	for (const bool bFeed : {true, false})
	{
		const TCHAR* Path = bFeed ? TEXT("/Game/Jelly/AI/SmartObjects/Idle/SMD_Feeder.SMD_Feeder")
			: TEXT("/Game/Jelly/AI/SmartObjects/Idle/SMD_Drinker.SMD_Drinker");
		auto* Definition = LoadObject<USmartObjectDefinition>(nullptr, Path);
		if (!TestNotNull(Path, Definition))
		{
			continue;
		}
		const FSmartObjectHandle Handle = Objects->CreateSmartObject(*Definition, FTransform::Identity, FConstStructView());
		if (!TestTrue(TEXT("Runtime registration"), Handle.IsValid()))
		{
			continue;
		}
		ON_SCOPE_EXIT { Objects->DestroySmartObject(Handle); };
		FSmartObjectRequest Request;
		Request.QueryBox = FBox::BuildAABB(FVector::ZeroVector, FVector(500.));
		Request.Filter.UserTags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Users.Chicken")));
		Request.Filter.BehaviorDefinitionClasses.Add(UGameplayInteractionSmartObjectBehaviorDefinition::StaticClass());
		TArray<FSmartObjectRequestResult> Results;
		Objects->FindSmartObjects(Request, Results, FConstStructView());
		if (!TestEqual(TEXT("Two available slots"), Results.Num(), 2))
		{
			continue;
		}
		for (const auto& Result : Results)
		{
			FGameplayTagContainer Tags;
			const bool bRead = Objects->ReadSlotData(Result.SlotHandle, [&Tags](FConstSmartObjectSlotView View) { View.GetActivityTags(Tags); });
			if (TestTrue(TEXT("Valid slot view"), bRead))
			{
				TestTrue(TEXT("Interaction category"), Tags.HasTagExact(FGameplayTag::RequestGameplayTag(
					bFeed ? TEXT("Jelly.AI.SmartObjects.Feeder") : TEXT("Jelly.AI.SmartObjects.Drinker"))));
			}
		}
		const auto Claim = [&](int32 Index)
		{
			return Objects->MarkSlotAsClaimed(Results[Index].SlotHandle, ESmartObjectClaimPriority::Normal, FConstStructView());
		};
		const auto A = Claim(0);
		const auto B = Claim(1);
		TestTrue(TEXT("Independent reservations"), A.IsValid() && B.IsValid());
		TestFalse(TEXT("No double booking"), Claim(0).IsValid());
		const auto* Behavior = Objects->MarkSlotAsOccupied<UGameplayInteractionSmartObjectBehaviorDefinition>(A);
		const auto* Second = Objects->MarkSlotAsOccupied<UGameplayInteractionSmartObjectBehaviorDefinition>(B);
		if (TestNotNull(TEXT("Slot A interaction"), Behavior) && TestNotNull(TEXT("Slot B interaction"), Second))
		{
			AActor* Owner = World->SpawnActor<AActor>();
			AActor* FirstUser = World->SpawnActor<AActor>();
			AActor* SecondUser = World->SpawnActor<AActor>();
			for (int32 UserIndex = 0; UserIndex < 2; ++UserIndex)
			{
				AActor* User = UserIndex ? SecondUser : FirstUser;
				auto* Root = NewObject<USceneComponent>(User);
				User->SetRootComponent(Root);
				Root->RegisterComponent();
				User->SetActorRotation(FRotator(0., 90., 0.));
				auto* Idle = NewObject<ULomIdleActivityComponent>(User);
				Idle->RegisterComponent();
				Idle->InteractionTarget = Objects->GetSlotTransform(Results[UserIndex].SlotHandle);
			}
			FGameplayInteractionContext FirstContext, SecondContext;
			FirstContext.SetContextActor(FirstUser);
			FirstContext.SetSmartObjectActor(Owner);
			FirstContext.SetClaimedHandle(A);
			SecondContext.SetContextActor(SecondUser);
			SecondContext.SetSmartObjectActor(Owner);
			SecondContext.SetClaimedHandle(B);
			const bool FirstStarted = FirstContext.Activate(*Behavior);
			const bool SecondStarted = SecondContext.Activate(*Second);
			TestTrue(TEXT("Both interaction trees started"), FirstStarted && SecondStarted);
			if (FirstStarted && SecondStarted)
			{
				TestFalse(TEXT("No activity during alignment"), ULomIdleActivityComponent::GetIdleActivity(FirstUser).IsValid());
				for (int32 Step = 0; Step < 3; ++Step)
				{
					FirstContext.Tick(0.1f);
					SecondContext.Tick(0.1f);
				}
				TestTrue(TEXT("Faces the slot"), FMath::Abs(FirstUser->GetActorRotation().Yaw) < 2.);
			}
			const auto Activity = FGameplayTag::RequestGameplayTag(
				bFeed ? TEXT("Jelly.AI.Idle.Feed") : TEXT("Jelly.AI.Idle.Drink"));
			TestTrue(TEXT("Object assigned action"), ULomIdleActivityComponent::GetIdleActivity(FirstUser) == Activity);
			if (FirstStarted)
			{
				FirstContext.Deactivate();
				TestFalse(TEXT("Abort clears user"), ULomIdleActivityComponent::GetIdleActivity(FirstUser).IsValid());
			}
			if (SecondStarted)
			{
				TestTrue(TEXT("Other user is independent"), ULomIdleActivityComponent::GetIdleActivity(SecondUser) == Activity);
				int32 Steps = 0;
				do
				{
					++Steps;
				}
				while (SecondContext.Tick(0.1f) && Steps < 80);
				TestEqual(TEXT("Tree completed"), SecondContext.GetLastRunStatus(), EStateTreeRunStatus::Succeeded);
				TestTrue(FString::Printf(TEXT("Object duration (%d steps)"), Steps),
					Steps >= (bFeed ? 30 : 20) && Steps <= (bFeed ? 62 : 42));
				SecondContext.Deactivate();
				TestFalse(TEXT("Completion clears user"), ULomIdleActivityComponent::GetIdleActivity(SecondUser).IsValid());
			}
		}
		TestTrue(TEXT("Release after use"), Objects->MarkSlotAsFree(A));
		TestTrue(TEXT("Other slot stays reserved"), Objects->IsClaimedSmartObjectValid(B));
		TestTrue(TEXT("Release second slot"), Objects->MarkSlotAsFree(B));
		const auto C = Claim(0);
		TestTrue(TEXT("Slot can be reused"), C.IsValid());
		Objects->MarkSlotAsFree(C);
	}
	return true;
}
#endif
