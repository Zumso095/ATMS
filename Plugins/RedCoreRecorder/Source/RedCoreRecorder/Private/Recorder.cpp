#include "Recorder.h"
#include "Engine/Engine.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "UObject/Script.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/NetDriver.h"
#include "Engine/NetConnection.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformMemory.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SWindow.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedCoreRecorder, Log, All);

namespace RedCore
{
static double FrameCost = 0;
void Charge(double Start) { FrameCost += FPlatformTime::Seconds() - Start; }

void FOptions::Load(const FString& Path)
{
    FConfigFile File;
    File.Read(Path);
    const TCHAR* Section = TEXT("RedCoreRecorder");
#define RCR_READ_BOOL(K) File.GetBool(Section, TEXT(#K), K)
    RCR_READ_BOOL(Enabled);
    RCR_READ_BOOL(Input);
    RCR_READ_BOOL(Interface);
    RCR_READ_BOOL(Network);
    RCR_READ_BOOL(Abilities);
    RCR_READ_BOOL(WorldState);
    RCR_READ_BOOL(Stability);
    RCR_READ_BOOL(AutoCapture);
#undef RCR_READ_BOOL
    File.GetFloat(Section, TEXT("SampleSeconds"), SampleSeconds);
    File.GetFloat(Section, TEXT("HitchMs"), HitchMs);
    File.GetFloat(Section, TEXT("CooldownSeconds"), CooldownSeconds);
    File.GetInt(Section, TEXT("DiskMiB"), DiskMiB);
    SampleSeconds = FMath::Clamp(SampleSeconds, .1f, 2.f);
    HitchMs = FMath::Clamp(HitchMs, 100.f, 10000.f);
    CooldownSeconds = FMath::Clamp(CooldownSeconds, 5.f, 120.f);
    DiskMiB = FMath::Clamp(DiskMiB, 1, 128);
}

bool FWatch::Repeat(double T, uint32 N, int32 Threshold, double Span)
{
    if (!Count || T - Since > Span || T < Last) { First = N; Since = T; Count = 0; }
    Last = T;
    return ++Count == Threshold;
}

void FRing::Add(const FEvent& E)
{
    if (Data.Num() < Capacity) { Data.Add(E); return; }
    LastEvicted = Data[Head].Time;
    ++Wrapped;
    Data[Head] = E;
    Head = (Head + 1) % Capacity;
}

void FPacket::CopyWindow(const FRing& Detail, const FRing& History)
{
    Start = FMath::Max(0., Trigger - Past);
    HistoryLost = History.Wrapped;
    const bool Cut = Detail.LastEvicted >= Start;
    if (Cut && !Summary)
    {
        ++Dropped;
        Start = Detail.At(0).Time;
    }
    Keys.Reserve(History.Data.Num());
    for (int32 I=0; I<History.Data.Num(); ++I)
    {
        const FEvent& E = History.At(I);
        if (Summary || E.Time < Start || (Cut && E.Seq < Detail.At(0).Seq)) Keys.Add(E);
    }
    if (Summary) { Start = 0; return; }
    Events.Reserve(Detail.Data.Num());
    Tail.Reserve(TailCapacity);
    for (int32 I=0; I<Detail.Data.Num(); ++I)
    {
        const FEvent& E = Detail.At(I);
        if (E.Time >= Start && E.Time <= Trigger) Events.Add(E);
    }
}
void FPacket::Append(const FEvent& E)
{
    if (E.Time > Trigger + Future) return;
    if (Tail.Num() < TailCapacity) Tail.Add(E);
    else
    {
        ++Dropped;
        if (E.Kind == TEXT("window")) Tail.Last() = E;
    }
}

void FSession::Init(const FOptions& Options, FWriter& Writer, UGameInstance* Game,
                    const FString& Dir, const FString& GameVer, const FString& PluginVer)
{
    Opt = &Options; Sink = &Writer; GI = Game;
    GameVersion = GameVer; RecorderVersion = PluginVer; Directory = Dir;
    Began = FPlatformTime::Seconds();
    Session = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    StartUtc = FDateTime::UtcNow().ToIso8601();
    Detail.Init(DetailCapacity); History.Init(HistoryCapacity);
    Global.Session = this;
}

uint32 FSession::Record(FName Kind, FName Name, FName Result, const FSubject* Subject,
                        bool Key, uint32 Link, double Before, double After, bool Values)
{
    if (!Snapshot && !Key && ++EventsThisFrame > (LowMemory ? 2 : 96)) { ++Lost; return 0; }
    if (GI.IsValid() && !Snapshot && Kind != TEXT("trigger")) Now = FMath::Max(Now, FPlatformTime::Seconds()-Began);
    FEvent E;
    E.Seq = ++Seq; E.Time = Now; E.Server = Server; E.Role = Role; E.Map = Map;
    E.Kind = Kind; E.Name = Name; E.Result = Result; E.Attempt = Link;
    E.Values = Values; E.Before = Before; E.After = After;
    E.Milestone = Key;
    if (Subject) { E.Slot = Subject->Slot; E.Object = Subject->Id; E.Type = Subject->Type; }
    // The full snapshot belongs to this packet only. Keep real transitions in the rolling history.
    if (Pending)
    {
        E.Snapshot = Snapshot;
        Pending->Append(E);
        E.Snapshot = false;
    }
    if (Snapshot && !Key && Result != TEXT("changed") && Result != TEXT("left")) return E.Seq;
    Detail.Add(E);
    if (Key) History.Add(E);
    return E.Seq;
}

void FSession::Request(FName Reason, uint32 First)
{
    if (!IsEligibleForAlarm()) return;
    if (Pending) { ++Pending->Merged; return; }
    if (Alert.IsNone()) { Alert = Reason; Evidence = First; }
}

void FSession::Capture(FName Reason, bool Summary)
{
    if (Pending)
    {
        ++Pending->Merged;
        Record(TEXT("signal"),Reason,TEXT("merged"),nullptr,false,Pending->Marker);
        return;
    }
    if (LowMemory || ((!LastMem || Now-LastMem >= 3.) && FPlatformMemory::GetStats().AvailablePhysical < (32ull << 20)))
    {
        ++Lost;
        return;
    }
    const bool Manual = Reason == TEXT("F8");
    if (!Summary && Now - LastCapture < (Manual ? Future : Opt->CooldownSeconds))
    {
        ++Limited;
        Record(TEXT("limit"), Reason, TEXT("cooldown"));
        return;
    }
    auto P = MakeUnique<FPacket>();
    P->Summary = Summary;
    P->GameVersion = GameVersion; P->RecorderVersion = RecorderVersion;
    P->Session = Session; P->Episode = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    P->StartUtc = StartUtc; P->Directory = Directory; P->Map = Map; P->Mode = Mode;
    P->Reason = Reason; P->Role = Role; P->Trigger = Now; P->Server = Server; P->Ping = Ping;
    P->DiskMiB = Opt->DiskMiB; P->FailedWrites = Sink->Failures;
    P->Input = Opt->Input; P->Abilities = Opt->Abilities; P->Interface = Opt->Interface;
    P->Network = Opt->Network; P->WorldState = Opt->WorldState; P->Stability = Opt->Stability;
    P->Dropped = Lost; P->Merged = Limited;
    P->FirstEvidence = Manual || Summary ? 0 : Evidence;
    P->Marker = Record(TEXT("trigger"), Reason, Summary ? TEXT("summary") : Manual ? TEXT("manual") : TEXT("auto"), nullptr, true, P->FirstEvidence);
    P->CopyWindow(Detail, History);
    Pending = MoveTemp(P);
    if (Summary) { Finish(false); return; }
    LastCapture = Now;
    Limited = 0;
    Snapshot = true;
    Sample(true);
    SampleStage = -2; SampleAt = Now + Opt->SampleSeconds;
    Snapshot = false;
}

void FSession::Finish(bool Interrupted)
{
    if (!Pending) return;
    Pending->End = Pending->Summary ? Now : FMath::Min(Now, Pending->Trigger + Future);
    if (!Pending->Summary)
    {
        FEvent Boundary;
        Boundary.Seq = ++Seq; Boundary.Time = Pending->End; Boundary.Role = Role;
        Boundary.Server = Server; Boundary.Map = Map; Boundary.Kind = TEXT("window");
        Boundary.Name = TEXT("End"); Boundary.Attempt = Pending->Marker;
        Boundary.Result = Interrupted && Pending->End < Pending->Trigger + Future ? TEXT("interrupted") : TEXT("complete");
        Pending->Append(Boundary);
    }
    Pending->Interrupted = Interrupted && Pending->End < Pending->Trigger + Future;
    Pending->Dropped = FMath::Max(Pending->Dropped, Lost);
    if (!Sink->Push(MoveTemp(Pending))) ++Lost;
}

void FSession::Attach(UWorld* W)
{
    if (W == World.Get()) return;
    if (Started) Detach();
    World = W;
    Started = true;
    Now = FPlatformTime::Seconds() - Began;
    RecentIntent = 0; IntentAt = -1;
    MapAt = Now; SampleAt = Now; SampleStage = -2; StableAt = Now + 4.;
    Server = Ping = -1;
    Role = uint8(W->GetNetMode());
    if (Role == NM_ListenServer || Role == NM_DedicatedServer) { WasServer = true; ServerRole = Role; }
    Map = FName(*UWorld::RemovePIEPrefix(W->GetName()));
    Mode = NAME_None;
    Global.Fields.Reset(); Global.Names.Reset(); Global.Type = TEXT("World");
    Record(TEXT("world"), Map, TEXT("enter"), nullptr, true);
}

void FSession::Detach()
{
    if (!Started) return;
    Now = FPlatformTime::Seconds() - Began;
    Record(TEXT("world"), Map, TEXT("leave"), nullptr, true);
    for (auto& S : Subjects) S->Unbind();
    Subjects.Reset(); Controller.Reset(); World.Reset(); Actions.Reset(); Observed.Reset(); ResolveAt = 0;
    Alert = NAME_None; Evidence = 0;
    Started = false;
    ErrorBurst = {};
}

void FSession::End()
{
    Detach();
    Now = FPlatformTime::Seconds() - Began;
    Finish(true);
    if (WasServer) { Role = ServerRole; Capture(TEXT("ServerHistory"), true); }
}

void FSession::NoteError(FName Category, int32 Count)
{
    if (!Opt->Stability || Count <= 0) return;
    const uint32 N = Record(TEXT("ue"), Category, TEXT("observed"), nullptr, false, 0, 0, Count, true);
    if (Category == TEXT("BlueprintRuntimeError") || Category == TEXT("ModeLoadFailed"))
    {
        if (Opt->AutoCapture && Started && Alert.IsNone()) { Alert = Category; Evidence = N; }
    }
    else if (IsEligibleForAlarm() && ErrorBurst.Repeat(ActiveTime, N, 4, 3.)) Request(TEXT("ErrorBurst"), ErrorBurst.First);
}

void FSession::NoteFailure(FName Type)
{
    if (!Opt->Network) return;
    const uint32 N = Record(TEXT("connection"), Type, TEXT("failed"), nullptr, true);
    if (Opt->AutoCapture && Alert.IsNone()) { Alert = Type; Evidence = N; }
}

int64 FSession::Bytes() const
{
    int64 Sum = sizeof(*this) + Detail.Data.GetAllocatedSize() + History.Data.GetAllocatedSize()
        + Subjects.GetAllocatedSize() + Global.Fields.GetAllocatedSize() + Global.Names.GetAllocatedSize()
        + Actions.GetAllocatedSize() + Observed.GetAllocatedSize();
    for (const auto& S : Subjects)
        Sum += sizeof(FSubject) + S->Attempts.GetAllocatedSize() + S->Fields.GetAllocatedSize()
            + S->Names.GetAllocatedSize();
    if (Pending) Sum += sizeof(FPacket) + Pending->Keys.GetAllocatedSize() + Pending->Events.GetAllocatedSize() + Pending->Tail.GetAllocatedSize();
    return Sum;
}

void FSession::Tick(double Wall, double FrameMs)
{
    Now = FMath::Max(Now,Wall - Began);
    EventsThisFrame = 0;
    if (Pending && Now >= Pending->Trigger + Future) Finish(false);
    UWorld* W = World.Get();
    if (!W) return;
    Role = uint8(W->GetNetMode());
    if (Role == NM_ListenServer || Role == NM_DedicatedServer) { WasServer = true; ServerRole = Role; }
    if (AGameStateBase* GS = W->GetGameState())
    {
        if (Opt->Network) Server = GS->GetServerWorldTimeSeconds();
        Mode = GS->GameModeClass ? GS->GameModeClass->GetFName() : NAME_None;
    }
    Paused = W->IsPaused() || !W->HasBegunPlay();
    if (Paused || WasPaused) StableAt = Now + 2.;
    if (!Paused && LastTick) ActiveTime += FMath::Clamp(Now - LastTick, 0., .25);
    WasPaused = Paused; LastTick = Now;
    APlayerController* Local = GI.IsValid() ? GI->GetFirstLocalPlayerController() : nullptr;
    if (Controller.Get() != Local)
    {
        Record(TEXT("control"), Local ? Local->GetClass()->GetFName() : NAME_None, TEXT("controller"), nullptr, true);
        Controller = Local; Actions.Reset(); SampleAt = Now; SampleStage = -2;
    }
    if (Now - LastHeartbeat >= 2.)
    {
        LastHeartbeat = Now;
        Record(TEXT("clock"),TEXT("WorldSeconds"),TEXT("sample"),nullptr,false,0,W->GetTimeSeconds(),W->GetTimeSeconds(),true);
    }
    if (Opt->Input && Local && !LowMemory) InspectInput();
    if (Local && Local->WasInputKeyJustPressed(EKeys::F8)) NeedsF8 = true;
    // Stagger the broad poll across frames. Snapshot reads remain synchronous at the marker.
    if (SampleStage == -2 && Now >= SampleAt)
    {
        SampleAt = Now + Opt->SampleSeconds;
        ScanPlayers();
        SampleStage = -1;
    }
    else if (SampleStage == -1)
    {
        InspectWorld(false);
        SampleStage = Subjects.Num() ? 0 : -2;
    }
    else if (SampleStage >= 0)
    {
        if (Subjects.IsValidIndex(SampleStage)) Subjects[SampleStage]->Sample(false);
        if (++SampleStage >= Subjects.Num()) SampleStage = -2;
    }
    if (Opt->Stability && FrameMs > Opt->HitchMs && IsEligibleForAlarm())
    {
        const uint32 N = Record(TEXT("frame"), TEXT("WallMs"), TEXT("hitch"), nullptr, false, 0, Opt->HitchMs, FrameMs, true);
        Request(TEXT("Hitch"), N);
    }
    if (NeedsF8 || !Alert.IsNone())
    {
        Now = FMath::Max(Now,FPlatformTime::Seconds()-Began);
        Capture(NeedsF8 ? FName(TEXT("F8")) : Alert);
        NeedsF8 = false; Alert = NAME_None; Evidence = 0;
    }
}

class FHotkey final : public IInputProcessor
{
public:
    TFunction<void()> Press;
    void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
    bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Key) override
    {
        if (Key.GetKey() == EKeys::F8 && !Key.IsRepeat() && !Key.IsAltDown() && !Key.IsControlDown()
            && !Key.IsShiftDown() && !Key.IsCommandDown() && Press) Press();
        return false;
    }
};

