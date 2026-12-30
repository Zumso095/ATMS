#include "Recorder.h"
#include "Async/Async.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformProcess.h"
#include "HAL/FileManager.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "Engine/EngineBaseTypes.h"

namespace RedCore
{
const TCHAR* RoleName(uint8 Role)
{
    switch (Role)
    {
        case NM_Standalone: return TEXT("standalone");
        case NM_DedicatedServer: return TEXT("server");
        case NM_ListenServer: return TEXT("host");
        case NM_Client: return TEXT("client");
        default: return TEXT("unknown");
    }
}
FString CleanName(FName N)
{
    if (N.IsNone()) return FString();
    FString V = N.ToString().Left(128);
    for (TCHAR& C : V) if (C < 32 || C == TEXT('"') || C == TEXT('\\')) C = TEXT('_');
    return V;
}

static FString Line(const FPacket& P, const FEvent& E, const TCHAR* Range)
{
    const FString Link = E.Attempt ? FString::FromInt(E.Attempt) : TEXT("null");
    const FString Slot = E.Slot >= 0 ? FString::FromInt(E.Slot) : TEXT("null");
    const FString Clock = E.Server >= 0 ? FString::Printf(TEXT("%.4f"),E.Server) : TEXT("null");
    const FString Before = E.Values && FMath::IsFinite(E.Before) ? FString::Printf(TEXT("%.8g"), E.Before) : TEXT("null");
    const FString After = E.Values && FMath::IsFinite(E.After) ? FString::Printf(TEXT("%.8g"), E.After) : TEXT("null");
    return FString::Printf(
        TEXT("{\"n\":%u,\"t\":%.6f,\"server\":%s,\"role\":\"%s\",\"map\":\"%s\",\"slot\":%s,\"object\":%u,\"class\":\"%s\",\"kind\":\"%s\",\"action\":\"%s\",\"attempt\":%s,\"before\":%s,\"after\":%s,\"result\":\"%s\",\"phase\":\"%s\",\"key\":%s}\n"),
        E.Seq,E.Time,*Clock,RoleName(E.Role),*CleanName(E.Map),*Slot,E.Object,*CleanName(E.Type),
        *CleanName(E.Kind),*CleanName(E.Name),*Link,*Before,*After,*CleanName(E.Result),
        E.Snapshot ? TEXT("snapshot") : E.Seq == P.Marker ? TEXT("trigger") : Range,
        E.Milestone ? TEXT("true") : TEXT("false"));
}

static FString Report(const FPacket& P)
{
    FString Out;
    Out.Reserve(10000);
    Out += FString::Printf(TEXT("# Red Core Recorder · %s\n\nФормат 1.0 · игра %s · плагин %s  \nСессия %s · начало UTC %s  \nЭпизод %s · %s · %s · %s\n\n"),
        P.Summary ? TEXT("серверная история") : TEXT("эпизод"),*P.GameVersion,*P.RecorderVersion,*P.Session,*P.StartUtc,
        *P.Episode,RoleName(P.Role),*CleanName(P.Map),*CleanName(P.Mode));
    Out += FString::Printf(TEXT("**%s** в %.3f с, событие #%u. "), *CleanName(P.Reason),P.Trigger,P.Marker);
    if (P.Summary) Out += TEXT("Ключевые переходы хоста за сессию. Подробные события и снимок в сводку не входят.\n");
    else
    {
        Out += FString::Printf(TEXT("Окно [%.3f, %.3f] с. До отметки %.3f с, после %.3f с. %s%s\n"),
            P.Start,P.End,P.Trigger-P.Start,P.End-P.Trigger,
            P.Trigger-P.Start < Past-.001 ? TEXT("Начало окна неполное. ") : TEXT(""),
            P.Interrupted ? TEXT("Запись прервана до конца окна.") : TEXT(""));
    }
    Out += FString::Printf(TEXT("\nПотери и ограничения: подробные записи или интервалы %u, вытесненные переходы %u, объединённые или ограниченные сигналы %u, неудачные попытки записи процесса %u.\n"),
        P.Dropped,P.HistoryLost,P.Merged,P.FailedWrites);
    Out += FString::Printf(TEXT("\nСбор (1 включён): ввод %d, UI %d, сеть %d, GAS %d, мир %d, стабильность %d.\n"),
        int32(P.Input),int32(P.Interface),int32(P.Network),int32(P.Abilities),int32(P.WorldState),int32(P.Stability));
    if (P.Server >= 0)
        Out += FString::Printf(TEXT("\nСерверные часы при фиксации %.3f с. Последний локальный ping %.1f мс (−1 означает нет данных).\n"),P.Server,P.Ping);
    if (P.Reason == TEXT("F8")) Out += TEXT("\nРучная отметка игрока. Сама по себе не подтверждает ошибку.\n");
    if (P.Reason == TEXT("PawnOscillation")) Out += TEXT("\nНаблюдались частые смены персонажа. Проверьте штатные переходы в наблюдателя и обратно.\n");
    if (P.Reason == TEXT("PlayingWithoutPawn")) Out += TEXT("\nКонтроллер долго остаётся в состоянии Playing без персонажа. Проверьте переход карты и ожидание возрождения.\n");
    if (P.Reason == TEXT("Hitch")) Out += TEXT("\nКадр оказался длиннее установленного порога. Время включает ожидание и сворачивание окна.\n");
    if (P.Reason == TEXT("BlueprintRuntimeError")) Out += TEXT("\nUE сообщил об ошибке выполнения Blueprint. Текст сообщения не сохраняется.\n");
    if (P.Reason == TEXT("ModeLoadFailed")) Out += TEXT("\nИгра сообщила об отказе загрузки режима.\n");
    auto Describe = [](const FEvent& E)
    {
        FString LineText = FString::Printf(TEXT("- #%u · %.3f с · %s · %s %s · %s"), E.Seq,E.Time,
            RoleName(E.Role),*CleanName(E.Kind),*CleanName(E.Name),*CleanName(E.Result));
        if (E.Object) LineText += FString::Printf(TEXT(" · %s/%u"), *CleanName(E.Type),E.Object);
        if (E.Values) LineText += FString::Printf(TEXT(" · %.5g → %.5g"), E.Before,E.After);
        return LineText + TEXT("\n");
    };
    bool HasEvidence = false;
    for (const auto* Set : {&P.Keys,&P.Events,&P.Tail})
        for (const FEvent& E : *Set) if (P.FirstEvidence && E.Seq == P.FirstEvidence) HasEvidence = true;
    if (HasEvidence)
        Out += FString::Printf(TEXT("\nПервый наблюдаемый признак отклонения в выбранной цепочке — #%u. Причину проверьте по коду и второй стороне.\n"), P.FirstEvidence);
    else if (!P.Summary) Out += TEXT("\nПервое расхождение по доступным данным не установлено.\n");
    if (!P.Summary)
    {
        Out += TEXT("\n## Состояние при фиксации\n\n");
        int32 Shown = 0;
        for (const FEvent& E : P.Tail)
            if (E.Snapshot && (E.Kind != TEXT("state") || E.Name == TEXT("Health") || E.Name == TEXT("Mana")
                || E.Name == TEXT("MoveIgnored") || E.Name == TEXT("LookIgnored") || E.Name == TEXT("Cursor")
                || E.Name == TEXT("ViewportFocus") || E.Name == TEXT("Paused") || E.Name == TEXT("ServerConnection")))
            {
                if (Shown++ < 18) Out += Describe(E);
            }
        if (!Shown) Out += TEXT("Нет доступного снимка.\n");
        if (Shown > 18) Out += TEXT("\nОстальные значения находятся в строках snapshot.\n");
    }
    Out += TEXT("\n## Хронология · выборка\n\n");
    for (int32 I=FMath::Max(0,P.Keys.Num()-(P.Summary ? 24 : 4)); I<P.Keys.Num(); ++I) Out += Describe(P.Keys[I]);
    for (int32 I=FMath::Max(0,P.Events.Num()-10); I<P.Events.Num(); ++I) Out += Describe(P.Events[I]);
    int32 After = 0;
    for (const FEvent& E : P.Tail) if (!E.Snapshot && After++ < 8) Out += Describe(E);
    Out += TEXT("\n## Как читать Events.jsonl\n\n")
           TEXT("n — порядковый номер, t — монотонные секунды с начала локальной сессии, server — последнее доступное время мира сервера. ")
           TEXT("role и map действуют для данной строки. slot — временный числовой номер игрока в матче, object — локальный номер экземпляра, 0 — общий контекст. ")
           TEXT("class, kind, action, result — наблюдаемые класс, тип, действие и исход. attempt указывает на начало попытки или ближайшее действие ввода для start_near_input. Близость во времени не доказывает связь. ")
           TEXT("before и after — числа до и после. Для initial и current повторяется доступное значение. null — значение неизвестно или неприменимо. ")
           TEXT("phase различает историю, окно до события, отметку, снимок и продолжение. key отмечает важный переход. Пропуски в номерах истории нормальны.\n\n")
           TEXT("Сопоставляйте стороны по карте, переходам, slot и времени server внутри одной карты. Session и object принадлежат одной машине. ")
           TEXT("Общего подтверждённого ID матча нет. Задержка, частота наблюдения, пауза, репликация, предсказание и смена карты дают неопределённость. Точной границы ошибки часов нет.\n\n")
           TEXT("Отсутствие строки не доказывает отсутствие действия. unavailable — нет источника. Пропуски из-за ограничений указаны выше. ")
           TEXT("Доступность GAS зависит от роли. Состояние курсора и HUD не подтверждает отрисовку, звук или доставку RPC. ")
           TEXT("Внутренние ветви Blueprint, трасса выстрела и причина отклонения урона могут быть недоступны. Неизменные HP или тег бессмертия не доказывают попадание. ")
           TEXT("Серверные сообщения о смерти и воскрешении не обязаны быть на клиенте.\n");
    return Out;
}

// Streaming ZIP (STORE). Fixed ASCII entry names, UTF-8 payloads, CRC per entry.
// Output is never exposed under its final name until both central directory and data are flushed.
struct FZip
{
    struct FEntry { const ANSICHAR* Name; uint32 Start=0, Size=0, CRC=0; };
    IFileHandle& File;
    int64 Limit;
    TArray<uint8> Buffer;
    bool Ok = true;
    FEntry Entries[2] = {{"Report.md"},{"Events.jsonl"}};
    FZip(IFileHandle& Handle, int64 Max) : File(Handle), Limit(Max) { Buffer.Reserve(65536); }
    void Flush()
    {
        if (Ok && Buffer.Num()) Ok = File.Write(Buffer.GetData(),Buffer.Num());
        Buffer.Reset();
    }
    uint32 Tell() { return uint32(File.Tell() + Buffer.Num()); }
    void Raw(const void* Data,int32 N)
    {
        if (!Ok || Tell()+int64(N)>Limit) { Ok = false; return; }
        if (Buffer.Num()+N > 65536) Flush();
        if (Ok) Buffer.Append(static_cast<const uint8*>(Data),N);
    }
    void U16(uint16 V) { uint8 B[] = { uint8(V),uint8(V>>8) }; Raw(B,2); }
    void U32(uint32 V) { U16(uint16(V)); U16(uint16(V>>16)); }
    void Header(FEntry& E, bool Central)
    {
        const int32 Len = FCStringAnsi::Strlen(E.Name);
        U32(Central ? 0x02014b50 : 0x04034b50);
        if (Central) U16(20);
        U16(20); U16(8); U16(0); U16(0); U16(0x21);
        U32(E.CRC); U32(E.Size); U32(E.Size); U16(uint16(Len)); U16(0);
        if (Central) { U16(0); U16(0); U16(0); U32(0); U32(E.Start); }
        Raw(E.Name,Len);
    }
    void Add(FEntry& E,const FString& Text)
    {
        FTCHARToUTF8 Converted(*Text);
        E.CRC = FCrc::MemCrc32(Converted.Get(),Converted.Length(),E.CRC);
        E.Size += Converted.Length();
        Raw(Converted.Get(),Converted.Length());
    }
    bool Write(const FPacket& P)
    {
        for (int32 Part=0; Part<2; ++Part)
        {
            FEntry& E = Entries[Part]; E.Start = Tell(); Header(E,false);
            if (!Part) Add(E,Report(P));
            else
            {
                for (const auto* Set : {&P.Keys,&P.Events,&P.Tail})
                    for (const FEvent& Event : *Set)
                    {
                        if (!Ok) return false;
                        Add(E,Line(P,Event,Set == &P.Keys ? TEXT("history") : Set == &P.Events ? TEXT("before") : TEXT("after")));
                    }
            }
            U32(0x08074b50); U32(E.CRC); U32(E.Size); U32(E.Size);
        }
        const uint32 Directory = Tell();
        for (FEntry& E : Entries) Header(E,true);
        const uint32 Size = Tell()-Directory;
        U32(0x06054b50); U16(0); U16(0); U16(2); U16(2); U32(Size); U32(Directory); U16(0);
        Flush();
        return Ok && File.Flush();
    }
};

static int64 PacketBytes(const FPacket& P)
{
    return sizeof(P)+P.Events.GetAllocatedSize()+P.Keys.GetAllocatedSize()+P.Tail.GetAllocatedSize()+4096;
}

bool FWriter::Push(TUniquePtr<FPacket> P)
{
    if (!P || Waiting.Num()+int32(InFlight.IsValid()) >= MaxBacklog)
    {
        ++Failures; return false;
    }
    Waiting.Add(MoveTemp(P));
    return true;
}
int64 FWriter::Bytes() const
{
    int64 Sum = ActiveBytes + Waiting.GetAllocatedSize();
    for (const auto& P : Waiting) Sum += PacketBytes(*P);
    return Sum;
}
void FWriter::Pump(bool Drain)
{
    do
    {
        if (InFlight.IsValid())
        {
            if (!Drain && !InFlight.IsReady()) return;
            if (!InFlight.Get())
            {
                ++Failures;
                UE_LOG(LogTemp, Warning, TEXT("RedCoreRecorder: archive write failed; no diagnostic payload logged."));
            }
            InFlight = TFuture<bool>();
            ActiveBytes = 0;
        }
        if (!Waiting.Num()) return;
        auto P = MoveTemp(Waiting[0]);
        Waiting.RemoveAt(0,1,EAllowShrinking::No);
        ActiveBytes = PacketBytes(*P)+262144;
        InFlight = Async(EAsyncExecution::ThreadPool, [Packet=MoveTemp(P)] { return FWriter::Write(*Packet); });
    } while (Drain);
}

static bool OwnFile(const FString& Name, const TCHAR* Extension)
{
    if (!Name.EndsWith(Extension)) return false;
    FString Stem = Name.LeftChop(FCString::Strlen(Extension));
    FGuid G;
    for (const TCHAR* Prefix : {TEXT("RCR-host-"),TEXT("RCR-server-"),TEXT("RCR-client-"),TEXT("RCR-standalone-")})
        if (Stem.RemoveFromStart(Prefix)) return FGuid::ParseExact(Stem,EGuidFormats::Digits,G);
    return false;
}

bool FWriter::Write(const FPacket& P)
{
    if (P.Directory.IsEmpty() || P.Episode.Len()!=32 || P.DiskMiB<1 ||
        FPlatformMemory::GetStats().AvailablePhysical < (32ull<<20)) return false;
    IPlatformFile& FS = FPlatformFileManager::Get().GetPlatformFile();
    if (!FS.CreateDirectoryTree(*P.Directory)) return false;
    // Serialize retention only on background workers in this installation.
    FSystemWideCriticalSection Guard(TEXT("ATMS-RedCoreRecorder-Reports"),FTimespan::FromSeconds(5));
    if (!Guard.IsValid()) return false;
    const FString Root = P.Directory / (FString(TEXT("RCR-")) + RoleName(P.Role) + TEXT("-") + P.Episode);
    const FString Part = Root + TEXT(".part"), Final = Root + TEXT(".zip");
    if (FS.FileExists(*Final)) return false;
    struct FOld { FString Path; int64 Size; FDateTime Date; };
    TArray<FOld> Existing;
    int64 Used = 0;
    bool Complete = true;
    const bool Listed = FS.IterateDirectory(*P.Directory,[&](const TCHAR* Path,bool IsDir)
    {
        if (IsDir) return true;
        const FString Name = FPaths::GetCleanFilename(Path);
        if (OwnFile(Name,TEXT(".part")))
        {
            // A writer holds the same mutex throughout the transaction.
            if (!FS.DeleteFile(Path)) { Complete = false; return false; }
        }
        if (OwnFile(Name,TEXT(".zip")))
        {
            if (Existing.Num() >= 8192) { Complete = false; return false; }
            const int64 Size = FS.FileSize(Path);
            if (Size < 0) { Complete = false; return false; }
            Used += Size;
            Existing.Add(FOld{Path,Size,FS.GetTimeStamp(Path)});
        }
        return true;
    });
    if (!Listed || !Complete) return false;
    const int64 Cap = int64(FMath::Min(128,P.DiskMiB)) << 20;
    TUniquePtr<IFileHandle> File(FS.OpenWrite(*Part));
    if (!File) return false;
    FZip Zip(*File,Cap);
    const bool Written = Zip.Write(P);
    File.Reset();
    const int64 Size = FS.FileSize(*Part);
    if (!Written || Size <= 0 || Size > Cap) { FS.DeleteFile(*Part); return false; }
    Existing.Sort([](const FOld& A,const FOld& B){ return A.Date < B.Date; });
    for (const FOld& Old : Existing)
    {
        if (Used + Size <= Cap && Existing.Num() < 8192) break;
        if (!FS.DeleteFile(*Old.Path)) { FS.DeleteFile(*Part); return false; }
        Used -= Old.Size;
        if (Used + Size <= Cap) break;
    }
    if (Used+Size>Cap || !FS.MoveFile(*Final,*Part)) { FS.DeleteFile(*Part); return false; }
    return true;
}
}
