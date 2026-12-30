#include "Actor/LomMenuSceneDirector.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "NiagaraComponent.h"

namespace
{
float ActionEase(float T)
{
    return FMath::SmoothStep(0.f, 1.f, T);
}

void BlendMechanicPose(TArray<FTransform>& Pose, const TArray<FTransform>& From, float Alpha)
{
    if (Alpha >= 1.f || From.Num() != Pose.Num()) return;
    for (int32 I = 0; I < Pose.Num(); ++I)
    {
        Pose[I].BlendWith(From[I], 1.f - Alpha);
    }
}

// Measurements in SM_Menu_Ladder space. The end of the roof is shallower
// than the upper run. The same two slopes support the feet and the tool.
constexpr double FirstRung = 16.;
constexpr double RungPitch = 29.5;
constexpr double RungHalfDepth = 3.35;
constexpr double HipOffset = -55.;
constexpr double Lip = 5.;
constexpr double Seam = 63.2;

FVector RoofPoint(const FTransform& Frame, double X, double Y)
{
    const double Z = 275.2 + .447 * (Y - Lip) + .106 * FMath::Max(0., Y - Seam);
    return Frame.TransformPosition(FVector(X, Y, Z));
}

FVector RoofUp(const FTransform& Frame, double Y)
{
    const FVector Along = (RoofPoint(Frame, 0., Y+8.) - RoofPoint(Frame, 0., Y-8.)).GetSafeNormal();
    return FVector::CrossProduct(Frame.GetUnitAxis(EAxis::X), Along).GetSafeNormal();
}

FQuat FaceAlong(const FVector& Forward, const FVector& Normal = FVector::UpVector)
{
    return FRotationMatrix::MakeFromZY(Normal, Forward).ToQuat();
}

// The last knuckle is a few centimetres above the fingertip. Rotate the
// wrist about its contact point before the hand takes the weight of the torso.
void PropOnHands(FLomMenuPerformer& Member, double Floor)
{
    using namespace LomMenuMotion;
    for (const bool bLeft : {true, false})
    {
        const FName Hand = bLeft ? TEXT("hand_l") : TEXT("hand_r");
        const int32 Wrist = Member.Mesh->GetBoneIndex(Hand);
        if (Wrist == INDEX_NONE) continue;
        const FVector Origin = MenuWorld(Member, Wrist).GetLocation();
        const double Clearance = Origin.Z - Floor;
        if (Clearance > 28.) continue;
        FVector Lowest = Origin;
        for (const FName Finger : { FName(bLeft ? TEXT("index_03_l") : TEXT("index_03_r")),
                                    FName(bLeft ? TEXT("middle_03_l") : TEXT("middle_03_r")),
                                    FName(bLeft ? TEXT("ring_03_l") : TEXT("ring_03_r")) })
        {
            const int32 Tip = Member.Mesh->GetBoneIndex(Finger);
            if (Tip == INDEX_NONE) continue;
            const FVector Point = MenuWorld(Member, Tip).GetLocation();
            if (Point.Z < Lowest.Z) Lowest = Point;
        }
        const auto KeepAbove = [&](FName Bone, const FVector& Pivot, const FVector& Tip, double Pad)
        {
            const FVector Ray = Tip - Pivot;
            if (Tip.Z >= Floor + Pad || Ray.IsNearlyZero()) return;
            const double Height = FMath::Clamp(Floor + Pad - Pivot.Z, -Ray.Size(), Ray.Size());
            FVector Goal = Ray.GetSafeNormal2D() * FMath::Sqrt(FMath::Max(0., Ray.SizeSquared() - Height*Height));
            Goal.Z = Height;
            if (!Goal.IsNearlyZero()) RotateWorld(Member, Bone, FQuat::FindBetweenVectors(Ray, Goal));
        };
        KeepAbove(Hand, Origin, Lowest, 3.6);

        // The short opposing thumb sits below the line of the long fingers.
        const FName Thumb = bLeft ? TEXT("thumb_01_l") : TEXT("thumb_01_r");
        const int32 Base = Member.Mesh->GetBoneIndex(Thumb);
        const int32 End = Member.Mesh->GetBoneIndex(bLeft ? TEXT("thumb_03_l") : TEXT("thumb_03_r"));
        if (Base != INDEX_NONE && End != INDEX_NONE)
        {
            KeepAbove(Thumb, MenuWorld(Member, Base).GetLocation(), MenuWorld(Member, End).GetLocation(), 3.1);
        }
    }
}

// Correct penetration during the compressed rise. Keep the free foot's
// original lift, and preserve the roll of the ankle as the heel comes up.
void ClearYard(FLomMenuPerformer& Member, double Floor)
{
    using namespace LomMenuMotion;
    for (const bool bLeft : {true, false})
    {
        const FName Foot = bLeft ? TEXT("foot_l") : TEXT("foot_r");
        const int32 Ankle = Member.Mesh->GetBoneIndex(Foot);
        const int32 Ball = Member.Mesh->GetBoneIndex(bLeft ? TEXT("ball_l") : TEXT("ball_r"));
        if (Ankle == INDEX_NONE || Ball == INDEX_NONE) continue;
        FTransform Heel = MenuWorld(Member, Ankle);
        const double ToeHeight = MenuWorld(Member, Ball).GetLocation().Z;
        const double Lift = Floor - FMath::Min(Heel.GetLocation().Z - 7.6, ToeHeight - 3.1);
        if (Lift <= 0.) continue;
        Heel.AddToTranslation(FVector::UpVector * Lift);
        KeepGrip(Member, Foot, Heel);
    }
}

// Keep the torso pitched into the roof during the climb out. Correct only the
// missing angle, since the incoming pose can already be folded over the rails.
void LeanUphill(FLomMenuPerformer& Member, const FTransform& Frame, double Degrees, float Weight)
{
    using namespace LomMenuMotion;
    if (Weight < .001f) return;
    const int32 Base = Member.Mesh->GetBoneIndex(TEXT("spine_01"));
    const int32 Chest = Member.Mesh->GetBoneIndex(TEXT("spine_05"));
    if (Base == INDEX_NONE || Chest == INDEX_NONE) return;
    const FVector Spine = MenuWorld(Member, Chest).GetLocation() - MenuWorld(Member, Base).GetLocation();
    const FVector Uphill = Frame.GetUnitAxis(EAxis::Y).GetSafeNormal2D();
    const double Pitch = FMath::Atan2(FVector::DotProduct(Spine, Uphill), Spine.Z);
    const double Fold = FMath::Min(0., Pitch - FMath::DegreesToRadians(Degrees)) * Weight;
    const FVector Side = Frame.GetUnitAxis(EAxis::X);
    RotateWorld(Member, TEXT("spine_01"), FQuat(Side, .65 * Fold));
    RotateWorld(Member, TEXT("spine_03"), FQuat(Side, .35 * Fold));
}

// On the last two steps the climb clip expects more rungs overhead.
// Transfer each palm to the corresponding rail, then let go for the vault.
void CatchRails(FLomMenuPerformer& Member, const FTransform& Frame, float Support = -1.f)
{
    using namespace LomMenuMotion;
    for (const bool bLeft : {true, false})
    {
        const FName Hand = bLeft ? TEXT("hand_l") : TEXT("hand_r");
        const int32 Wrist = Member.Mesh->GetBoneIndex(Hand);
        if (Wrist == INDEX_NONE) continue;
        FTransform Grip = MenuWorld(Member, Wrist);
        const FVector Current = Frame.InverseTransformPosition(Grip.GetLocation());
        const float Hold = Support < 0.f ? ActionEase((Current.Z-278.)/29.) : Support;
        if (Hold < .001f) continue;
        const FVector Rail(bLeft ? 27.5 : -27.5, -4., 292.);
        Grip.SetLocation(Frame.TransformPosition(FMath::Lerp(Current, Rail, double(Hold))));
        KeepGrip(Member, Hand, Grip);
    }
}

void FitBoots(FLomMenuPerformer& Member, const FTransform& Frame, float Weight, bool bOnLadder)
{
    using namespace LomMenuMotion;
    if (Weight < .001f) return;
    for (const bool bLeft : {true, false})
    {
        const FName AnkleName = bLeft ? TEXT("foot_l") : TEXT("foot_r");
        const int32 AnkleIndex = Member.Mesh->GetBoneIndex(AnkleName);
        const int32 BallIndex = Member.Mesh->GetBoneIndex(bLeft ? TEXT("ball_l") : TEXT("ball_r"));
        if (AnkleIndex == INDEX_NONE || BallIndex == INDEX_NONE) continue;
        FTransform Ankle = MenuWorld(Member, AnkleIndex);
        const FVector Heel = Ankle.GetLocation();
        const FVector Ball = MenuWorld(Member, BallIndex).GetLocation();
        const FVector LocalBall = Frame.InverseTransformPosition(Ball);
        const double Scale = Member.Origin.GetScale3D().Z;
        if (bOnLadder)
        {
            // The ball of the foot travels away from the rung on the free
            // half of each step. Lock only the planted half, never the swing.
            const int32 Rung = FMath::RoundToInt((LocalBall.Z-FirstRung-RungHalfDepth) / RungPitch);
            if (Rung < 0 || Rung > 9) continue;
            const double TargetZ = FirstRung + RungPitch * Rung + RungHalfDepth + 3. * Scale / Frame.GetScale3D().Z;
            const double Gap = TargetZ - LocalBall.Z;
            const float Contact = ActionEase((11. - FMath::Abs(LocalBall.Y)) / 7.)
                * ActionEase((12. - FMath::Abs(Gap)) / 4.);
            if (Contact < .001f) continue;
            Ankle.AddToTranslation(Frame.TransformVector(FVector(0., 0., Gap * Weight * Contact)));
        }
        else
        {
            const FVector LocalHeel = Frame.InverseTransformPosition(Heel);
            const FVector Normal = RoofUp(Frame, LocalHeel.Y);
            const double HeelGap = FVector::DotProduct(Heel - RoofPoint(Frame, LocalHeel.X, LocalHeel.Y), Normal) - 8. * Scale;
            const double BallGap = FVector::DotProduct(Ball - RoofPoint(Frame, LocalBall.X, LocalBall.Y), Normal) - 3. * Scale;
            const double Gap = FMath::Min(HeelGap, BallGap);
            // The walking clip provides the lift. Don't pull the passing foot
            // onto the ground or change its toe roll.
            const float Contact = ActionEase((4. - Gap) / 3.);
            if (Contact < .001f) continue;
            Ankle.AddToTranslation(Normal * (FMath::Clamp(-Gap, -3., 19.) * Weight * Contact));
        }
        KeepGrip(Member, AnkleName, Ankle);
    }
}
}

