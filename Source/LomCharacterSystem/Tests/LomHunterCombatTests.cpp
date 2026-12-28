#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomHunterCombatComponent.h"
#include "Misc/AutomationTest.h"
#if WITH_EDITOR
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

namespace LomHunterTests
{
	// Temporary fixture for a PIE map without placed racks. Never write a level.
	static void AddStation(bool bTrap)
	{
		for (const auto& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!World || Context.WorldType != EWorldType::PIE || World->GetNetMode() == NM_Client) continue;
			auto* PC = World->GetFirstPlayerController();
			APawn* Player = PC ? PC->GetPawn() : nullptr;
			if (!Player) continue;
			UClass* Type = LoadClass<AActor>(nullptr, bTrap
				? TEXT("/Game/Jelly/AI/SmartObjects/BP_J_NewTrapSpot.BP_J_NewTrapSpot_C")
				: TEXT("/Game/Jelly/AI/SmartObjects/BP_SO_HunterWeaponRack.BP_SO_HunterWeaponRack_C"));
			if (!Type) return;
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			const FVector Feet = Player->GetNavAgentLocation();
			const FVector Point = Feet + FVector(300, 380, 0);
			if (auto* Station = World->SpawnActor<AActor>(Type, Point, FRotator(0, 90, 0), Params))
				UE_LOG(LogTemp, Display, TEXT("Hunter PIE station %s at %s"), *Station->GetName(), *Point.ToString());
			return;
		}
	}
	static FAutoConsoleCommand RackCommand(TEXT("Lom.Hunter.TestRack"),
		TEXT("Add a transient weapon rack near the first player in the server PIE world."),
		FConsoleCommandDelegate::CreateStatic(&AddStation, false));
	static FAutoConsoleCommand TrapCommand(TEXT("Lom.Hunter.TestTrap"),
		TEXT("Add an unconfigured trap spot near the first player in the server PIE world."),
		FConsoleCommandDelegate::CreateStatic(&AddStation, true));
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomHunterImpactTest, "Lom.Hunter.Impact",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomHunterImpactTest::RunTest(const FString&)
{
	using enum ELomHitZone;
	using Rules = FLomHunterStagger;
	TestEqual(TEXT("0.4 kg"), Rules::Gain(.4f, Body, 0, 0, 1), 2.f);
	TestEqual(TEXT("6 kg"), Rules::Gain(6, Body, 0, 0, 1), 30.f);
	TestEqual(TEXT("Head cap"), Rules::Gain(6, Head, 0, 0, 1), 40.f);
	TestEqual(TEXT("Below waist"), Rules::Gain(6, Lower, 0, 0, 1), 0.f);
	TestEqual(TEXT("Arms and gun"), Rules::Gain(2, Weapon, 0, 0, 1), 10.f);
	TestEqual(TEXT("Resistance and rage caps"), Rules::Gain(2, Body, 8, 7, 1), 3.f);
	TestEqual(TEXT("Light deflection"), Rules::Deflection(.5f), 10.f);
	TestTrue(TEXT("Heavy deflection"), FMath::IsNearlyEqual(Rules::Deflection(4), 28.28427f, .001f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomHunterMeterTest, "Lom.Hunter.Meter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomHunterMeterTest::RunTest(const FString&)
{
	FLomHunterStagger Meter;
	auto Hit = [&](double T) { return Meter.Accept(T, 2, ELomHitZone::Body, 1, false); };
	TestTrue(TEXT("First hit"), Hit(0));
	TestFalse(TEXT("Shared impact cooldown"), Hit(.19));
	TestTrue(TEXT("Boundary"), Hit(.2));
	TestEqual(TEXT("Second hit resisted"), Meter.Value, 19.f);
	Meter.Advance(3.2);
	TestEqual(TEXT("No early decay"), Meter.Value, 19.f);
	Meter.Advance(4.2);
	TestEqual(TEXT("Fixed decay rate"), Meter.Value, 4.f);
	TestTrue(TEXT("Resistance expired"), Hit(4.25));
	TestEqual(TEXT("Fresh hit"), Meter.Value, 13.25f);
	TestFalse(TEXT("Shield protected"), Meter.Accept(6, 4, ELomHitZone::Weapon, 1, true));
	Meter.EndRage(10);
	TestFalse(TEXT("Lockout"), Hit(19.9));
	TestTrue(TEXT("Lockout ends"), Hit(20));
	TestTrue(TEXT("Repeated multiplier"), FMath::IsNearlyEqual(Meter.Value, 10.f / 1.2f));
	Meter.Advance(70);
	TestEqual(TEXT("Reset after 60s"), Meter.Rages, 0);
	TestEqual(TEXT("No negative decay"), Meter.Value, 0.f);
	for (int I=0; I<5; ++I) Meter.Accept(71 + I, 6, ELomHitZone::Head, 1, false);
	TestEqual(TEXT("Meter cap"), Meter.Value, 100.f);
	return true;
}
#endif
