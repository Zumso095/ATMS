#include "Recorder.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Engine/EngineBaseTypes.h"

namespace RedCore
{
static constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecorderWindow, "RedCoreRecorder.Window", Flags)
bool FRecorderWindow::RunTest(const FString&)
{
    FRing Detail, History;
    Detail.Init(512); History.Init(32);
    for (int32 I=0; I<=400; ++I)
    {
        FEvent E;
        E.Time=I*.25; E.Seq=I+1; E.Milestone=(I%20)==0;
        Detail.Add(E); if (E.Milestone) History.Add(E);
    }
    for (bool Auto : {false,true})
    {
        FPacket P;
        P.Reason = Auto ? TEXT("PawnOscillation") : TEXT("F8");
        P.Trigger = 100;
        P.CopyWindow(Detail,History);
        TestEqual(TEXT("Inclusive history"),P.Events.Num(),241);
        TestEqual(TEXT("Exact start"),P.Events[0].Time,40.);
        TestEqual(TEXT("No duplicate on boundary"),P.Keys.Last().Time,35.);
        FEvent E; E.Seq=402; E.Time=100; E.Snapshot=true;
        P.Append(E);
        E.Seq++; E.Snapshot=false; E.Time=105; P.Append(E);
        E.Seq++; E.Time=105.01; P.Append(E);
        TestEqual(TEXT("Inclusive five seconds and no later"),P.Tail.Num(),2);
        TestTrue(TEXT("Snapshot between marker and tail"),P.Tail[0].Snapshot);
    }
    FPacket Start;
    Start.Trigger=3; Start.CopyWindow(Detail,History);
    TestEqual(TEXT("Short start"),Start.Start,0.);
    TestEqual(TEXT("No data from future"),Start.Events.Last().Time,3.);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecorderLimits, "RedCoreRecorder.Limits", Flags)
bool FRecorderLimits::RunTest(const FString&)
{
    FRing R, Keys;
    R.Init(32); Keys.Init(4);
    for (int32 I=0;I<50000;++I)
    {
        FEvent E; E.Seq=I+1; E.Time=I*.001; R.Add(E);
        if (I%100==0) Keys.Add(E);
    }
    TestEqual(TEXT("Bounded at 32"),R.Data.Num(),32);
    TestEqual(TEXT("Chronological first"),R.At(0).Seq,uint32(49969));
    FPacket P; P.Trigger=50; P.CopyWindow(R,Keys);
    TestTrue(TEXT("Evictions visible"),P.Dropped && P.HistoryLost);
    FEvent E; E.Time=51;
    for (int32 I=0; I<TailCapacity+99; ++I) P.Append(E);
    TestEqual(TEXT("Tail bounded"),P.Tail.Num(),TailCapacity);
    TestTrue(TEXT("Drops reported"),P.Dropped>=99);
    E.Kind=TEXT("window"); E.Name=TEXT("End"); P.Append(E);
    TestEqual(TEXT("Boundary survives overflow"),P.Tail.Last().Name,FName(TEXT("End")));
    FWriter W;
    for (int32 I=0;I<MaxBacklog;++I) TestTrue(TEXT("Room"),W.Push(MakeUnique<FPacket>()));
    TestFalse(TEXT("Reject overflowing queue"),W.Push(MakeUnique<FPacket>()));
    TestEqual(TEXT("Record lost output"),W.Failures,uint32(1));
    FWatch Watch;
    for (int32 I=0; I<10; ++I) TestFalse(TEXT("Normal spacing"),Watch.Repeat(10.*I,I+1,6,4));
    for (int32 I=0; I<10; ++I) TestEqual(TEXT("One alarm per burst"),Watch.Repeat(120.+.1*I,10+I,6,4),I==5);
    TestEqual(TEXT("Start of evidence"),Watch.First,uint32(10));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecorderControl, "RedCoreRecorder.Control", Flags)
bool FRecorderControl::RunTest(const FString&)
{
    FOptions O; FWriter W;
    FSession S;
    S.Init(O,W,nullptr,TEXT(""),TEXT("synthetic"),TEXT("1.0.0"));
    S.Started=true; S.Now=70; S.Paused=true;
    S.Request(TEXT("Hitch"),1);
    TestTrue(TEXT("No alarm on pause"),S.Alert.IsNone());
    S.Paused=false;
    S.NoteError(TEXT("LogNet"),1);
    TestTrue(TEXT("One incidental error is not an alarm"),S.Alert.IsNone());
    S.NoteError(TEXT("ModeLoadFailed"),1);
    TestEqual(TEXT("Terminal error"),S.Alert,FName(TEXT("ModeLoadFailed")));
    S.Capture(S.Alert);
    S.Snapshot=true;
    S.Global.Slot = 3;
    S.Global.Field(TEXT("MoveIgnored"),0,true);
    S.Snapshot=false;
    TestEqual(TEXT("Snapshot attribution"),S.Pending->Tail.Last().Slot,3);
    S.Now=71; S.Capture(TEXT("F8"));
    TestTrue(TEXT("Joined repeated trigger"),S.Pending && S.Pending->Merged==1);
    S.Record(TEXT("connection"),TEXT("response"),TEXT("late"));
    S.Finish(true);
    TestTrue(TEXT("Truncated after real elapsed time"),W.Waiting[0]->Interrupted && W.Waiting[0]->End==71);
    TestEqual(TEXT("Snapshot, repeated F8, late reply and boundary"),W.Waiting[0]->Tail.Num(),4);
    TestEqual(TEXT("Delayed result"),W.Waiting[0]->Tail[2].Name,FName(TEXT("response")));
    S.Now=77; S.Capture(TEXT("F8"));
    TestTrue(TEXT("Manual without anomaly"),S.Pending && S.Pending->FirstEvidence==0);
    TestFalse(TEXT("Previous snapshot never masquerades as current"),S.Pending->Events.ContainsByPredicate(
        [](const FEvent& E){ return E.Snapshot || E.Name == TEXT("MoveIgnored"); }));
    S.Now=84; S.Finish(false);
    TestEqual(TEXT("End clamped"),W.Waiting.Last()->End,82.);
    return true;
}