// Counts only known diagnostic classes. Never retain the message, its parameters or user text.
class FErrors final : public FOutputDevice
{
public:
    TFunction<void(UWorld*, FName)> Dispatch;
    // Receive messages at their origin, before deferred output loses its game-world context.
    bool CanBeUsedOnAnyThread() const override { return true; }
    void Serialize(const TCHAR* V, ELogVerbosity::Type Level, const FName& Cat) override
    {
        if ((Level != ELogVerbosity::Error && Level != ELogVerbosity::Warning) || !IsInGameThread() || !Dispatch || !V) return;
        FName Code;
        if (Cat == TEXT("LogScript") && FCString::Strstr(V,TEXT("Accessed None")))
            Code = TEXT("BlueprintRuntimeError");
        else if (Level != ELogVerbosity::Error) return;
        else if ((Cat == TEXT("PIE") || Cat == TEXT("LogScript")) && FCString::Strstr(V, TEXT("Blueprint Runtime Error")))
            Code = TEXT("BlueprintRuntimeError");
        else if (Cat == TEXT("LogGameMode") && FCString::Strstr(V, TEXT("Mode load failed")))
            Code = TEXT("ModeLoadFailed");
        else if (Cat == TEXT("LogNet") || Cat == TEXT("LogScript") || Cat == TEXT("LogGameMode")
            || Cat == TEXT("LogAbilitySystem") || Cat == TEXT("LogBlueprint") || Cat == TEXT("LogStreaming"))
            Code = Cat;
        if (!Code.IsNone()) Dispatch(GWorld, Code);
    }
};