LomMenuMotion::FFallSample LomMenuMotion::SampleFall(const FVector& Start, const FVector& Ground,
                                                      const FVector& SideOffset, double Seconds)
{
    // One ballistic descent from the lip to contact. Changing the pose must
    // never reset the clock, the vertical speed or the centre of rotation.
    constexpr double Gravity = 980.; // cm/s^2
    const double Height = Start.Z - Ground.Z;
    if (Height <= 0.) return {Ground, 1.f};
    const double Duration = FMath::Sqrt(2. * Height / Gravity);
    const double Time = FMath::Max(0., Seconds);
    if (Time >= Duration) return {Ground, 1.f};

    const double T = Time / Duration;
    // Ease the sideways slip off the roof while the legs swing past the torso.
    const double Slip = T * (1. - FMath::Square(FMath::Max(0., 1. - T / .16)));
    FVector Hips = FMath::Lerp(Start, Ground, Slip) + SideOffset * FMath::Square(FMath::Sin(UE_DOUBLE_PI * T));
    Hips.Z = Start.Z - .5 * Gravity * Time * Time;
    return {Hips, static_cast<float>(T)};
}

void ALomMenuSceneDirector::PrepareMechanic()
{
    if (!IsValid(Ladder) || !CastMembers.IsValidIndex(3)) return;
    const USkeletalMeshComponent* Mesh = CastMembers[3].Mesh;
    const FTransform Frame = Ladder->GetActorTransform();
    LandingPoint = Frame.TransformPosition(FVector(39., -107., 0.));
    LandingPoint.Z = Frame.GetLocation().Z + 1.;
    // The face variant has its own USkeleton. Never assign a gameplay
    // animation instance to it, and never assume the same bone indices.
    for (const UAnimSequence* Sequence : {RoofWalk.Get(), LadderClimb.Get(), LadderLand.Get(), Jump.Get()})
    {
        if (!IsValid(Sequence) || !Sequence->GetSkeleton()) continue;
        const FReferenceSkeleton& Skeleton = Sequence->GetSkeleton()->GetReferenceSkeleton();
        TArray<int32>& Indices = BoneMap.FindOrAdd(Sequence);
        Indices.Reset(Mesh->GetNumBones());
        for (int32 I = 0; I < Mesh->GetNumBones(); ++I)
        {
            Indices.Add(Skeleton.FindBoneIndex(Mesh->GetBoneName(I)));
        }
    }
    auto& Member = CastMembers[3];
    if (IsValid(Member.Pose) && BoneMap.Contains(LadderClimb.Get()) && BoneMap.Contains(LadderLand.Get())
        && BoneMap.Contains(RoofWalk.Get()) && BoneMap.Contains(Jump.Get()))
    {
        // Fixed endpoints allow the cursor to seek directly to any pose.
        Member.Pose->LocalPose = Member.Rest;
        PlayPose(Member, Jump, .75f);
        ToolLowerPose = Member.Pose->LocalPose;
        Member.Pose->LocalPose = Member.Rest;
        PlayPose(Member, LadderLand, .40f);
        LedgePose = Member.Pose->LocalPose;
        Member.Pose->LocalPose = Member.Rest;
    }
}

