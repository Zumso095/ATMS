#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/LomAIVoiceComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "TimerManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomVoiceTest, "Lom.AI.Voice.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomVoiceTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Voice test world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	auto* Voice = NewObject<ULomAIVoiceComponent>(World->SpawnActor<AActor>());
	Voice->RegisterComponent();
	const FGameplayTag Idle = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Idle"));
	const FGameplayTag Guard = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.Voice.Guard"));
	Voice->Cues.AddDefaulted(2);
	Voice->Cues[0].Tag = Idle;
	auto& Alarm = Voice->Cues[1];
	Alarm.Tag = Guard;
	Alarm.bEmitGameplayNoise = true;
	TestEqual(TEXT("Calm keeps ambient timing"), Voice->Cues[0].Cadence(0.f), 1.f);
	TestEqual(TEXT("Ambient calls accelerate with concern"), Voice->Cues[0].Cadence(.5f), 1.5f);
	TestEqual(TEXT("Ambient acceleration is bounded"), Voice->Cues[0].Cadence(2.f), 2.f);
	TestEqual(TEXT("Gameplay alarms keep the same timing"), Alarm.Cadence(1.f), 1.f);
	TestEqual(TEXT("Guard interval"), Alarm.Delay(false), 2.f);
	TestEqual(TEXT("Invalid cue"), Voice->StartVoice(FGameplayTag()), 0);
	auto& Timers = World->GetTimerManager();
	const int32 Ambient = Voice->StartVoice(Idle);
	Voice->SetConcern(.9f);
	TestFalse(TEXT("No work for silent ambient cue"), Timers.TimerExists(Voice->Timer));
	const int32 Alert = Voice->StartVoice(Guard);
	TestTrue(TEXT("Guard schedules gameplay noise even without audio"), Timers.TimerExists(Voice->Timer));
	Voice->StopVoice(Ambient);
	TestTrue(TEXT("Late exit ignored"), Voice->GetActiveVoice() == Guard);
	Timers.Tick(0.2f);
	TestTrue(TEXT("Repeating alarm stays scheduled"), Timers.TimerExists(Voice->Timer));
	Voice->StopVoice(Alert);
	TestFalse(TEXT("Exit clears timer"), Timers.TimerExists(Voice->Timer));
	TestFalse(TEXT("Exit clears voice"), Voice->GetActiveVoice().IsValid());
	Alarm.IntervalMin = -1.f;
	Alarm.IntervalMax = 0.f;
	TestTrue(TEXT("Invalid interval cannot busy loop"), Alarm.Delay(false) >= 0.1f);
	return true;
}
#endif