class FRecorderModule final : public IModuleInterface
{
    FOptions Options;
    FWriter Writer;
    FErrors Errors;
    TSharedPtr<FHotkey> Hotkey;
    TArray<TUniquePtr<FSession>> Sessions;
    FString Directory, GameVersion, Version;
    double Previous = 0;
    int32 Frames = 0, Expensive = 0;
    double Total = 0, Peak = 0, FrameTotal = 0, FramePeak = 0;
    double SavePeak = 0;
    int32 SaveFrames = 0;
    bool WasPlaying = false;
    int64 MaxBytes = 0;
    uint32 Histogram[1002] = {};
    bool Measure = false;
    FDelegateHandle TickHandle, CleanupHandle, FailureHandle, TravelHandle, ExitHandle, ScriptHandle;
    bool Stopped = false;
    bool Hooked = false;

    FSession* Match(UWorld* W)
    {
        for (auto& S : Sessions) if (W && S->World.Get() == W) return S.Get();
        return nullptr;
    }
    void Key()
    {
        const double Start = FPlatformTime::Seconds();
        TSharedPtr<SWindow> Window = FSlateApplication::Get().GetActiveTopLevelWindow();
        FSession* Target = nullptr;
        for (auto& S : Sessions)
        {
            UGameInstance* Game = S->GI.Get();
            UGameViewportClient* View = Game ? Game->GetGameViewportClient() : nullptr;
            if (!View || !S->Started || !Window || View->GetWindow() != Window) continue;
            if (Target) return; // Ambiguous shared viewport. The player input path can still identify it.
            Target = S.Get();
        }
        if (Target) Target->NeedsF8 = true;
        Charge(Start);
    }
    void Cleanup(UWorld* W, bool, bool)
    {
        const double Start = FPlatformTime::Seconds();
        if (FSession* S = Match(W))
        {
            if (S->NeedsF8 || !S->Alert.IsNone())
            {
                S->Now = FPlatformTime::Seconds() - S->Began;
                S->Capture(S->NeedsF8 ? FName(TEXT("F8")) : S->Alert);
                S->NeedsF8 = false;
            }
            S->Detach();
        }
        Charge(Start);
    }
    void ScriptError(const UObject* Object, const FFrame&, const FBlueprintExceptionInfo& Info)
    {
        if (!IsInGameThread() || Info.GetType() != EBlueprintExceptionType::AccessViolation || !IsValid(Object)) return;
        const double Start = FPlatformTime::Seconds();
        if (FSession* S = Match(Object->GetWorld()))
        {
            // Object class only. No script stack, expressions, argument values or message text.
            S->Record(TEXT("blueprint"),Object->GetClass()->GetFName(),TEXT("access_violation"));
            S->NoteError(TEXT("BlueprintRuntimeError"),1);
        }
        Charge(Start);
    }
    void NetworkError(UWorld* W, UNetDriver*, ENetworkFailure::Type Kind, const FString&)
    {
        if (FSession* S = Match(W)) S->NoteFailure(FName(ENetworkFailure::ToString(Kind)));
    }
    void TravelError(UWorld* W, ETravelFailure::Type Kind, const FString&)
    {
        if (FSession* S = Match(W)) S->NoteFailure(FName(ETravelFailure::ToString(Kind)));
    }
    void Stats()
    {
        if (!Measure || !Frames) return;
        int32 P99 = 0, N = 0;
        for (; P99 < 1001; ++P99)
        {
            N += Histogram[P99];
            if (N >= FMath::CeilToInt(Frames * .99)) break;
        }
        UE_LOG(LogRedCoreRecorder, Display,
            TEXT("RCR metrics enabled=%d frames=%d wallMeanMs=%.4f wallMaxMs=%.4f cpuMeanUs=%.3f cpuP99UpperUs=%d cpuMaxUs=%.2f over100us=%d saveFrames=%d saveMaxUs=%.2f arraysPeakBytes=%lld failedWrites=%u"),
            int32(Options.Enabled), Frames, FrameTotal / Frames, FramePeak, Total / Frames,
            P99, Peak, Expensive, SaveFrames, SavePeak, (long long)MaxBytes, Writer.Failures);
    }
    void Frame()
    {
        const double Start = FPlatformTime::Seconds();
        const double Ms = Previous ? (Start - Previous) * 1000. : 0.;
        Previous = Start;
        if (!GEngine || IsEngineExitRequested()) return;
        if (!Hooked && Options.Enabled)
        {
            if (Options.Network)
            {
                FailureHandle = GEngine->OnNetworkFailure().AddRaw(this, &FRecorderModule::NetworkError);
                TravelHandle = GEngine->OnTravelFailure().AddRaw(this, &FRecorderModule::TravelError);
            }
            Hooked = true;
        }
        if (Options.Enabled && !Hotkey && FSlateApplication::IsInitialized() && !IsRunningDedicatedServer())
        {
            Hotkey = MakeShared<FHotkey>();
            Hotkey->Press = [this]{ Key(); };
            FSlateApplication::Get().RegisterInputPreProcessor(Hotkey, 0);
        }
        bool Playing = false, Saving = false;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            if (Context.WorldType != EWorldType::Game && Context.WorldType != EWorldType::PIE) continue;
            UWorld* W = Context.World();
            if (!W || W->bIsTearingDown || !W->GetGameInstance()) continue;
            Playing = true;
            if (!Options.Enabled) continue;
            UGameInstance* Game = W->GetGameInstance();
            FSession* Session = nullptr;
            for (auto& S : Sessions) if (S->GI.Get() == Game) { Session = S.Get(); break; }
            if (!Session)
            {
                if (Sessions.Num() >= MaxSessions || FPlatformMemory::GetStats().AvailablePhysical < (64ull << 20)) continue;
                Session = Sessions.Add_GetRef(MakeUnique<FSession>()).Get();
                Session->Init(Options, Writer, Game, Directory, GameVersion, Version);
            }
            Session->Attach(W);
            // A long blocking map load can also stall the old client world in single-process PIE.
            if (Context.PendingNetGame || (W->GetNetMode()==NM_Client
                && (!W->GetNetDriver() || !W->GetNetDriver()->ServerConnection)))
                Session->StableAt = Start - Session->Began + 2.;
            Saving |= Session->Pending.IsValid();
            Session->Tick(Start, Ms);
            Saving |= Session->Pending.IsValid();
        }
        if (Options.Enabled)
        {
            for (int32 I=Sessions.Num()-1; I>=0; --I)
            {
                FSession& S = *Sessions[I];
                bool WorldContextExists = S.World.IsValid();
                if (!WorldContextExists && S.GI.IsValid())
                    for (const FWorldContext& Context : GEngine->GetWorldContexts())
                        if (Context.OwningGameInstance == S.GI.Get()) { WorldContextExists = true; break; }
                if (!S.GI.IsValid() || !WorldContextExists)
                {
                    S.End();
                    Sessions.RemoveAtSwap(I);
                }
            }
            Writer.Pump();
        }
        if (Measure && Playing)
        {
            int64 Bytes = sizeof(*this) + Writer.Bytes();
            for (auto& S : Sessions) Bytes += S->Bytes();
            MaxBytes = FMath::Max(MaxBytes, Bytes);
            const double Us = (FPlatformTime::Seconds() - Start + FrameCost) * 1.e6;
            ++Histogram[FMath::Clamp(FMath::CeilToInt(Us), 0, 1001)];
            Peak = FMath::Max(Peak, Us); Total += Us;
            FrameTotal += Ms; FramePeak = FMath::Max(FramePeak, Ms);
            if (Us > 100.) ++Expensive;
            if (Saving || Writer.InFlight.IsValid()) { ++SaveFrames; SavePeak = FMath::Max(SavePeak, Us); }
            if (++Frames % 300 == 0) Stats();
        }
        if (WasPlaying && !Playing) Stats();
        WasPlaying = Playing;
        FrameCost = 0.;
    }