void ALomMenuSceneDirector::PlayPose(FLomMenuPerformer& Member, UAnimSequence* Sequence, float Phase)
{
    const TArray<int32>* Indices = BoneMap.Find(Sequence);
    if (!Indices || !IsValid(Sequence)) return;
    const double Seconds = FMath::Clamp(Phase, 0.f, 1.f) * Sequence->GetPlayLength();
    const FAnimExtractContext Context(Seconds);
    auto& Pose = Member.Pose->LocalPose;
    for (int32 I = 0; I < Indices->Num(); ++I)
    {
        const int32 Bone = (*Indices)[I];
        if (Bone != INDEX_NONE)
        {
            Sequence->GetBoneTransform(Pose[I], FSkeletonPoseBoneIndex(Bone), Context, false);
        }
    }
}

void ALomMenuSceneDirector::SetWelding(bool bOn)
{
    if (bOn == bWelding) return;
    for (AActor* Effect : Sparks)
    {
        if (!IsValid(Effect)) continue;
        Effect->SetActorHiddenInGame(!bOn);
        if (UNiagaraComponent* FX = Effect->FindComponentByClass<UNiagaraComponent>())
        {
            if (bOn) FX->Activate(true);
            else FX->DeactivateImmediate();
        }
    }
    bWelding = bOn;
}

