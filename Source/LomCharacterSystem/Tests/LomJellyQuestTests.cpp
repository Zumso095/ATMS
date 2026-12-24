#include "Tests/LomInventoryTestListener.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/ActorComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/AsyncAction_IsGameModeReady.h"
#include "GameFramework/AsyncAction_ListenForGameplayMessage.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/GameplayMessageSubsystem.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StructOnScope.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace LomJellyQuestTests
{
	static constexpr TCHAR MissionPath[] = TEXT("/Game/Jelly/Quests/B_J_MissionComponent.B_J_MissionComponent_C");

	// User-defined struct fields have a generated numeric and GUID suffix.
	template<typename T>
	static T* Field(const UStruct* Type, const TCHAR* Name)
	{
		if (!Type) return nullptr;
		const FString Prefix = FString(Name) + TEXT("_");
		for (TFieldIterator<FProperty> It(Type); It; ++It)
		{
			if (It->GetName() == Name || It->GetName().StartsWith(Prefix)) return CastField<T>(*It);
		}
		return nullptr;
	}

	static UScriptStruct* ElementType(FArrayProperty* Array)
	{
		const auto* Element = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
		if (!Element) return nullptr;
		return Element->Struct;
	}

	static void SetNumber(FNumericProperty* Field, void* Data, int32 Value)
	{
		void* Address = Field->ContainerPtrToValuePtr<void>(Data);
		if (Field->IsFloatingPoint()) Field->SetFloatingPointPropertyValue(Address, Value);
		else Field->SetIntPropertyValue(Address, int64(Value));
	}

	static double Number(FNumericProperty* Field, void* Data)
	{
		const void* Address = Field->ContainerPtrToValuePtr<void>(Data);
		return Field->IsFloatingPoint() ? Field->GetFloatingPointPropertyValue(Address)
			: static_cast<double>(Field->GetSignedIntPropertyValue(Address));
	}

	struct FQuestData
	{
		UActorComponent* Mission;
		FArrayProperty* States;
		FObjectPropertyBase* Definition;
		FBoolProperty* IsMain;
		FBoolProperty* Completed;
		FArrayProperty* Requirements;
		FStructProperty* Key;
		FNumericProperty* Required;
		FNumericProperty* Current;

		explicit FQuestData(UActorComponent* Component) : Mission(Component)
		{
			States = Field<FArrayProperty>(Mission->GetClass(), TEXT("QuestStates"));
			const UScriptStruct* State = ElementType(States);
			Definition = Field<FObjectPropertyBase>(State, TEXT("Definition"));
			IsMain = Field<FBoolProperty>(State, TEXT("bIsMain"));
			Completed = Field<FBoolProperty>(State, TEXT("bCompleted"));
			Requirements = Field<FArrayProperty>(State, TEXT("Requirements"));
			const UScriptStruct* Req = ElementType(Requirements);
			Key = Field<FStructProperty>(Req, TEXT("Key"));
			Required = Field<FNumericProperty>(Req, TEXT("Required"));
			Current = Field<FNumericProperty>(Req, TEXT("Current"));
		}

		bool Valid() const
		{
			return States && Definition && IsMain && Completed && Requirements && Key
				&& Key->Struct == FGameplayTag::StaticStruct() && Required && Current;
		}

		FScriptArrayHelper Rows() const
		{
			return FScriptArrayHelper(States, States->ContainerPtrToValuePtr<void>(Mission));
		}

		FScriptArrayHelper Reqs(void* Row) const
		{
			return FScriptArrayHelper(Requirements, Requirements->ContainerPtrToValuePtr<void>(Row));
		}

		bool Seed(FGameplayTag First, FGameplayTag Second) const
		{
			auto RowsView = Rows();
			RowsView.Resize(2);
			for (int32 I = 0; I < 2; ++I)
			{
				auto* Asset = LoadObject<UObject>(nullptr, I == 0
					? TEXT("/Game/Jelly/Quests/Data/DA_J_Main_DNA.DA_J_Main_DNA")
					: TEXT("/Game/Jelly/Quests/Data/DA_J_Side_DNA.DA_J_Side_DNA"));
				if (!IsValid(Asset) || !Asset->IsA(Definition->PropertyClass)) return false;
				void* Row = RowsView.GetRawPtr(I);
				Definition->SetObjectPropertyValue_InContainer(Row, Asset);
				IsMain->SetPropertyValue_InContainer(Row, I == 0);
				Completed->SetPropertyValue_InContainer(Row, false);
				auto Entries = Reqs(Row);
				Entries.Resize(1);
				void* Req = Entries.GetRawPtr(0);
				*Key->ContainerPtrToValuePtr<FGameplayTag>(Req) = I == 0 ? First : Second;
				SetNumber(Required, Req, I == 0 ? 1 : 3);
				SetNumber(Current, Req, 0);
			}
			return true;
		}

		bool Deliver(FGameplayTag DNA) const
		{
			UFunction* Handler = Mission->FindFunction(TEXT("HandleMessage"));
			auto* Channel = Field<FStructProperty>(Handler, TEXT("Channel"));
			auto* Msg = Field<FStructProperty>(Handler, TEXT("Msg"));
			if (!Channel || Channel->Struct != FGameplayTag::StaticStruct() || !Msg) return false;
			auto* Tags = Field<FStructProperty>(Msg->Struct, TEXT("Tags"));
			auto* Amount = Field<FNumericProperty>(Msg->Struct, TEXT("Amount"));
			if (!Tags || Tags->Struct != FGameplayTagContainer::StaticStruct() || !Amount) return false;
			FStructOnScope Args(Handler);
			*Channel->ContainerPtrToValuePtr<FGameplayTag>(Args.GetStructMemory()) =
				FGameplayTag::RequestGameplayTag(TEXT("Jelly.Message.Quest.DNADelivered"));
			void* Payload = Msg->ContainerPtrToValuePtr<void>(Args.GetStructMemory());
			Tags->ContainerPtrToValuePtr<FGameplayTagContainer>(Payload)->AddTag(DNA);
			SetNumber(Amount, Payload, 1);
			Mission->ProcessEvent(Handler, Args.GetStructMemory());
			return true;
		}

		bool Progress(int32 Index, int32 Expected, bool bDone) const
		{
			auto Items = Rows();
			if (Items.Num() != 2) return false;
			void* Row = Items.GetRawPtr(Index);
			auto Entries = Reqs(Row);
			return Entries.Num() == 1 && Number(Current, Entries.GetRawPtr(0)) == Expected
				&& Completed->GetPropertyValue_InContainer(Row) == bDone;
		}

		// Compare replicated values, excluding per-world pointers to level actors.
		bool Snapshot(FString& Out) const
		{
			if (!Valid()) return false;
			auto Items = Rows();
			int32 MainCount = 0;
			for (int32 I = 0; I < Items.Num(); ++I)
			{
				void* Row = Items.GetRawPtr(I);
				const UObject* Asset = Definition->GetObjectPropertyValue_InContainer(Row);
				if (!IsValid(Asset)) return false;
				const bool bMain = IsMain->GetPropertyValue_InContainer(Row);
				if (bMain) ++MainCount;
				Out += FString::Printf(TEXT("%s:%d:%d"), *Asset->GetPathName(), bMain, Completed->GetPropertyValue_InContainer(Row));
				auto Entries = Reqs(Row);
				for (int32 J = 0; J < Entries.Num(); ++J)
				{
					void* Entry = Entries.GetRawPtr(J);
					Out += FString::Printf(TEXT("/%s=%.9g,%.9g"), *Key->ContainerPtrToValuePtr<FGameplayTag>(Entry)->ToString(),
						Number(Current, Entry), Number(Required, Entry));
				}
				Out += TEXT(";");
			}
			return MainCount == 1;
		}
	};

	static bool Inspect(UWorld* World, FString& Snapshot, AActor** OutStarter = nullptr)
	{
		auto* State = World->GetGameState();
		UClass* ComponentClass = FSoftClassPath(MissionPath).ResolveClass();
		UClass* StarterClass = FSoftClassPath(TEXT("/Game/Jelly/Quests/B_J_MissionStarter.B_J_MissionStarter_C")).ResolveClass();
		if (!IsValid(State) || !ComponentClass || !StarterClass) return false;
		UActorComponent* Mission = nullptr;
		TInlineComponentArray<UActorComponent*> Components(State);
		for (auto* Part : Components)
		{
			if (!IsValid(Part) || !Part->IsA(ComponentClass)) continue;
			if (Mission) return false;
			Mission = Part;
		}
		AActor* Starter = nullptr;
		for (TActorIterator<AActor> It(World, StarterClass); It; ++It)
		{
			if (Starter) return false;
			Starter = *It;
		}
		auto* FieldHUD = Field<FObjectPropertyBase>(StarterClass, TEXT("MissionHUD"));
		if (!Mission || !Starter || !FieldHUD || !FQuestData(Mission).Snapshot(Snapshot)) return false;
		if (OutStarter) *OutStarter = Starter;
		auto* HUD = Cast<UUserWidget>(FieldHUD->GetObjectPropertyValue_InContainer(Starter));
		if (World->GetNetMode() == NM_DedicatedServer) return !IsValid(HUD);
		if (!IsValid(HUD) || !HUD->IsInViewport()) return false;
		TArray<UUserWidget*> Widgets;
		UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, HUD->GetClass(), true);
		return Widgets.Num() == 1 && Widgets[0] == HUD;
	}

	static void CheckPIE()
	{
		if (!GEngine) return;
		int32 Servers = 0, Clients = 0;
		bool bDedicated = false, bValid = true;
		FString Expected;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!IsValid(World) || World->WorldType != EWorldType::PIE || World->bIsTearingDown) continue;
			if (World->GetNetMode() == NM_Client) ++Clients;
			else if (World->GetNetMode() == NM_ListenServer || World->GetNetMode() == NM_DedicatedServer)
			{
				++Servers;
				bDedicated = World->GetNetMode() == NM_DedicatedServer;
			}
			else bValid = false;
			FString Actual;
			const bool bReady = Inspect(World, Actual);
			if (Expected.IsEmpty()) Expected = Actual;
			if (!bReady || Expected != Actual) bValid = false;
			UE_LOG(LogTemp, Display, TEXT("QUEST-02 world=%s net=%d ready=%d progress=%s"),
				*World->GetName(), int32(World->GetNetMode()), bReady, *Actual);
		}
		const bool bPass = bValid && Servers == 1 && Clients == (bDedicated ? 2 : 1);
		UE_LOG(LogTemp, Display, TEXT("QUEST-02 %s servers=%d clients=%d"), bPass ? TEXT("PASS") : TEXT("FAIL"), Servers, Clients);
	}

	static FAutoConsoleCommand CheckCommand(TEXT("Lom.JellyQuest.CheckPIE"),
		TEXT("After mission startup, check state and one local mission HUD per player in two-player PIE."),
		FConsoleCommandDelegate::CreateStatic(&CheckPIE));

	struct FRejoin
	{
		TWeakObjectPtr<UWorld> Host, Original;
		TWeakObjectPtr<UNetDriver> Listener;
		FName ClientContext;
		FString Endpoint, Progress;
		double Deadline = FPlatformTime::Seconds() + 45.;
		bool bTravelRequested = false;

		static bool Ranch(UWorld* World)
		{
			return IsValid(World) && World->WorldType == EWorldType::PIE && !World->bIsTearingDown
				&& World->HasBegunPlay() && !World->IsInSeamlessTravel() && World->NextURL.IsEmpty()
				&& World->GetPackage()->GetName() == FString(TEXT("/Game/AllienTookMyStaff/content_1/levels/rancho_level/main/"))
					+ World->StreamingLevelsPrefix + TEXT("rancho_with_props_final");
		}

		static bool Ready(UWorld* World)
		{
			if (!Ranch(World) || !World->GetGameState() || World->GetGameState()->PlayerArray.Num() != 2) return false;
			return UAsyncAction_IsGameModeReady::IsLocalPlayerReady(World->GetFirstPlayerController(), 2);
		}

		bool SameServer(UWorld* Client)
		{
			if (!Ranch(Client) || Client->GetNetMode() != NM_Client || Client == Host.Get()
				|| !Listener.IsValid() || !Host.IsValid() || Host->GetNetDriver() != Listener.Get()
				|| Host->GetNetMode() != NM_ListenServer || Listener->ClientConnections.Num() != 1) return false;
			auto* Driver = Client->GetNetDriver();
			if (!Driver || Driver == Listener.Get() || !Driver->ServerConnection) return false;
			const FString Remote = Driver->ServerConnection->LowLevelGetRemoteAddress(true);
			const FString Bound = Listener->LowLevelGetNetworkNumber();
			FString Address, Number;
			if (!Remote.Split(TEXT(":"), &Address, &Number) || Address != TEXT("127.0.0.1")
				|| Number.IsEmpty() || Number.Len() > 5 || !Number.IsNumeric()) return false;
			const int32 Port = FCString::Atoi(*Number);
			if (Port <= 0 || Port > 65535 || Number != FString::FromInt(Port)
				|| (Bound != Remote && Bound != FString(TEXT("0.0.0.0:")) + Number)) return false;
			if (Endpoint.IsEmpty()) Endpoint = Remote;
			return Endpoint == Remote;
		}

		bool Begin()
		{
			if (!GEngine) return false;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType != EWorldType::PIE) continue;
				UWorld* World = Context.World();
				if (Context.PendingNetGame || !Context.TravelURL.IsEmpty() || !Ready(World)) return false;
				if (World->GetNetMode() == NM_ListenServer && !Host.IsValid())
				{
					Host = World;
					Listener = World->GetNetDriver();
				}
				else if (World->GetNetMode() == NM_Client && !Original.IsValid())
				{
					Original = World;
					ClientContext = Context.ContextHandle;
				}
				else return false;
			}
			if (!SameServer(Original.Get())) return false;
			FString Before, ClientBefore;
			AActor* Starter = nullptr;
			if (!Inspect(Host.Get(), Before, &Starter) || !Inspect(Original.Get(), ClientBefore) || Before != ClientBefore)
				return false;
			UFunction* Add = Starter->FindFunction(TEXT("DebugAddDNA"));
			if (!Add || Add->NumParms) return false;
			Starter->ProcessEvent(Add, nullptr);
			if (!Inspect(Host.Get(), Progress) || Progress == Before) return false;
			UE_LOG(LogTemp, Display, TEXT("QUEST-02 rejoin endpoint=%s before=%s after=%s"), *Endpoint, *Before, *Progress);
			return true;
		}

		bool Fail(const TCHAR* Reason) const
		{
			UE_LOG(LogTemp, Warning, TEXT("QUEST-02 rejoin FAIL travel=%d reason=%s"), bTravelRequested, Reason);
			return false;
		}

		bool Tick()
		{
			if (!GEngine || FPlatformTime::Seconds() >= Deadline) return Fail(TEXT("timeout"));
			FString Current;
			if (!Ranch(Host.Get()) || !Listener.IsValid() || Host->GetNetDriver() != Listener.Get()
				|| !Inspect(Host.Get(), Current) || Current != Progress) return Fail(TEXT("host world, HUD or progress changed"));
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType != EWorldType::PIE || Context.ContextHandle != ClientContext) continue;
				UWorld* Client = Context.World();
				if (Context.PendingNetGame || !Context.TravelURL.IsEmpty() || !Ready(Client) || !Ready(Host.Get())) return true;
				if (bTravelRequested && Client == Original.Get()) return true;
				if (!SameServer(Client)) return Fail(TEXT("connection no longer matches PIE listener"));
				FString Replica;
				if (!Inspect(Client, Replica) || Replica != Progress) return true;
				if (!bTravelRequested)
				{
					auto* PC = Client->GetFirstPlayerController();
					if (Client != Original.Get() || !IsValid(PC) || PC->GetWorld() != Client ||
						!PC->IsLocalController() || PC->HasAuthority()) return Fail(TEXT("unexpected client controller"));
					bTravelRequested = true;
					UE_LOG(LogTemp, Display, TEXT("QUEST-02 rejoin ClientTravel endpoint=%s"), *Endpoint);
					PC->ClientTravel(Endpoint, TRAVEL_Absolute, false);
					return true;
				}
				UE_LOG(LogTemp, Display, TEXT("QUEST-02 rejoin PASS newWorld=1 sameHost=1 hudPerPlayer=1 progress=%s"), *Replica);
				return false;
			}
			return Fail(TEXT("client PIE context ended"));
		}
	};

	static void RejoinPIE()
	{
		static TWeakPtr<FRejoin> Active;
		if (Active.IsValid()) return;
		auto Trial = MakeShared<FRejoin>();
		if (!Trial->Begin())
		{
			Trial->Fail(TEXT("requires ready listen ranch PIE, one matching loopback client and changed DNA progress"));
			return;
		}
		Active = Trial;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Trial](float) { return Trial->Tick(); }), 0.1f);
	}

	static FAutoConsoleCommand RejoinCommand(TEXT("Lom.JellyQuest.RejoinPIE"),
		TEXT("Listen ranch PIE only. Add DNA once and reconnect the sole loopback client to the same listener."),
		FConsoleCommandDelegate::CreateStatic(&RejoinPIE));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomJellyQuestCompletionTest, "Lom.Jelly.Quest.CompletionOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomJellyQuestCompletionTest::RunTest(const FString& Parameters)
{
	// A new GameInstance owns a private message router. Never publish synthetic quest events to PIE.
	if (!GEngine) return false;
	UGameInstance* Instance = NewObject<UGameInstance>(GEngine);
	Instance->InitializeStandalone();
	UWorld* World = Instance->GetWorld();
	ON_SCOPE_EXIT
	{
		Instance->Shutdown();
		if (World)
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};
	if (!TestNotNull(TEXT("Isolated world"), World)
		|| !TestTrue(TEXT("Isolated router"), UGameplayMessageSubsystem::HasInstance(World))) return false;
	auto* Owner = World->SpawnActor<AGameStateBase>();
	auto* MissionClass = LoadClass<UActorComponent>(nullptr, LomJellyQuestTests::MissionPath);
	if (!TestNotNull(TEXT("Authority"), Owner) || !TestNotNull(TEXT("Mission Blueprint"), MissionClass)) return false;
	auto* Mission = NewObject<UActorComponent>(Owner, MissionClass);
	Mission->RegisterComponent();
	LomJellyQuestTests::FQuestData Data(Mission);
	const FGameplayTag First = FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Bird"));
	const FGameplayTag Second = FGameplayTag::RequestGameplayTag(TEXT("Jelly.DNA.Plant"));
	if (!TestTrue(TEXT("Quest schema"), Data.Valid()) || !TestTrue(TEXT("DNA definitions"), Data.Seed(First, Second))) return false;

	const FGameplayTag Completed = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Message.Quest.Completed"));
	auto* Listener = NewObject<ULomJellyTestListener>(Instance);
	auto* Proxy = UAsyncAction_ListenForGameplayMessage::ListenForGameplayMessages(World, Completed, nullptr);
	if (!TestNotNull(TEXT("Completion listener"), Proxy)) return false;
	int32 Calls = 0;
	Listener->OnQuest = [&](FGameplayTag Channel)
	{
		if (++Calls != 1) return;
		TestTrue(TEXT("Completion observes the committed first quest"), Channel == Completed && Data.Progress(0, 1, true));
		TestTrue(TEXT("Nested delivery"), Data.Deliver(Second));
	};
	Proxy->OnMessageReceived.AddDynamic(Listener, &ULomJellyTestListener::QuestCompleted);
	Proxy->Activate();
	ON_SCOPE_EXIT
	{
		Listener->OnQuest = nullptr;
		Proxy->Cancel();
	};
	TestTrue(TEXT("Main quest delivery"), Data.Deliver(First));
	TestEqual(TEXT("One synchronous completion"), Calls, 1);
	TestTrue(TEXT("Nested side quest progress survives outer handler"), Data.Progress(1, 1, false));
	TestTrue(TEXT("Repeat delivery"), Data.Deliver(First));
	TestEqual(TEXT("Completed quest does not notify twice"), Calls, 1);
	TestTrue(TEXT("Unrelated progress is retained"), Data.Progress(1, 1, false));
	return true;
}

#endif