public:
    void StartupModule() override
    {
        const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("RedCoreRecorder"));
        if (!Plugin) return;
        Options.Load(Plugin->GetBaseDir() / TEXT("Config/DefaultRedCoreRecorder.ini"));
        Options.Enabled &= !FParse::Param(FCommandLine::Get(), TEXT("NoRedCoreRecorder"));
        Measure = FParse::Param(FCommandLine::Get(), TEXT("RCRMeasure"));
        UE_LOG(LogRedCoreRecorder, Display, TEXT("Recorder enabled=%d measure=%d"), int32(Options.Enabled), int32(Measure));
        if (!Options.Enabled && !Measure) return;
        Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("RedCoreRecorder"));
        Version = Plugin->GetDescriptor().VersionName;
        GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), GameVersion, GGameIni);
        if (GameVersion.IsEmpty()) GameVersion = TEXT("unknown");
        if (Options.Enabled)
        {
            CleanupHandle = FWorldDelegates::OnWorldCleanup.AddRaw(this, &FRecorderModule::Cleanup);
            if (Options.Stability && GLog)
            {
                ScriptHandle = FBlueprintCoreDelegates::OnScriptException.AddRaw(this, &FRecorderModule::ScriptError);
                Errors.Dispatch = [this](UWorld* W, FName Code)
                {
                    const double Start = FPlatformTime::Seconds();
                    FSession* S = Match(W);
                    if (!S && !W && Sessions.Num() == 1 && Sessions[0]->Started) S = Sessions[0].Get();
                    if (S) S->NoteError(Code, 1);
                    Charge(Start);
                };
                GLog->AddOutputDevice(&Errors);
            }
        }
        TickHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FRecorderModule::Frame);
        ExitHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FRecorderModule::Stop);
    }
    void ShutdownModule() override
    {
        FCoreDelegates::OnEnginePreExit.Remove(ExitHandle);
        Stop();
    }
    void Stop()
    {
        if (Stopped) return;
        Stopped = true;
        FBlueprintCoreDelegates::OnScriptException.Remove(ScriptHandle);
        if (GLog && Errors.Dispatch) GLog->RemoveOutputDevice(&Errors);
        Errors.Dispatch = nullptr;
        FCoreDelegates::OnEndFrame.Remove(TickHandle);
        FWorldDelegates::OnWorldCleanup.Remove(CleanupHandle);
        if (GEngine)
        {
            GEngine->OnNetworkFailure().Remove(FailureHandle);
            GEngine->OnTravelFailure().Remove(TravelHandle);
        }
        if (Hotkey && FSlateApplication::IsInitialized()) FSlateApplication::Get().UnregisterInputPreProcessor(Hotkey);
        Hotkey.Reset();
        for (auto& S : Sessions) S->End();
        Sessions.Reset();
        Writer.Pump(true);
        Stats();
    }
};
}
IMPLEMENT_MODULE(RedCore::FRecorderModule, RedCoreRecorder)
