// Copyright Epic Games, Inc. All Rights Reserved.

#include "LomCharacterSystem.h"
#include "Modules/ModuleManager.h"

#if WITH_GAMEPLAY_DEBUGGER
#include "AI/Debug/LomGameplayDebuggerCategory_AI.h"
#include "GameplayDebugger.h"
#endif

class FLomCharacterSystemModule final : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override
	{
		FDefaultGameModuleImpl::StartupModule();
#if WITH_GAMEPLAY_DEBUGGER
		IGameplayDebugger& Debugger = IGameplayDebugger::Get();
		Debugger.RegisterCategory(TEXT("Jelly AI"), IGameplayDebugger::FOnGetCategory::CreateStatic(
			&FLomGameplayDebuggerCategory_AI::MakeInstance), EGameplayDebuggerCategoryState::Disabled);
		Debugger.NotifyCategoriesChanged();
#endif
	}

	virtual void ShutdownModule() override
	{
#if WITH_GAMEPLAY_DEBUGGER
		if (IGameplayDebugger::IsAvailable())
		{
			IGameplayDebugger::Get().UnregisterCategory(TEXT("Jelly AI"));
			IGameplayDebugger::Get().NotifyCategoriesChanged();
		}
#endif
		FDefaultGameModuleImpl::ShutdownModule();
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FLomCharacterSystemModule, LomCharacterSystem, "LomCharacterSystem");