void ALomMenuSceneDirector::BeginAction(EAction Next, FLomMenuPerformer& Member)
{
    if (Next == EAction::Impact) DustAge = 0.f;
    if (Next == EAction::Repair)
    {
        Member.Actor->SetActorTransform(Member.Origin);
        Member.Pose->LocalPose = Member.Rest;
        Member.Clock = 0.f;
        GazeWeight = 1.f;
        Flinch = 0.f;
        Startle = 0.f;
        for (AActor* Tool : Welder)
        {
            if (IsValid(Tool))
            {
                if (const FTransform* Home = Origins.Find(Tool)) Tool->SetActorTransform(*Home);
            }
        }
    }
    // Snapshot before procedural gaze. The latter is evaluated once per
    // frame after motion, including when a hover ends during a transition.
    DepartureHip = LomMenuMotion::MenuWorld(Member, Member.Mesh->GetBoneIndex(TEXT("pelvis"))).GetLocation();
    Departure = Member.Actor->GetActorTransform();
    DeparturePose = Member.Pose->LocalPose;
    Action = Next;
    Elapsed = 0.f;
}

void ALomMenuSceneDirector::PlaceWelder(FLomMenuPerformer& Member, const FTransform& Frame,
                                       float Lift, float Grip, bool bPickingUp)
{
    using namespace LomMenuMotion;
    const FVector Inward = Frame.GetUnitAxis(EAxis::Y).GetSafeNormal2D();
    const FVector Normal = RoofUp(Frame, 75.);
    const FQuat Flat = FaceAlong(Inward, Normal) *
        FaceAlong(FVector::RightVector, FVector(1., .31, -.56).GetSafeNormal()).Inverse();
    for (int32 I = 0; I < Welder.Num(); ++I)
    {
        AActor* Item = Welder[I];
        const FTransform* Rest = Origins.Find(Item);
        if (!IsValid(Item) || !Rest) continue;
        // Perform has just reconstructed the held transform from the frozen
        // repair pose. Pickup, after the climb, returns to the original grips.
        const FTransform Held = bPickingUp ? *Rest : Item->GetActorTransform();
        const FTransform Parked(Flat, RoofPoint(Frame, 178., 75.) + 4.1 * Normal, Rest->GetScale3D());
        FTransform Tool;
        Tool.Blend(Parked, Held, Lift);
        Tool.AddToTranslation(FVector::UpVector * (6. * FMath::Sin(PI * Lift)));
        Item->SetActorTransform(Tool);
        if (I != 0 || Grip <= 0.f) continue;
        // Reach from the torso instead of straightening the arms past their
        // limit. The repair idle can leave the alien a step away from home.
        const int32 Base = Member.Mesh->GetBoneIndex(TEXT("spine_01"));
        const int32 Chest = Member.Mesh->GetBoneIndex(TEXT("spine_05"));
        if (Base != INDEX_NONE && Chest != INDEX_NONE)
        {
            const FVector Pivot = MenuWorld(Member, Base).GetLocation();
            const FVector Spine = (MenuWorld(Member, Chest).GetLocation() - Pivot).GetSafeNormal();
            const FVector Reach = (Tool.GetLocation() - Pivot).GetSafeNormal();
            const FVector Axis = FVector::CrossProduct(Spine, Reach).GetSafeNormal();
            if (!Axis.IsNearlyZero())
            {
                const double Angle = FMath::Min(FMath::Acos(FVector::DotProduct(Spine, Reach)), FMath::DegreesToRadians(46.));
                const double Fold = Angle * ActionEase((1.f - Lift) / .92f) * Grip;
                RotateWorld(Member, TEXT("spine_01"), FQuat(Axis, .65 * Fold));
                RotateWorld(Member, TEXT("spine_03"), FQuat(Axis, .35 * Fold));
            }
        }
        // Free the supporting palm before the torch rolls onto its side.
        // The hand on the handle stays with it until it touches the roof.
        for (const bool bLeft : {true, false})
        {
            const FName Hand = bLeft ? TEXT("hand_l") : TEXT("hand_r");
            const int32 Bone = Member.Mesh->GetBoneIndex(Hand);
            if (!Member.WorldRest.IsValidIndex(Bone)) continue;
            const float Hold = bLeft ? Grip * ActionEase((Lift - .24f) / .38f) : Grip;
            if (Hold <= 0.f) continue;
            FTransform Target = Member.WorldRest[Bone].GetRelativeTransform(*Rest) * Tool;
            if (!bLeft) Target.AddToTranslation(Normal * (5. * ActionEase(1.f - Lift)));
            FTransform Goal = MenuWorld(Member, Bone);
            Goal.BlendWith(Target, Hold);
            KeepGrip(Member, Hand, Goal);
        }
    }
}

