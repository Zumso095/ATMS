#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "HAL/ThreadSafeCounter.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UGameInstance;
class UInputAction;
class UAbilitySystemComponent;
class UGameplayAbility;
class UWorld;
class APlayerController;
class APawn;
class APlayerState;
class UActorComponent;
class UGameplayEffect;
struct FGameplayTag;
struct FGameplayTagContainer;
struct FOnAttributeChangeData;
struct FAbilityEndedData;
struct FGameplayEffectSpec;
struct FActiveGameplayEffect;
struct FActiveGameplayEffectHandle;

namespace RedCore
{
constexpr int32 DetailCapacity = 4096;
constexpr int32 HistoryCapacity = 384;
constexpr int32 TailCapacity = 1024;
constexpr int32 MaxSessions = 5;
constexpr int32 MaxBacklog = 4;
constexpr int32 MaxActors = 8;
constexpr double Past = 60.0;
constexpr double Future = 5.0;

struct FOptions
{
    bool Enabled = true, Input = true, Interface = true, Network = true, Abilities = true;
    bool WorldState = true, Stability = true, AutoCapture = true;
    float SampleSeconds = 0.25f, HitchMs = 350.f, CooldownSeconds = 15.f;
    int32 DiskMiB = 128;
    void Load(const FString& Path);
};

// Only value types cross the thread boundary. Names are from reflected schema, never instance names.
struct FEvent
{
    double Time = 0, Server = -1;
    double Before = 0, After = 0;
    FName Kind, Name, Result, Type, Map;
    uint32 Seq = 0, Object = 0, Attempt = 0;
    int32 Slot = -1;
    uint8 Role = 0;
    bool Values = false, Milestone = false, Snapshot = false;
};
static_assert(sizeof(FEvent) <= 144, "Recorder memory contract");

struct FRing
{
    TArray<FEvent> Data;
    int32 Head = 0, Capacity = 0;
    uint32 Wrapped = 0;
    double LastEvicted = -1;
    void Init(int32 N) { Capacity = N; Data.Reserve(N); }
    void Add(const FEvent& E);
    const FEvent& At(int32 Index) const { return Data[(Head + Index) % Data.Num()]; }
};

struct FPacket
{
    FString Session, Episode, GameVersion, RecorderVersion, StartUtc, Directory;
    FName Map, Reason, Mode;
    uint8 Role = 0;
    double Trigger = 0, Start = 0, End = 0, Server = -1, Ping = -1;
    uint32 Marker = 0, FirstEvidence = 0, HistoryLost = 0, Dropped = 0, Merged = 0, FailedWrites = 0;
    int32 DiskMiB = 128;
    bool Summary = false, Interrupted = false;
    bool Input = false, Abilities = false, Interface = false, Network = false, WorldState = false, Stability = false;
    TArray<FEvent> Keys, Events, Tail;
    void CopyWindow(const FRing& Detail, const FRing& History);
    void Append(const FEvent& E);
};

struct FWriter
{
    TArray<TUniquePtr<FPacket>> Waiting;
    TFuture<bool> InFlight;
    uint32 Failures = 0;
    int64 ActiveBytes = 0;
    bool Push(TUniquePtr<FPacket> P);
    void Pump(bool Drain = false);
    int64 Bytes() const;
    static bool Write(const FPacket& P);
};

struct FWatch
{
    double Since = 0, Last = -1;
    uint32 First = 0;
    int32 Count = 0;
    bool Repeat(double Time, uint32 Seq, int32 Threshold, double Span);
};

struct FAttempt
{
    TWeakObjectPtr<UGameplayAbility> Ability;
    FName Name;
    uint32 Seq = 0;
};

struct FSession;
struct FSubject : public TSharedFromThis<FSubject>
{
    FSession* Session = nullptr;
    TWeakObjectPtr<APawn> Pawn;
    TWeakObjectPtr<APlayerState> Player;
    TWeakObjectPtr<UAbilitySystemComponent> ASC;
    int32 Slot = -1;
    uint32 Id = 0;
    FName Type;
    TArray<FAttempt> Attempts;
    TMap<FName, double> Fields;
    TMap<FName, FName> Names;
    bool SampledVitals = false;
    bool NPC = false, Seen = false;
    FWatch Possessions;
    double UnpossessedAt = -1;
    uint32 MissingSeq = 0;
    bool Local = false;
    void Bind(UAbilitySystemComponent* Source);
    void Unbind();
    void Sample(bool Snapshot);
    void Field(FName Key, double Value, bool Snapshot, bool Important = false);
    void Named(FName Key, FName Value, bool Snapshot);
    void Activated(UGameplayAbility* Ability);
    void Ended(const FAbilityEndedData& End);
    void Failed(const UGameplayAbility* Ability, const FGameplayTagContainer& Reasons);
    void Changed(const FOnAttributeChangeData& Change);
    void Tag(FGameplayTag TagName, int32 Count);
    void Effect(UAbilitySystemComponent* Owner, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Handle);
    void Removed(const FActiveGameplayEffect& Effect);
};

struct FSession
{
    const FOptions* Opt = nullptr;
    FWriter* Sink = nullptr;
    TWeakObjectPtr<UGameInstance> GI;
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<APlayerController> Controller;
    TArray<TSharedPtr<FSubject>> Subjects;
    FSubject Global;
    FRing Detail, History;
    TUniquePtr<FPacket> Pending;
    FString Session, StartUtc, Directory, GameVersion, RecorderVersion;
    FName Map, Mode, Alert;
    double Began = 0, Now = 0, SampleAt = 0, Server = -1, Ping = -1;
    double LastCapture = -100, LastTick = 0, MapAt = 0, StableAt = 0, ActiveTime = 0;
    double LastMem = 0, LastHeartbeat = -5;
    bool LowMemory = false;
    uint32 NextObject = 0, Seq = 0, Evidence = 0, Lost = 0, Limited = 0;
    uint8 Role = 0, ServerRole = 0;
    int32 EventsThisFrame = 0, SampleStage = -2;
    bool Paused = false, Snapshot = false, WasServer = false, NeedsF8 = false;
    bool WasPaused = false, Started = false;
    FWatch ErrorBurst;
    void Init(const FOptions& Options, FWriter& Writer, UGameInstance* Game, const FString& Dir,
              const FString& GameVer, const FString& PluginVer);
    void Attach(UWorld* W);
    void Detach();
    void End();
    void Tick(double Wall, double FrameMs);
    void Sample(bool Full);
    void ScanPlayers();
    void InspectInput();
    void InspectWorld(bool Full);
    void Request(FName Reason, uint32 First = 0);
    void Capture(FName Reason, bool Summary = false);
    void Finish(bool Interrupted);
    uint32 Record(FName Kind, FName Name, FName Result, const FSubject* Subject = nullptr,
                  bool Key = false, uint32 Link = 0, double Before = 0, double After = 0, bool Values = false);
    void NoteError(FName Category, int32 Count);
    void NoteFailure(FName Type);
    void Action(FName ActionName, bool Pressed);
    TMap<FName, bool> Actions;
    double PollInputAt = 0, ResolveAt = 0;
    TArray<TWeakObjectPtr<UInputAction>> Observed;
    uint32 RecentIntent = 0;
    double IntentAt = -1;
    int32 ScopeOmitted = 0;
    bool IsEligibleForAlarm() const { return !Paused && Now >= StableAt && Started && Opt->AutoCapture; }
    int64 Bytes() const;
};

const TCHAR* RoleName(uint8 Role);
FString CleanName(FName Name);
void Charge(double Start);
}
