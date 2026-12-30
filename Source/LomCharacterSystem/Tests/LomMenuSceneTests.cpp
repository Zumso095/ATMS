#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Actor/LomMenuSceneDirector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomMenuCursorTravelTest, "Lom.Menu.CursorTravel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomMenuCursorTravelTest::RunTest(const FString& Parameters)
{
    using LomMenuMotion::FPointerPath;
    FPointerPath Path;
    const FVector2D Panel(398., 417.);
    const FVector2D Entry(20., 0.);
    Path.Sample(FVector2D(-50., 80.), Panel);
    Path.Sample(Entry, Panel);
    TestTrue(TEXT("Top edge activates the panel"), Path.IsInside());
    TestEqual(TEXT("Entry never charges motion from outside"), Path.Progress(1.f), 0.f);

    // One pixel at a time through all four gaps, with a pause after each pixel.
    for (int32 Y = 1; Y < 417; ++Y)
    {
        const FVector2D Sample(Entry.X, Y);
        const float Previous = Path.Progress(1.f);
        Path.Sample(Sample, Panel);
        const float Progress = Path.Progress(1.f);
        if (Progress <= Previous || Progress >= 1.f || !FMath::IsNearlyEqual(Progress, Y / 417.f, 1.e-6f)
            || Progress != Path.MechanicProgress(1.f))
        {
            AddError(FString::Printf(TEXT("Unexpected progress %.9f at pixel %d"), Progress, Y));
            return false;
        }
        Path.Sample(Sample, Panel);
        if (Path.Progress(1.f) != Progress)
        {
            AddError(TEXT("A stationary pointer advanced the scene"));
            return false;
        }
    }

    FPointerPath Fast;
    Fast.Sample(Entry, Panel);
    Fast.Sample(FVector2D(Entry.X, 416.), Panel);
    TestEqual(TEXT("Sampling rate does not change distance"), Fast.Progress(1.f), Path.Progress(1.f));
    Path.Sample(FVector2D(Entry.X, 415.), Panel);
    TestEqual(TEXT("Reversal contributes the last pixel"), Path.MechanicProgress(1.f), 1.f);
    TestEqual(TEXT("Full distance is configurable"), Path.Progress(2.f), .5f);
    Path.Sample(Entry, Panel);
    TestEqual(TEXT("No overshoot on a long stroke"), Path.Progress(1.f), 1.f);

    for (const FVector2D Outside : {FVector2D(-1., 0.), FVector2D(0., -1.), FVector2D(398., 0.), FVector2D(0., 417.)})
    {
        Path.Sample(Outside, Panel);
        TestFalse(TEXT("All four exits clear the stroke"), Path.IsInside());
        Path.Sample(FVector2D(397., 416.), Panel);
        TestTrue(TEXT("Bottom right corner is active"), Path.IsInside());
        TestEqual(TEXT("Reentry starts at zero"), Path.Progress(1.f), 0.f);
        Path.Sample(Entry, Panel);
    }

    Path.Reset();
    Path.Sample(Entry, Panel);
    Path.Sample(Entry + FVector2D(3., 4.), Panel);
    Path.Sample(Entry, Panel);
    TestEqual(TEXT("Out and back in one frame counts both diagonals"), Path.Progress(1.f), 10.f / 417.f);
    Path.Sample(Entry * 2., Panel * 2., true);
    TestEqual(TEXT("A layout change cannot move the cast"), Path.Progress(1.f), 10.f / 417.f);
    Path.Sample(Entry * 2. + FVector2D(0., 20.), Panel * 2.);
    TestEqual(TEXT("Same fraction after a DPI change"), Path.Progress(1.f), 20.f / 417.f);

    Path.RebaseMechanic();
    TestEqual(TEXT("Climbing cannot queue another fall"), Path.MechanicProgress(1.f), 0.f);
    TestEqual(TEXT("Seated cast retains progress during climb"), Path.Progress(1.f), 20.f / 417.f);
    Path.Sample(Entry * 2. + FVector2D(0., 21.), Panel * 2.);
    TestEqual(TEXT("First pixel after pickup moves the mechanic"), Path.MechanicProgress(1.f), 1.f / 834.f);
    Path.Sample(Entry, FVector2D::ZeroVector);
    TestFalse(TEXT("Collapsed panel cannot activate the scene"), Path.IsInside());
    TestEqual(TEXT("Collapsed panel clears travel"), Path.Progress(1.f), 0.f);
    FPointerPath Frame;
    const FVector2D Box(400., 400.);
    const FVector2D A(100., 100.);
    const FVector2D B(110., 100.);
    const FVector2D Outside(-1., 100.);
    Frame.Poll(A, Box, false, true);
    Frame.Sample(B, Box);
    Frame.Poll(A, Box, true, false);
    Frame.Poll(B, Box, false, false);
    TestEqual(TEXT("Late controller update cannot charge a Slate event twice"), Frame.Progress(1.f), .025f);

    float Seated = 0.f;
    float Roof = 0.f;
    const auto Tick = [&](bool bRepairing = true) { return Frame.ConsumeTargets(1.f, bRepairing, Seated, Roof); };
    Frame.Sample(FVector2D(390., 100.), Box);
    TestFalse(TEXT("Partial stroke stays on the roof"), Tick());
    TestEqual(TEXT("A pixel updates the target immediately"), Roof, .725f);
    Frame.Sample(Outside, Box);
    Tick();
    TestTrue(TEXT("Exit targets the work poses"), Roof == 0.f && Seated == 0.f);
    // At reentry the two bodies are partway through different returns.
    const float PreviousRoof = .62f;
    const float PreviousSeat = .53f;
    Roof = PreviousRoof;
    Seated = PreviousSeat;
    Frame.Sample(A, Box);
    Tick();
    for (int32 I = 0; I < 120; ++I) Tick();
    TestEqual(TEXT("Reentry holds the interrupted return on the roof"), Roof, PreviousRoof);
    TestEqual(TEXT("Reentry holds the seated cast"), Seated, PreviousSeat);
    Frame.Sample(A + FVector2D(1., 0.), Box);
    Tick();
    TestTrue(TEXT("First pixel on reentry brings everyone closer"), Roof > PreviousRoof && Seated > PreviousSeat);
    Frame.Sample(A + FVector2D(1., 200.), Box);
    Frame.Sample(A + FVector2D(1., 2.), Box);
    TestFalse(TEXT("A fresh stroke of 399 pixels must not trigger early"), Tick());
    Frame.Sample(A + FVector2D(1., 1.), Box);
    Frame.Sample(Outside, Box);
    TestTrue(TEXT("Crossing the threshold then exiting in one frame commits the fall"), Tick());
    TestEqual(TEXT("Final roof pose is the ledge"), Roof, 1.f);
    Frame.Sample(A, Box);
    Frame.Sample(FVector2D(398., 398.), Box);
    TestFalse(TEXT("Travelling during recovery never starts a fall"), Tick(false));
    TestFalse(TEXT("Recovery discards pending distance"), Tick());
    TestEqual(TEXT("Mechanic is back at the tool"), Roof, 0.f);
    TestEqual(TEXT("Others still watched the stroke"), Seated, 1.f);
    Frame.Sample(Outside, Box);
    Frame.Sample(A, Box);
    TestTrue(TEXT("A same-frame exit and reentry is visible to the grounded mechanic"), Frame.HasExited());
    Tick();
    TestFalse(TEXT("Exit is consumed once"), Frame.HasExited());

    // The menu now needs one and a half panel heights. A full height must
    // leave the performer on the roof even after an arbitrarily long pause.
    FPointerPath LongStroke;
    float Lean = 0.f;
    float Approach = 0.f;
    for (int32 Pixel = 0; Pixel <= 600; ++Pixel)
    {
        const int32 X = 50 + FMath::Min(Pixel, 600 - Pixel);
        LongStroke.Sample(FVector2D(X, 200.), Box);
        const bool bFall = LongStroke.ConsumeTargets(1.5f, true, Lean, Approach);
        if (bFall != (Pixel == 600) || !FMath::IsNearlyEqual(Approach, Pixel / 600.f, 1.e-6f) || Lean != Approach)
        {
            AddError(FString::Printf(TEXT("Wrong fall threshold at pixel %d of 600"), Pixel));
            return false;
        }
        if (Pixel == 400)
        {
            TestFalse(TEXT("Waiting at the old threshold cannot trigger a fall"),
                LongStroke.ConsumeTargets(1.5f, true, Lean, Approach));
            TestEqual(TEXT("One panel height gives two thirds of the approach"), Approach, 2.f / 3.f);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomMenuSoftReactionTest, "Lom.Menu.SoftReaction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomMenuSoftReactionTest::RunTest(const FString& Parameters)
{
    using namespace LomMenuMotion;
    // One uninterrupted turn should sample the same cubic at any frame rate.
    for (const float Dt : {.08f, 1.f / 30.f, 1.f / 60.f, 1.f / 120.f})
    {
        FSoftMotion Turn;
        for (int32 I = 1; I * Dt < .45f; ++I)
        {
            const float X = Turn.Update(1.f, .30f, Dt);
            if (!FMath::IsNearlyEqual(X, FMath::SmoothStep(0.f, .30f, I * Dt), 1.e-5f))
            {
                AddError(FString::Printf(TEXT("Inconsistent turn at frame %d, dt %.5f"), I, Dt));
                return false;
            }
        }
        TestEqual(TEXT("Turn comes to rest exactly"), Turn.Value, 1.f);
        FSoftMotion Moving;
        for (int32 Pixel = 1; Pixel <= 120; ++Pixel)
        {
            const float Previous = Moving.Value;
            const float Target = Pixel / 625.f;
            const float Now = Moving.Update(Target, .15f, Dt);
            if (Now <= Previous || Now > Target)
            {
                AddError(FString::Printf(TEXT("Missed or overshot pixel %d, dt %.5f"), Pixel, Dt));
                return false;
            }
        }
        const float Last = Moving.Value;
        TestTrue(TEXT("A moving pose brakes on release"), Moving.Update(0.f, .36f, Dt) < Last);
        TestTrue(TEXT("A release never snaps to idle"), Moving.Value > 0.f);
        TestEqual(TEXT("Returning cannot overshoot"), Moving.Update(0.f, .36f, .4f), 0.f);
    }

    FApproach Motion;
    FPointerPath Path;
    const FVector2D Box(400., 400.);
    const FVector2D A(40., 100.);
    const FVector2D Outside(-1., 100.);
    const auto Tick = [&](bool bRepairing = true) { return Motion.Update(Path, 1.5f, bRepairing, .016f); };
    Path.Sample(A, Box);
    Path.Sample(A + FVector2D(1., 0.), Box);
    for (int32 I = 0; I < 12; ++I) Tick();
    Path.Sample(Outside, Box);
    Tick();
    TestTrue(TEXT("A one-pixel hover also has a soft return"),
        Motion.Seated.Value > 0.f && Motion.Seated.Value < 1.f / 600.f && Motion.Roof.Value > 0.f);
    for (int32 I = 0; I < 30; ++I) Tick();
    Path.Sample(A, Box);
    Path.Sample(A + FVector2D(300., 0.), Box);
    Tick();
    TestTrue(TEXT("A fast stroke starts softly"), Motion.Seated.Value > 0.f && Motion.Seated.Value < .04f
        && Motion.Roof.Value > 0.f && Motion.Roof.Value < .04f);
    for (int32 I = 0; I < 40; ++I) Tick();
    TestTrue(TEXT("Both poses settle at the exact pixel target"), Motion.Seated.Value == .5f && Motion.Roof.Value == .5f);
    Path.Sample(Outside, Box);
    for (int32 I = 0; I < 6; ++I) Tick();
    const float Seat = Motion.Seated.Value;
    const float Roof = Motion.Roof.Value;
    TestTrue(TEXT("Return decelerates at different times"), Seat > 0.f && Seat < Roof && Roof < .5f);
    Path.Sample(A, Box);
    for (int32 I = 0; I < 40; ++I) Tick();
    TestTrue(TEXT("Reentry holds the visible pose"), Motion.Seated.Value == Seat && Motion.Roof.Value == Roof);
    Path.Sample(A + FVector2D(1., 0.), Box);
    Tick();
    TestTrue(TEXT("One pixel reverses the unfinished return"), Motion.Seated.Value > Seat && Motion.Roof.Value > Roof);
    Path.Sample(A + FVector2D(300., 0.), Box);
    Path.Sample(A + FVector2D(1., 0.), Box);
    for (int32 I = 0; I < 50; ++I)
    {
        if (Tick() || Motion.Roof.Value >= 1.f)
        {
            AddError(TEXT("Waiting one pixel short triggered the fall"));
            return false;
        }
    }
    Path.Sample(A, Box);
    TestFalse(TEXT("The last pixel finishes the stride before takeoff"), Tick());
    Path.Sample(Outside, Box);
    bool bFell = false;
    for (int32 I = 0; I < 30 && !bFell; ++I) bFell = Tick();
    TestTrue(TEXT("Leaving during the stride keeps the fall and climb"),
        bFell && Motion.Roof.Value == 1.f && Motion.bReturnRequested);
    for (int32 I = 0; I < 50; ++I) Tick(false);
    TestTrue(TEXT("Recovery clears both poses"), Motion.Seated.Value == 0.f && Motion.Roof.Value == 0.f);
    TestFalse(TEXT("No second fall on pickup"), Tick());

    // At low frame rates an exit and a fresh stroke can share a tick.
    // Only an exit AFTER reaching the ledge should latch the climb.
    for (const bool bExitAfter : {false, true})
    {
        FPointerPath Swipe;
        FApproach Actor;
        Swipe.Sample(A, Box);
        if (!bExitAfter)
        {
            Swipe.Sample(Outside, Box);
            Swipe.Sample(A, Box);
        }
        Swipe.Sample(A + FVector2D(300., 0.), Box);
        Swipe.Sample(A, Box);
        if (bExitAfter)
        {
            Swipe.Sample(Outside, Box);
            Swipe.Sample(A, Box);
        }
        bool bStarted = false;
        for (int32 I = 0; I < 20 && !bStarted; ++I)
        {
            bStarted = Actor.Update(Swipe, 1.5f, true, 1.f / 30.f);
        }
        TestTrue(TEXT("The completed swipe still starts the fall"), bStarted);
        TestEqual(TEXT("Only a completed stroke on exit requests a climb"), Actor.bReturnRequested, bExitAfter);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomMenuFallTest, "Lom.Menu.MechanicFall",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomMenuFallTest::RunTest(const FString& Parameters)
{
    using LomMenuMotion::SampleFall;
    const FVector Start(0., 0., 48.81);
    const FVector Ground(-175., -77., -332.5);
    const FVector Offset(7., -15., 0.);
    const double Duration = FMath::Sqrt(2. * (Start.Z - Ground.Z) / 980.);
    TestTrue(TEXT("Starts at the actual hip position"), SampleFall(Start, Ground, Offset, 0.).Hips.Equals(Start));
    for (const double Dt : {.08, 1. / 30., 1. / 60., 1. / 120.})
    {
        double PreviousZ = Start.Z;
        double Speed = 0.;
        for (int32 I = 1; I * Dt < Duration; ++I)
        {
            const auto Frame = SampleFall(Start, Ground, Offset, I * Dt);
            const double NewSpeed = (PreviousZ - Frame.Hips.Z) / Dt;
            if (NewSpeed <= Speed || Frame.Fraction >= 1.f || Frame.Hips.Z <= Ground.Z)
            {
                AddError(FString::Printf(TEXT("Interrupted descent at %.4f s (step %.4f s)"), I * Dt, Dt));
                return false;
            }
            Speed = NewSpeed;
            PreviousZ = Frame.Hips.Z;
        }
    }
    const auto Landing = SampleFall(Start, Ground, Offset, Duration);
    TestEqual(TEXT("Contact occurs at the expected time"), Landing.Fraction, 1.f);
    TestTrue(TEXT("The hips reach the dust position"), Landing.Hips.Equals(Ground));
    TestTrue(TEXT("A late frame cannot overshoot the ground"), SampleFall(Start, Ground, Offset, Duration + .08).Hips.Equals(Ground));
    return true;
}
#endif