void ALomMenuSceneDirector::PoseApproach(FLomMenuPerformer& Member, float Amount)
{
    if (!IsValid(Ladder) || ToolLowerPose.IsEmpty() || LedgePose.IsEmpty()) return;
    const FTransform Start = Member.Actor->GetActorTransform();
    const FTransform Frame = Ladder->GetActorTransform();
    const FVector Side = Frame.GetUnitAxis(EAxis::X);
    const FVector Inward = Frame.GetUnitAxis(EAxis::Y).GetSafeNormal2D();
    const FVector Edge = RoofPoint(Frame, 103., 21.);
    const FVector Path = Edge - Start.GetLocation();
    const FVector Position = Start.GetLocation() + Amount * Path;
    const FVector Normal = RoofUp(Frame, Frame.InverseTransformPosition(Position).Y);

    // The smoothed path drives the root and all gestures together. Both
    // a fast swipe and a slow approach end at the same takeoff pose.
    const float Bend = ActionEase(Amount / .16f);
    const float Stride = ActionEase((Amount - .15f) / .28f);
    const float Peer = ActionEase((Amount - .73f) / .27f);
    FQuat Body = FQuat::Slerp(Start.GetRotation(), FaceAlong(Side, Normal), Bend);
    Body = FQuat::Slerp(Body, FaceAlong(Path.GetSafeNormal2D(UE_SMALL_NUMBER, Side), Normal), Stride);
    Body = FQuat::Slerp(Body, FaceAlong(.42 * Side - Inward, Normal), Peer);
    Member.Actor->SetActorTransform(FTransform(Body, Position, Start.GetScale3D()));

    auto& Pose = Member.Pose->LocalPose;
    BlendMechanicPose(Pose, ToolLowerPose, 1.f - Bend);
    if (Stride > 0.f)
    {
        if (Stride < 1.f) DeparturePose = Pose;
        const float Travel = static_cast<float>(Path.Size()) * Amount;
        PlayPose(Member, RoofWalk, FMath::Fmod(.22f + Travel / 179.f, 1.f));
        if (Stride < 1.f) BlendMechanicPose(Pose, DeparturePose, Stride);
    }
    BlendMechanicPose(Pose, LedgePose, 1.f - Peer);
    // A user can hold the crouch indefinitely. Establish support before the
    // knees bend much, but leave the lifted leg free during the stride.
    FitBoots(Member, Frame, ActionEase(Amount / .02f), false);
    PlaceWelder(Member, Frame, 1.f - Bend, 1.f - ActionEase((Amount - .16f) / .075f), false);
    if (bStartFall) BeginAction(EAction::Stumble, Member);
}