// Deterministic paired episodes. These are stored in Checks, never mixed with playtest captures.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecorderPair, "RedCoreRecorder.PairedEpisodes", Flags)
bool FRecorderPair::RunTest(const FString&)
{
    FOptions Options;
    FWriter Sink;
    const FString Root = FPaths::ProjectSavedDir()/TEXT("RedCoreRecorder/Checks")/FGuid::NewGuid().ToString(EGuidFormats::Digits);
    for (bool Anomaly : {false,true})
    {
        FSession S;
        S.Init(Options,Sink,nullptr,Root,TEXT("fixture"),TEXT("1.0.0"));
        S.Started = true;
        S.Map = TEXT("Synthetic");
        S.Mode = TEXT("Fixture");
        S.Global.Field(TEXT("MoveIgnored"),1,false,true);
        for (int32 Second=1; Second<=90; ++Second)
        {
            S.Now=Second; S.ActiveTime=Second;
            S.EventsThisFrame=0;
            S.Record(TEXT("clock"),TEXT("WorldSeconds"),TEXT("sample"));
        }
        const uint32 Attempt=S.Record(TEXT("ability"),TEXT("FixtureAction"),TEXT("start"));
        if (Anomaly) S.NoteError(TEXT("ModeLoadFailed"),1);
        else S.Record(TEXT("ability"),TEXT("FixtureAction"),TEXT("ended"),nullptr,false,Attempt);
        TestEqual(TEXT("Only deviation triggers automatically"),!S.Alert.IsNone(),Anomaly);
        S.Capture(Anomaly ? S.Alert : FName(TEXT("F8")));
        if (!TestTrue(TEXT("Capture accepted"),S.Pending.IsValid())) return false;
        S.Snapshot=true;
        S.Global.Field(TEXT("MoveIgnored"),1,true);
        S.Snapshot=false;
        S.Now=92;
        S.Record(TEXT("control"),TEXT("response"),TEXT("late"),nullptr,false,Attempt);
        S.Now=95.3;
        S.Finish(false);
        const auto& Packet=*Sink.Waiting.Last();
        TestTrue(TEXT("Old state retained as key"),Packet.Keys.Num() && Packet.Keys[0].Time==0.);
        TestTrue(TEXT("Unchanged state in snapshot"),Packet.Tail[0].Snapshot && Packet.Tail[0].After==1.);
        TestEqual(TEXT("Full pre-roll"),Packet.Trigger-Packet.Events[0].Time,60.);
        TestEqual(TEXT("Full post-roll"),Packet.Tail.Last().Time-Packet.Trigger,5.);
        TestEqual(TEXT("Only auto has failure evidence"),Packet.FirstEvidence!=0,Anomaly);
    }
    Sink.Pump(true);
    TestEqual(TEXT("All workers finished successfully"),Sink.Failures,uint32(0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecorderStorage, "RedCoreRecorder.Storage", Flags)
bool FRecorderStorage::RunTest(const FString&)
{
    const FString Root = FPaths::ProjectSavedDir()/TEXT("RedCoreRecorder/Checks")/FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FPacket P;
    P.Directory=Root; P.Episode=FGuid::NewGuid().ToString(EGuidFormats::Digits);
    P.Session=TEXT("synthetic"); P.Reason=TEXT("F8"); P.Marker=1;
    FEvent E; E.Kind=TEXT("trigger"); E.Name=TEXT("F8"); E.Seq=1; P.Events.Add(E);
    IFileManager& FS=IFileManager::Get();
    FS.MakeDirectory(*Root,true);
    const FString Bad=Root/TEXT("not-a-directory");
    TestTrue(TEXT("Create controlled file obstacle"),FFileHelper::SaveStringToFile(TEXT("blocked"),*Bad));
    P.Directory=Bad;
    TestFalse(TEXT("Cannot write under regular file"),FWriter::Write(P));
    P.Directory=Root;
    const FString Part=Root/(TEXT("RCR-standalone-")+P.Episode+TEXT(".part"));
    TestTrue(TEXT("Simulate interrupted file"),FFileHelper::SaveStringToFile(TEXT("truncated"),*Part));
    TestTrue(TEXT("Recover and publish"),FWriter::Write(P));
    TestFalse(TEXT("No partial file"),FS.FileExists(*Part));
    TestFalse(TEXT("Cannot overwrite valid episode"),FWriter::Write(P));
    const FString Other = Root/TEXT("other.part");
    TestTrue(TEXT("Unrelated file"),FFileHelper::SaveStringToFile(TEXT("untouched"),*Other));
    const FString Old = Root/(TEXT("RCR-standalone-")+P.Episode+TEXT(".zip"));
    TArray<uint8> Torn;
    Torn.SetNumZeroed(1024*1024);
    TestTrue(TEXT("Simulate previously damaged file"),FFileHelper::SaveArrayToFile(Torn,*Old));
    P.Episode=FGuid::NewGuid().ToString(EGuidFormats::Digits);
    P.DiskMiB=1;
    TestTrue(TEXT("Publish under quota"),FWriter::Write(P));
    TestFalse(TEXT("Evict old file on quota"),FS.FileExists(*Old));
    TestTrue(TEXT("Unrelated file is untouched"),FS.FileExists(*Other));
    return true;
}
}
#endif
