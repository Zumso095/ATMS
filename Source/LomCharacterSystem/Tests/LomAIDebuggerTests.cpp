#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER
#include "AI/Debug/LomGameplayDebuggerCategory_AI.h"
#include "SmartObjectSubsystem.h"
#include "HAL/IConsoleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomAIDebuggerTest, "Lom.AI.Debugger.Display",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomAIDebuggerTest::RunTest(const FString& Parameters)
{
	using FCategory = FLomGameplayDebuggerCategory_AI;
	TestNotNull(TEXT("Debug command"), IConsoleManager::Get().FindConsoleObject(TEXT("Jelly.AI.Debug")));
	TestEqual(TEXT("Free"), FCategory::SlotColor(ESmartObjectSlotState::Free), FColor::Green);
	TestEqual(TEXT("Reserved"), FCategory::SlotColor(ESmartObjectSlotState::Claimed), FColor::Yellow);
	TestEqual(TEXT("In use"), FCategory::SlotColor(ESmartObjectSlotState::Occupied), FColor::Red);
	TestTrue(TEXT("Inactive"), FCategory::TimerLabel(-1.f, false).IsEmpty());
	TestTrue(TEXT("Approach timeout"), FCategory::TimerLabel(3.f, true).Contains(TEXT("timeout")));
	TestEqual(TEXT("Activity time"), FCategory::TimerLabel(2.4f, false), FString(TEXT("  2.4s")));
	return true;
}
#endif