void ALomMenuSceneDirector::MoveMechanic(FLomMenuPerformer& Member, float Delta)
{
    using namespace LomMenuMotion;
    if (!IsValid(Ladder))
    {
        BeginAction(EAction::Repair, Member);
        return;
    }
    const FTransform Frame = Ladder->GetActorTransform();
    const FVector Side = Frame.GetUnitAxis(EAxis::X);
    const FVector Inward = Frame.GetUnitAxis(EAxis::Y).GetSafeNormal2D();
    const FVector Up = FVector::UpVector;
    const FVector Home = Member.Origin.GetLocation();
    const FVector Start = Departure.GetLocation();
    const FQuat Watching = FaceAlong(.42 * Side - Inward);
    const FQuat TowardTool = FaceAlong(Side, RoofUp(Frame, 75.));
    auto& Pose = Member.Pose->LocalPose;
    Elapsed += Delta;
    Flinch = 0.f;
    Startle = 0.f;
    GazeWeight = 1.f;
    const auto Progress = [this](float Duration) { return FMath::Min(1.f, Elapsed / Duration); };
    const auto Place = [&](FVector Position, FQuat Orientation, float TurnTime, float BlendTime)
    {
        const FQuat Rotation = FQuat::Slerp(Departure.GetRotation(), Orientation, ActionEase(Progress(TurnTime)));
        Member.Actor->SetActorTransform(FTransform(Rotation, Position, Member.Origin.GetScale3D()));
        BlendMechanicPose(Pose, DeparturePose, ActionEase(Progress(BlendTime)));
    };
    const auto Windmill = [&](float Phase, float Strength)
    {
        const FVector Axis = Member.Actor->GetActorRightVector();
        const double Swing = FMath::Sin(2.f * PI * Phase);
        RotateWorld(Member, TEXT("upperarm_l"), FQuat(Axis, Strength * (-.26 - .51 * Swing)));
        RotateWorld(Member, TEXT("upperarm_r"), FQuat(Axis, Strength * (.26 - .51 * Swing)));
    };
    // Each rotation here is about the hips. Rotating the actor around its
    // feet would whip the head through the roof and the feet through the yard.
    const FVector Across = Watching.GetAxisX();
    const FVector Front = Watching.GetAxisY();
    const int32 Pelvis = Member.Mesh->GetBoneIndex(TEXT("pelvis"));
    const auto SetHips = [&](const FVector& Hips, const FQuat& Rotation)
    {
        const FTransform Current = Member.Actor->GetActorTransform();
        const FVector InActor = Current.InverseTransformPosition(MenuWorld(Member, Pelvis).GetLocation());
        FTransform Body(Rotation, Hips, Member.Origin.GetScale3D());
        Body.AddToTranslation(-Body.TransformVector(InActor));
        Member.Actor->SetActorTransform(Body);
    };
    const auto Tilt = [&](double Back, double Roll)
    {
        return Watching * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(Back))
            * FQuat(FVector::RightVector, FMath::DegreesToRadians(-Roll));
    };
    const auto AtGround = [&](double X, double Y, double Z)
    {
        return LandingPoint + Across * X + Front * Y + Up * Z;
    };
    // Finish the flight with one knee still up. The far arm and lower leg
    // arrive late, then the heel rebounds once. Plant the hands for the sit-up.
    const auto SettleLimbs = [&](float Weight, float Kick, float Sit, float Bounce)
    {
        if (Weight < .001f) return;
        const auto Reach = [&](FName Bone, FVector Goal, float Strength, bool bFoot)
        {
            const int32 I = Member.Mesh->GetBoneIndex(Bone);
            if (!Pose.IsValidIndex(I)) return;
            FTransform Contact = MenuWorld(Member, I);
            Contact.SetLocation(FMath::Lerp(Contact.GetLocation(), Goal, double(Weight * Strength)));
            if (bFoot)
            {
                const FQuat RestFoot = Member.Origin.GetRotation().Inverse() * Member.WorldRest[I].GetRotation();
                const FQuat Sole = FQuat(Across, .83 + .55 * Kick) * Watching * RestFoot;
                Contact.SetRotation(FQuat::Slerp(Contact.GetRotation(), Sole, Weight * Strength));
            }
            KeepGrip(Member, Bone, Contact);
        };
        const double Lift = 8. + Bounce;
        Reach(TEXT("foot_l"), AtGround(42. + 3.*Sit, 50. - 22.*Kick, Lift + 56.*Kick), 1.f, true);
        Reach(TEXT("foot_r"), AtGround(17. - 16.*Sit, 62. - 24.*Kick, Lift + 22.*Kick), 1.f, true);
        Reach(TEXT("hand_l"), AtGround(43., -32. + 19.*Sit, 8.5 + 25.*Kick + Bounce), 1.f, false);
        Reach(TEXT("hand_r"), AtGround(-23., -21. + 38.*Sit, 9. + 13.*Kick + Bounce), 1.f, false);
        PropOnHands(Member, LandingPoint.Z);
    };
    switch (Action)
    {
    case EAction::PickUp:
    {
        const float T = Progress(.52f);
        const float Lift = ActionEase((T - .34f) / .66f);
        Pose = ToolLowerPose;
        BlendMechanicPose(Pose, Member.Rest, 1.f - Lift);
        const FQuat Body = FQuat::Slerp(TowardTool, Member.Origin.GetRotation(), Lift);
        Place(FMath::Lerp(Start, Home, ActionEase(T)), Body, .19f, .18f);
        FitBoots(Member, Frame, 1.f - Lift, false);
        PlaceWelder(Member, Frame, Lift, ActionEase((T - .12f) / .24f), true);
        GazeWeight = .32f * ActionEase(T / .34f) + .68f * Lift;
        if (T >= 1.f) BeginAction(EAction::Repair, Member);
        break;
    }
    case EAction::WalkHome:
    {
        const FVector Path = Home - Start;
        const float Distance = static_cast<float>(Path.Size());
        const float T = Progress(FMath::Max(.32f, Distance / 205.f));
        const float Travel = T*T*(2.f-T);
        const float Phase = FMath::Fmod(.22f + Distance * Travel / 179.f, 1.f);
        PlayPose(Member, RoofWalk, Phase);
        const FVector Position = FMath::Lerp(Start, Home, Travel);
        const FVector Local = Frame.InverseTransformPosition(Position);
        const FVector Normal = RoofUp(Frame, Local.Y);
        const FQuat Facing = FaceAlong(Path.GetSafeNormal2D(UE_SMALL_NUMBER, Side), Normal);
        const FQuat Rotation = FQuat::Slerp(Facing, TowardTool, ActionEase((T-.72f)/.28f));
        Place(Position, Rotation, .19f, .20f);
        FitBoots(Member, Frame, 1.f, false);
        LeanUphill(Member, Frame, 15., 1.f-ActionEase((Local.X-55.)/53.));
        GazeWeight = 0.f;
        if (T >= 1.f) BeginAction(EAction::PickUp, Member);
        break;
    }
    case EAction::Stumble:
    case EAction::Drop:
    {
        // Stumble and Drop share the takeoff snapshot. Only the gesture
        // changes at the transition, so the hips keep accelerating.
        const FFallSample Fall = SampleFall(DepartureHip, AtGround(21., 0., 11.5), 15. * Side - 7. * Inward, Elapsed);
        constexpr float MissedStep = .35f;
        const float Miss = FMath::Min(Fall.Fraction / MissedStep, 1.f);
        const float T = FMath::Max(0.f, (Fall.Fraction - MissedStep) / (1.f - MissedStep));
        if (T > 0.f) Action = EAction::Drop;

        const float Tip = ActionEase(T);
        const float Loose = FMath::Sin(PI*T);
        const float ReachFloor = ActionEase((T-.59f)/.41f);
        const float Flail = ActionEase(Miss/.30f);
        const float Unwind = 1.f - ActionEase(T/.28f);
        PlayPose(Member, LadderLand, .24f * (1.f - ActionEase((Miss-.49f)/.30f)) + .06f*Tip);
        BlendMechanicPose(Pose, DeparturePose, ActionEase(Miss/.38f));
        const double Back = 75.*Tip + 17.*Loose*Loose;
        const double Roll = 38.*Tip + 47.*Loose*FMath::Sin(PI*(T-.06));
        SetHips(Fall.Hips, FQuat::Slerp(Departure.GetRotation(), Tilt(Back, Roll), ActionEase(Miss/.45f)));

        // The leading foot misses, the rear foot kicks and the arms flail.
        // Fade those reactions into the tumble without holding a pose in midair.
        if (Unwind > 0.f)
        {
            const float Kick = ActionEase((Miss-.2f)/.62f) * Unwind;
            Windmill(Miss, Flail * Unwind);
            RotateWorld(Member, TEXT("thigh_l"), FQuat(Across, -.71*Kick));
            RotateWorld(Member, TEXT("calf_l"), FQuat(Across, .46*Kick));
            RotateWorld(Member, TEXT("thigh_r"), FQuat(Across, -.36*Flail*Unwind*FMath::Sin(3.*PI*Miss)));
            RotateWorld(Member, TEXT("spine_02"), FQuat(Front, .24*Unwind*FMath::Sin(PI*Miss)));
        }
        if (T > 0.f)
        {
            RotateWorld(Member, TEXT("spine_03"), FQuat(Front, .28*Loose));
            RotateWorld(Member, TEXT("neck_01"), FQuat(Front, .42*Loose));
            for (const bool bLeft : {true,false})
            {
                const double Sign = bLeft ? 1. : -1.;
                const double Wave = FMath::Sin(PI*(T*2.35 + (bLeft ? .1 : .91)));
                const double Lag = FMath::Sin(PI*(T*2.35 + (bLeft ? -.32 : .49)));
                RotateWorld(Member, bLeft ? TEXT("upperarm_l") : TEXT("upperarm_r"), FQuat(Front, Loose*(.84*Wave-.24*Sign)));
                RotateWorld(Member, bLeft ? TEXT("lowerarm_l") : TEXT("lowerarm_r"), FQuat(Front, Loose*Lag*.64));
                RotateWorld(Member, bLeft ? TEXT("hand_l") : TEXT("hand_r"), FQuat(Across, .84*Lag*Loose));
                RotateWorld(Member, bLeft ? TEXT("thigh_l") : TEXT("thigh_r"), FQuat(Across, Loose*(-.54+.62*Wave)));
                RotateWorld(Member, bLeft ? TEXT("calf_l") : TEXT("calf_r"), FQuat(Across, Loose*(.64+.48*Lag)));
            }
            SettleLimbs(ReachFloor, 1.f, 0.f, 0.f);
        }
        Startle = Flail;
        GazeWeight = 1.f - .8f*ActionEase(T/.85f);
        Flinch = ActionEase((T-.88f)/.12f);
        if (Fall.Fraction >= 1.f) BeginAction(EAction::Impact, Member);
        break;
    }
    case EAction::Impact:
    {
        const float T = Progress(.93f);
        const float Sit = ActionEase((T-.39f)/.57f);
        const float Kick = 1.f-ActionEase((T-.14f)/.34f) + .25f*FMath::Sin(PI*ActionEase((T-.48f)/.23f));
        const float Bounce = 13.f*FMath::Sin(PI*FMath::Clamp(T/.36f,0.f,1.f));
        const float Wobble = FMath::Sin(4.f*PI*T) * (1.f-T);
        PlayPose(Member, LadderLand, .06f+.81f*Sit);
        const FQuat Body = Tilt(75. - 49.*Sit + 8.*Wobble, 38. - 21.*Sit - 9.*Wobble);
        SetHips(AtGround(21. - 6.*Sit, 0., 11.5 + 2.5*Sit + Bounce), Body);
        RotateWorld(Member, TEXT("spine_02"), FQuat(Across, -.21*Sit));
        SettleLimbs(1.f, Kick, Sit, Bounce*.63f);
        Startle = 1.f - .63f*Sit;
        Flinch = 1.f - ActionEase((T-.13f)/.17f);
        GazeWeight = .20f + .80f*ActionEase((T-.09f)/.33f);
        if (T >= 1.f) BeginAction(Approach.bReturnRequested ? EAction::SpringUp : EAction::Stare, Member);
        break;
    }
    case EAction::Stare:
    {
        // Stay sitting in the dust. Only the eyes and head resume tracking.
        PlayPose(Member, LadderLand, .87f+.027f*FMath::Sin(Elapsed*3.1f));
        SetHips(AtGround(15., 0., 14.), Tilt(26.,17.));
        RotateWorld(Member, TEXT("spine_02"), FQuat(Across, -.21));
        SettleLimbs(1.f, 0.f, 1.f, 0.f);
        Startle = .37f;
        if (Approach.bReturnRequested) BeginAction(EAction::SpringUp, Member);
        break;
    }
    case EAction::SpringUp:
    {
        const float T = Progress(.47f);
        const float Stand = ActionEase((T-.10f)/.90f);
        PlayPose(Member, Jump, .75f+.25f*Stand);
        BlendMechanicPose(Pose, DeparturePose, ActionEase(T/.62f));
        const FQuat TurnUp = FQuat::Slerp(Departure.GetRotation(), Watching, ActionEase(T/.84f));
        const FVector LocalHip = Member.Actor->GetActorTransform().InverseTransformPosition(MenuWorld(Member, Pelvis).GetLocation());
        const FVector EndHip = LandingPoint + Watching.RotateVector(Member.Origin.GetScale3D()*LocalHip);
        FVector Hip = FMath::Lerp(DepartureHip, EndHip, Stand);
        Hip.Z += 15.*FMath::Sin(PI*Stand);
        SetHips(Hip, TurnUp);
        ClearYard(Member, LandingPoint.Z);
        PropOnHands(Member, LandingPoint.Z);
        Startle = .37f * (1.f-Stand);
        GazeWeight = 1.f-ActionEase(T/.55f);
        if (T >= 1.f) BeginAction(EAction::Scramble, Member);
        break;
    }
    case EAction::Scramble:
    {
        const float T = Progress(.49f);
        FVector Base = Frame.TransformPosition(FVector(0., HipOffset, 0.));
        Base.Z = LandingPoint.Z;
        const float Step = ActionEase((T-.12f) / .88f);
        const FQuat Toward = FaceAlong((Base-Start).GetSafeNormal2D());
        const FQuat Heading = FQuat::Slerp(Toward, Frame.GetRotation(), ActionEase((T-.54f)/.46f));
        PlayPose(Member, RoofWalk, .22f + .38f * Step);
        Place(FMath::Lerp(Start, Base, Step), Heading, .18f, .14f);
        ClearYard(Member, LandingPoint.Z);
        GazeWeight = 0.f;
        if (T >= 1.f) BeginAction(EAction::Ascend, Member);
        break;
    }
    case EAction::Ascend:
    {
        // Two cycles, four rungs per cycle. Use the actual ladder transform
        // for its pitch, rung spacing and the depth of both hand contacts.
        const float T = Progress(1.65f);
        const double Height = FirstRung + RungHalfDepth + (8.*RungPitch)*T;
        const FVector OnLadder = Frame.TransformPosition(FVector(0., HipOffset, Height));
        PlayPose(Member, LadderClimb, FMath::Fmod(2.f*T, 1.f));
        const float Mount = ActionEase(T/.095f);
        Place(FMath::Lerp(Start, OnLadder, Mount), Frame.GetRotation(), .10f, .15f);
        FitBoots(Member, Frame, Mount, true);
        LeanUphill(Member, Frame, 46., ActionEase((Height-205.)/51.));
        if (Height > 209.) CatchRails(Member, Frame, 1.f);
        else CatchRails(Member, Frame);
        GazeWeight = 0.f;
        if (T >= 1.f) BeginAction(EAction::Vault, Member);
        break;
    }
    case EAction::Vault:
    {
        // Lift the knees first, then cross the lip clear of the top rung.
        const float T = Progress(.55f);
        const float Over = ActionEase((T-.13f)/.87f);
        FVector Position = FMath::Lerp(Start, RoofPoint(Frame, 0., 43.), Over);
        Position.Z += 11. * FMath::Sin(PI*T);
        PlayPose(Member, Jump, .42f + .30f * T);
        const FQuat Heading = FaceAlong(Inward, RoofUp(Frame, 43.));
        Place(Position, Heading, .42f, .24f);
        LeanUphill(Member, Frame, 50. - 31. * ActionEase((T-.84f)/.16f), 1.f);
        CatchRails(Member, Frame, 1.f - ActionEase((T-.19f)/.45f));
        FitBoots(Member, Frame, ActionEase((T-.76f)/.24f), false);
        GazeWeight = 0.f;
        if (T >= 1.f) BeginAction(EAction::WalkHome, Member);
        break;
    }
    case EAction::Repair:
        break;
    }
}
