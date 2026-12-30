#include "Actor/LomMenuSceneDirector.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "Blueprint/SlateBlueprintLibrary.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Camera/CameraComponent.h"
#include "CommonActivatableWidget.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/WidgetSwitcher.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/StaticMeshComponent.h"

namespace LomMenuMotion
{
float FSoftMotion::Update(float Goal, float Seconds, float Delta)
{
    if (Target != Goal)
    {
        Target = Goal;
        Remaining = Seconds;
    }
    if (Value == Target || Remaining <= Delta)
    {
        Remaining = Velocity = 0.f;
        Value = Target;
        return Value;
    }
    if (Delta <= 0.f) return Value;

    // Sample the remaining Hermite segment with zero terminal velocity.
    // Keep speed across pixel events, but never let a reversal move us
    // away from the new goal or past it.
    const float Distance = Target - Value;
    const float Tangent = FMath::Clamp(Velocity * Remaining,
        FMath::Min(0.f, 3.f * Distance), FMath::Max(0.f, 3.f * Distance));
    const float T = Delta / Remaining;
    const float U = 1.f - T;
    Value += T*T*(3.f - 2.f*T)*Distance + T*U*U*Tangent;
    Velocity = U * (6.f*T*Distance + (1.f - 3.f*T)*Tangent) / Remaining;
    Remaining -= Delta;
    return Value;
}

void FPointerPath::Reset()
{
    bEntered = false;
    bExited = bInside;
    bInside = false;
    CompletedTravel = 0.;
    Length = 0.;
    MechanicStart = 0.;
    LastPixel = FVector2D::ZeroVector;
}

void FPointerPath::Sample(const FVector2D& Pixel, const FVector2D& Size, bool bReanchor)
{
    if (Size.X <= 0. || Size.Y <= 0. || Pixel.X < 0. || Pixel.Y < 0. || Pixel.X >= Size.X || Pixel.Y >= Size.Y)
    {
        if (bInside)
        {
            CompletedTravel = FMath::Max(CompletedTravel, Length - MechanicStart);
            bExited = true;
            bInside = false;
            Length = 0.;
            MechanicStart = 0.;
        }
        return;
    }
    if (!bInside) bEntered = true;
    if (bInside && !bReanchor)
    {
        Length += FVector2D::Distance(Pixel, LastPixel) / Size.Y;
    }
    LastPixel = Pixel;
    bInside = true;
}

float FPointerPath::Progress(float FullDistance) const
{
    return static_cast<float>(FMath::Clamp(Length / FMath::Max(.05, double(FullDistance)), 0., 1.));
}

float FPointerPath::MechanicProgress(float FullDistance) const
{
    return static_cast<float>(FMath::Clamp((Length - MechanicStart) / FMath::Max(.05, double(FullDistance)), 0., 1.));
}

void FPointerPath::Poll(const FVector2D& Pixel, const FVector2D& Size, bool bHasEvents, bool bNewLayout)
{
    // Slate may have delivered the new position before the viewport has
    // updated its own copy. A stale poll must never overwrite that anchor.
    if (bNewLayout || (!bHasEvents && Pixel != LastPoll))
    {
        Sample(Pixel, Size, bNewLayout);
    }
    LastPoll = Pixel;
}

bool FPointerPath::ReachedBeforeExit(float FullDistance) const
{
    return static_cast<float>(CompletedTravel / FMath::Max(.05f, FullDistance)) >= 1.f;
}

bool FPointerPath::ConsumeTargets(float FullDistance, bool bOnRoof, float& Seated, float& Roof)
{
    if (bEntered)
    {
        // Catch a return in progress without jumping or continuing to recede
        // under a stationary cursor. A new stroke still spans a full panel.
        SeatedAtEntry = Seated;
        RoofAtEntry = Roof;
    }
    const float Distance = FMath::Max(.05f, FullDistance);
    const bool bFall = bOnRoof && (MechanicProgress(Distance) >= 1.f || ReachedBeforeExit(Distance));
    Seated = bInside ? FMath::Lerp(SeatedAtEntry, 1.f, Progress(Distance)) : 0.f;
    if (!bOnRoof)
    {
        RebaseMechanic();
        RoofAtEntry = 0.f;
        Roof = 0.f;
    }
    else if (bFall)
    {
        Roof = 1.f;
    }
    else
    {
        Roof = bInside ? FMath::Lerp(RoofAtEntry, 1.f, MechanicProgress(Distance)) : 0.f;
    }
    CompletedTravel = 0.;
    bEntered = false;
    bExited = false;
    return bFall;
}

bool FApproach::Update(FPointerPath& Path, float FullDistance, bool bRepairing, float Delta)
{
    const bool bInside = Path.IsInside();
    const bool bExited = Path.HasExited();
    const bool bCanApproach = bRepairing && !bCommitted;
    // A completed stroke may have exited and reentered before this tick.
    // An exit *before* the qualifying stroke must not request the climb.
    const bool bReachedBeforeExit = Path.ReachedBeforeExit(FullDistance);
    float SeatTarget = Seated.Value;
    float RoofTarget = Roof.Value;
    const bool bReached = Path.ConsumeTargets(FullDistance, bCanApproach, SeatTarget, RoofTarget);
    if (bCanApproach)
    {
        bCommitted = bReached;
        bReturnRequested = bReached && bReachedBeforeExit;
    }
    else if (bExited || !bInside)
    {
        bReturnRequested = true;
    }

    Seated.Update(SeatTarget, bInside ? .15f : .36f, Delta);
    if (!bRepairing)
    {
        Roof = {};
        bCommitted = false;
        return false;
    }

    // A fast swipe can finish before the mechanic reaches the eave. Finish
    // that stride even on exit, then hand the exact ledge pose to gravity.
    if (bCommitted) RoofTarget = 1.f;
    const float Gap = FMath::Abs(RoofTarget - Roof.Value);
    const float ApproachTime = .15f + .20f * FMath::SmoothStep(.18f, .85f, Gap);
    Roof.Update(RoofTarget, bInside || bCommitted ? ApproachTime : .36f + .24f * Gap, Delta);
    return bCommitted && Roof.Value == 1.f;
}

// Keep bends in a stroke even when several mouse events arrive in one
// game frame. This observer never handles an event on behalf of the UI.
class FMenuPointerInput final : public IInputProcessor
{
public:
    FPointerPath Path;

    virtual void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}

    virtual bool HandleMouseMoveEvent(FSlateApplication&, const FPointerEvent& Event) override
    {
        if (bListening && !Event.IsTouchEvent())
        {
            const FVector2D Desktop(Event.GetScreenSpacePosition());
            const FVector2D Pixel = PixelMin + (Desktop - ScreenMin) * ToPixels;
            // Match the integer pixel grid returned by the player controller.
            const FVector2D Rounded(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
            if (!bSampled) PendingPath = Path;
            PendingPath.Sample(Rounded - PixelMin, PixelSize);
            bSampled = true;
        }
        return false;
    }

    void Clear()
    {
        Path.Reset();
        bListening = false;
        bSampled = false;
    }

    void Poll(const FVector2D& Pixel, const FVector2D& Min, const FVector2D& Extent,
              const FVector2D& AbsoluteMin, const FVector2D& AbsoluteSize)
    {
        const FVector2D Scale = Extent / AbsoluteSize;
        const bool bNewLayout = !bListening || !Min.Equals(PixelMin, .01) || !Extent.Equals(PixelSize, .01)
            || !AbsoluteMin.Equals(ScreenMin, .01) || !Scale.Equals(ToPixels, .0001);
        PixelMin = Min;
        PixelSize = Extent;
        ScreenMin = AbsoluteMin;
        ToPixels = Scale;
        bListening = true;
        // Discard events measured against stale geometry on a move/resize.
        if (bSampled && !bNewLayout) Path = PendingPath;
        if (Pixel.X < 0. || Pixel.Y < 0.)
        {
            Path.Sample(Pixel - PixelMin, PixelSize);
            bListening = false;
        }
        else
        {
            Path.Poll(Pixel - PixelMin, PixelSize, bSampled, bNewLayout);
        }
        bSampled = false;
    }

private:
    FPointerPath PendingPath;
    FVector2D PixelMin = FVector2D::ZeroVector;
    FVector2D PixelSize = FVector2D::ZeroVector;
    FVector2D ScreenMin = FVector2D::ZeroVector;
    FVector2D ToPixels = FVector2D(1., 1.);
    bool bListening = false;
    bool bSampled = false;
};
}

namespace
{
// WBP_MainActions spans the whole stack, including gaps and the clear corners
// of the arrows. Its own hit testing remains untouched so gaps never click.
bool SampleActionPanel(const UUserWidget* Panel, const FVector2D& Pixel, LomMenuMotion::FMenuPointerInput& Input)
{
    if (!Panel) return false;

    // Inactive switcher pages can retain visible children and stale geometry.
    const UCommonActivatableWidget* Screen = Panel->GetTypedOuter<UCommonActivatableWidget>();
    if (!Screen || !Screen->IsActivated() || !Screen->IsVisible()) return false;
    for (const UWidget* Child = Panel; Child; Child = Child->GetParent())
    {
        if (!Child->IsVisible() || !Child->GetIsEnabled()) return false;
        const UWidgetSwitcher* Switcher = Cast<UWidgetSwitcher>(Child->GetParent());
        if (Switcher && Switcher->GetActiveWidget() != Child) return false;
    }

    // PlayerController reports viewport pixels, not DPI-scaled UMG units.
    const FGeometry& Geometry = Panel->GetTickSpaceGeometry();
    const FVector2D Size(Geometry.GetLocalSize());
    if (Size.X <= 0. || Size.Y <= 0.) return false;
    FVector2D Min, Max, Logical;
    USlateBlueprintLibrary::LocalToViewport(Panel, Geometry, FVector2D::ZeroVector, Min, Logical);
    USlateBlueprintLibrary::LocalToViewport(Panel, Geometry, Size, Max, Logical);
    const FVector2D DesktopMin(Geometry.LocalToAbsolute(FVector2D::ZeroVector));
    const FVector2D DesktopMax(Geometry.LocalToAbsolute(Size));
    if (Max.X <= Min.X || Max.Y <= Min.Y || DesktopMax.X <= DesktopMin.X || DesktopMax.Y <= DesktopMin.Y)
    {
        return false;
    }
    Input.Poll(Pixel, Min, Max - Min, DesktopMin, DesktopMax - DesktopMin);
    return true;
}

struct FMenuPoseProxy final : FAnimInstanceProxy
{
    explicit FMenuPoseProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}
    TArray<FTransform> Pose;

    virtual void PreUpdate(UAnimInstance* Instance, float Delta) override
    {
        FAnimInstanceProxy::PreUpdate(Instance, Delta);
        Pose = CastChecked<ULomMenuPoseInstance>(Instance)->LocalPose;
    }

    virtual bool Evaluate(FPoseContext& Output) override
    {
        Output.ResetToRefPose();
        const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
        for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
        {
            const int32 Index = Bones.MakeMeshPoseIndex(Bone).GetInt();
            if (Pose.IsValidIndex(Index))
            {
                Output.Pose[Bone] = Pose[Index];
            }
        }
        return true;
    }
};

float Ease(float T)
{
    return FMath::SmoothStep(0.f, 1.f, T);
}

// Shared by the hand, the ace and the other player's reaction.
constexpr float AceLands = 2.56f;

float Gesture(float Time, float Start, float In, float Return, float Out)
{
    return Ease((Time - Start) / In) * (1.f - Ease((Time - Return) / Out));
}

FTransform Around(const FTransform& Source, const FVector& Pivot, const FQuat& Spin, const FVector& Offset)
{
    return FTransform(Spin * Source.GetRotation(),
        Pivot + Spin.RotateVector(Source.GetLocation() - Pivot) + Offset, Source.GetScale3D());
}

// SM_Menu_Ace is centred on its pivot, face towards -X, long edge along Z.
// Follow the pinch while the card is upright. As the thumb lets go, the
// index guides the top edge and the opposite corner slides along the table.
FTransform PlaceAce(const FTransform& Rest, const FVector& Shoulder, const FQuat& Arm, float Tip)
{
    FTransform Card = Around(Rest, Shoulder, Arm, FVector::ZeroVector);
    if (Tip <= 0.f) return Card;

    const FVector Scale = Rest.GetScale3D().GetAbs();
    const FVector HalfSize = FVector(.1175, 7., 9.75) * Scale;
    const auto HalfHeight = [&HalfSize](const FQuat& Rotation)
    {
        return FVector::DotProduct(Rotation.UnrotateVector(FVector::UpVector).GetAbs(), HalfSize);
    };
    const FQuat Initial = Rest.GetRotation();
    const FQuat FaceUp = FQuat::FindBetweenNormals(-Initial.GetAxisX(), FVector::UpVector);
    const FQuat Orientation = (FQuat::Slerp(FQuat::Identity, FaceUp, Tip) * Initial).GetNormalized();
    const FVector Grip = Card.TransformPosition(FVector(0., 0., 6.45));
    FVector Center = Grip - Orientation.RotateVector(FVector(0., 3.8 * Tip, 6.45) * Scale);
    // The authored pose leaves a millimetre of clearance above the spread.
    Center.Z = Rest.GetLocation().Z - HalfHeight(Initial) - .1 * Tip + HalfHeight(Orientation);
    return FTransform(Orientation, Center, Rest.GetScale3D());
}

}

namespace LomMenuMotion
{
// Build only the short chains needed for the current gesture. The proxy has
// not evaluated this frame yet, so socket transforms would be a frame late.
FTransform MenuWorld(const FLomMenuPerformer& Member, int32 Bone)
{
    const FReferenceSkeleton& Skeleton = Member.Mesh->GetSkeletalMeshAsset()->GetRefSkeleton();
    FTransform Result = FTransform::Identity;
    const auto& Pose = Member.Pose->LocalPose;
    for (int32 I = Bone; Pose.IsValidIndex(I); I = Skeleton.GetParentIndex(I))
    {
        Result *= Pose[I];
    }
    return Result * Member.Mesh->GetComponentTransform();
}

void RotateWorld(FLomMenuPerformer& Member, FName Bone, const FQuat& Rotation)
{
    const int32 Index = Member.Mesh->GetBoneIndex(Bone);
    auto& Pose = Member.Pose->LocalPose;
    if (!Pose.IsValidIndex(Index)) return;
    const int32 Parent = Member.Mesh->GetSkeletalMeshAsset()->GetRefSkeleton().GetParentIndex(Index);
    const FQuat Frame = MenuWorld(Member, Parent).GetRotation();
    Pose[Index].SetRotation((Frame.Inverse() * Rotation * Frame * Pose[Index].GetRotation()).GetNormalized());
}

// Preserve the two wrist transforms while bending the torso. Solve from the
// current elbow plane to keep the near hand on its fan even midway through a play.
void KeepGrip(FLomMenuPerformer& Member, FName Hand, const FTransform& Grip)
{
    const FReferenceSkeleton& Skeleton = Member.Mesh->GetSkeletalMeshAsset()->GetRefSkeleton();
    auto& Pose = Member.Pose->LocalPose;
    const int32 End = Member.Mesh->GetBoneIndex(Hand);
    if (!Pose.IsValidIndex(End)) return;
    const int32 Lower = Skeleton.GetParentIndex(End);
    if (!Pose.IsValidIndex(Lower)) return;
    const int32 Upper = Skeleton.GetParentIndex(Lower);
    if (!Pose.IsValidIndex(Upper)) return;
    const FTransform Shoulder = MenuWorld(Member, Upper);
    const FTransform Elbow = Pose[Lower] * Shoulder;
    const FTransform Wrist = Pose[End] * Elbow;
    const FVector A = Elbow.GetLocation() - Shoulder.GetLocation();
    const FVector B = Wrist.GetLocation() - Elbow.GetLocation();
    const FVector Reach = Grip.GetLocation() - Shoulder.GetLocation();
    const FVector Axis = Reach.GetSafeNormal();
    const FVector Normal = FVector::CrossProduct(A, B).GetSafeNormal();
    const FVector Bend = FVector::CrossProduct(Axis, Normal).GetSafeNormal();
    if (Bend.IsNearlyZero()) return;
    const double L = FMath::Clamp(Reach.Length(), FMath::Abs(A.Length()-B.Length())+.001, A.Length()+B.Length()-.001);
    const double Along = (A.SizeSquared() - B.SizeSquared() + L*L) / (2.*L);
    const FVector ToElbow = Axis*Along + Bend * FMath::Sqrt(FMath::Max(0., A.SizeSquared()-Along*Along));
    const FQuat First = FQuat::FindBetweenVectors(A, ToElbow) * Shoulder.GetRotation();
    const FQuat Second = FQuat::FindBetweenVectors(B, Axis*L - ToElbow) * Elbow.GetRotation();
    const FQuat Parent = MenuWorld(Member, Skeleton.GetParentIndex(Upper)).GetRotation();
    Pose[Upper].SetRotation((Parent.Inverse() * First).GetNormalized());
    Pose[Lower].SetRotation((First.Inverse() * Second).GetNormalized());
    Pose[End].SetRotation((Second.Inverse() * Grip.GetRotation()).GetNormalized());
}
}

using LomMenuMotion::MenuWorld;
using LomMenuMotion::KeepGrip;
using LomMenuMotion::RotateWorld;

namespace
{

// Convert from the reference mesh (+Y face, +Z up) to the authored pose.
// The rocker already has his chin raised. Actor yaw alone misses that tilt.
void CacheFace(FLomMenuPerformer& Member)
{
    const FReferenceSkeleton& Skeleton = Member.Mesh->GetSkeletalMeshAsset()->GetRefSkeleton();
    const int32 Head = Member.Mesh->GetBoneIndex(TEXT("head"));
    FTransform Reference = FTransform::Identity;
    for (int32 I = Head; I != INDEX_NONE; I = Skeleton.GetParentIndex(I))
    {
        Reference *= Skeleton.GetRefBonePose()[I];
    }
    const FTransform& Rest = Member.WorldRest[Head];
    Member.RestFace = (Rest.GetRotation() * Reference.GetRotation().Inverse()).GetNormalized();
    // Same height as the cornea centres used in M_Menu_Skin, in reference space.
    Member.EyeInHead = Reference.InverseTransformPosition(FVector(-.1, 0., 185.55));
}

// Keep the gaze in the plane through the camera, the eyes and the pointer.
// Limiting the turn *in that plane* keeps its screen direction on the button.
FQuat AimFace(const FLomMenuPerformer& Member, int32 Index, const FVector& ViewOrigin,
    const FVector& CursorRay, FVector2D& Pupils)
{
    const int32 Head = Member.Mesh->GetBoneIndex(TEXT("head"));
    const FTransform HeadWorld = MenuWorld(Member, Head);
    const FVector Eyes = HeadWorld.TransformPosition(Member.EyeInHead);
    const FQuat CurrentFace = HeadWorld.GetRotation() * Member.WorldRest[Head].GetRotation().Inverse() * Member.RestFace;
    const FVector ToView = (ViewOrigin - Eyes).GetSafeNormal();
    const FVector Across = FVector::VectorPlaneProject(CursorRay, ToView);
    if (ToView.IsNearlyZero() || Across.IsNearlyZero()) return FQuat::Identity;

    // Allow room for the eyes to finish the turn, especially for the player
    // who is seated facing away from the menu.
    constexpr double BaseTurn[] = {21., 10., 11., 20.};
    const double Separation = FMath::Atan2(Across.Size(), -FVector::DotProduct(ToView, CursorRay));
    const double Limit = FMath::DegreesToRadians(BaseTurn[Index]) + .30 * Separation;
    const double Angle = FMath::Min(Limit, Separation * 1.48);
    const FVector Tangent = Across.GetSafeNormal();
    const FVector Forward = ToView * FMath::Cos(Angle) + Tangent * FMath::Sin(Angle);
    const FQuat Face = FRotationMatrix::MakeFromYZ(Forward, FVector::UpVector).ToQuat();
    const FVector Travel = Face.UnrotateVector(Tangent * FMath::Cos(Angle) - ToView * FMath::Sin(Angle));
    const double Amount = FMath::Min(1., Separation / .26) * FMath::Clamp(.68 + Separation * .32, .68, 1.);
    Pupils = FVector2D(Travel.X * .80, Travel.Z * .94) * Amount;
    FQuat Turn = (Face * CurrentFace.Inverse()).GetNormalized();
    Turn.EnforceShortestArcWith(FQuat::Identity);
    return Turn;
}

// Keep the planted ankle fixed in roof space. The bend plane comes from the
// original pose, so both feet retain their authored sole orientation.
void PlantLeg(const FLomMenuPerformer& Member, TArray<FTransform>& Pose, bool bLeft,
    const FVector& BodyTravel, const FVector& FootTravel)
{
    const USkeletalMeshComponent* Mesh = Member.Mesh;
    const FName ThighName = bLeft ? TEXT("thigh_l") : TEXT("thigh_r");
    const int32 Parent = Mesh->GetBoneIndex(Mesh->GetParentBone(ThighName));
    const int32 Thigh = Mesh->GetBoneIndex(ThighName);
    const int32 Calf = Mesh->GetBoneIndex(bLeft ? TEXT("calf_l") : TEXT("calf_r"));
    const int32 Foot = Mesh->GetBoneIndex(bLeft ? TEXT("foot_l") : TEXT("foot_r"));
    const auto& Rest = Member.WorldRest;
    if (!Rest.IsValidIndex(Parent) || !Rest.IsValidIndex(Thigh)
        || !Rest.IsValidIndex(Calf) || !Rest.IsValidIndex(Foot)) return;
    const FVector Hip = Rest[Thigh].GetLocation();
    const FVector Knee = Rest[Calf].GetLocation();
    const FVector Ankle = Rest[Foot].GetLocation();
    const FVector Upper = Knee - Hip;
    const FVector Lower = Ankle - Knee;
    const FVector Target = Ankle + FootTravel - BodyTravel - Hip;
    const double A = Upper.Length(), B = Lower.Length();
    if (A < .1 || B < .1 || Target.IsNearlyZero()) return;
    const FVector Axis = Target.GetSafeNormal();
    const FVector Pole = FVector::VectorPlaneProject(Upper, (Ankle-Hip).GetSafeNormal());
    const FVector Bend = FVector::VectorPlaneProject(Pole, Axis).GetSafeNormal();
    if (Bend.IsNearlyZero()) return;
    const double Distance = FMath::Clamp(Target.Length(), FMath::Abs(A-B) + .001, A+B-.001);
    const double Reach = (A*A - B*B + Distance*Distance) / (2.*Distance);
    const FVector NewUpper = Axis * Reach + Bend * FMath::Sqrt(FMath::Max(0., A*A - Reach*Reach));
    const FQuat UpperRotation = FQuat::FindBetweenVectors(Upper, NewUpper) * Rest[Thigh].GetRotation();
    const FQuat LowerRotation = FQuat::FindBetweenVectors(Lower, Axis*Distance-NewUpper) * Rest[Calf].GetRotation();
    Pose[Thigh].SetRotation((Rest[Parent].GetRotation().Inverse() * UpperRotation).GetNormalized());
    Pose[Calf].SetRotation((UpperRotation.Inverse() * LowerRotation).GetNormalized());
    Pose[Foot].SetRotation((LowerRotation.Inverse() * Rest[Foot].GetRotation()).GetNormalized());
}
}

FAnimInstanceProxy* ULomMenuPoseInstance::CreateAnimInstanceProxy()
{
    return new FMenuPoseProxy(this);
}

void ULomMenuPoseInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy)
{
    delete static_cast<FMenuPoseProxy*>(Proxy);
}

ALomMenuSceneDirector::ALomMenuSceneDirector()
{
    PrimaryActorTick.bCanEverTick = true;
    bReplicates = false;
}

void ALomMenuSceneDirector::BeginPlay()
{
    Super::BeginPlay();
    if (GetNetMode() == NM_DedicatedServer || Performers.Num() != 4)
    {
        SetActorTickEnabled(false);
        return;
    }
    for (AActor* Actor : Performers)
    {
        USkeletalMeshComponent* Mesh = IsValid(Actor) ? Actor->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
        if (!Mesh || !Mesh->GetSkeletalMeshAsset() || Mesh->GetBoneIndex(TEXT("head")) == INDEX_NONE
            || Mesh->GetBoneIndex(TEXT("upperarm_r")) == INDEX_NONE || Mesh->GetBoneIndex(TEXT("upperarm_l")) == INDEX_NONE)
        {
            SetActorTickEnabled(false);
            return;
        }
    }
    StartPerformance();
    PointerInput = MakeShared<LomMenuMotion::FMenuPointerInput>();
    if (FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().RegisterInputPreProcessor(PointerInput);
    }
}

void ALomMenuSceneDirector::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (PointerInput.IsValid() && FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().UnregisterInputPreProcessor(PointerInput);
    }
    PointerInput.Reset();
    Super::EndPlay(EndPlayReason);
}

void ALomMenuSceneDirector::StartPerformance()
{
    for (const auto* Group : {&Chair, &Welder, &PlayedCard, &CardFans, &Sparks, &Smoke, &Dust})
    {
        for (AActor* Item : *Group)
        {
            if (IsValid(Item) && Item->GetRootComponent())
            {
                Origins.Add(Item, Item->GetActorTransform());
            }
        }
    }
    for (AActor* Actor : Performers)
    {
        FLomMenuPerformer& Member = CastMembers.AddDefaulted_GetRef();
        Member.Actor = Actor;
        Member.Origin = Actor->GetActorTransform();
        USkeletalMeshComponent* Mesh = Actor->FindComponentByClass<USkeletalMeshComponent>();
        Member.Mesh = Mesh;
        Mesh->AddTickPrerequisiteActor(this);
        // Sample each authored menu pose before replacing single-node playback.
        Mesh->TickAnimation(0.f, false);
        Mesh->RefreshBoneTransforms();
        const int32 Num = Mesh->GetNumBones();
        Member.Rest.Reserve(Num);
        Member.WorldRest.Reserve(Num);
        for (int32 I = 0; I < Num; ++I)
        {
            FName Bone = Mesh->GetBoneName(I);
            Member.Rest.Add(Mesh->GetSocketTransform(Bone, RTS_ParentBoneSpace));
            Member.WorldRest.Add(Mesh->GetSocketTransform(Bone, RTS_World));
        }
        CacheFace(Member);
        Mesh->SetAnimInstanceClass(ULomMenuPoseInstance::StaticClass());
        Member.Pose = Cast<ULomMenuPoseInstance>(Mesh->GetAnimInstance());
        if (Member.Pose)
        {
            Member.Pose->LocalPose = Member.Rest;
        }
        Member.Eyes = Mesh->CreateDynamicMaterialInstance(0);
    }
    PrepareMechanic();
    for (const auto* Group : {&Smoke, &Dust})
    {
        for (AActor* Particle : *Group)
        {
            auto* Surface = IsValid(Particle) ? Particle->FindComponentByClass<UStaticMeshComponent>() : nullptr;
            auto* Material = Surface ? Surface->CreateDynamicMaterialInstance(0) : nullptr;
            Puffs.Add(Material);
            if (Material)
            {
                Material->SetScalarParameterValue(TEXT("Seed"), float(Puffs.Num()));
            }
        }
    }
    // Only the camera placed on this set gets a runtime instance. Its
    // normal edge treatment is restored after the mechanic leaves the ladder.
    UCameraComponent* Camera = IsValid(MenuCamera) ? MenuCamera->FindComponentByClass<UCameraComponent>() : nullptr;
    if (Camera)
    {
        for (FWeightedBlendable& Effect : Camera->PostProcessSettings.WeightedBlendables.Array)
        {
            UMaterialInterface* Parent = Cast<UMaterialInterface>(Effect.Object);
            if (!Parent || !Parent->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("SideWidth"))), RestWidth)) continue;
            EdgeFocus = UMaterialInstanceDynamic::Create(Parent, this);
            if (EdgeFocus) Effect.Object = EdgeFocus;
            break;
        }
    }
    UpdateParticles(0.f);
}

void ALomMenuSceneDirector::UpdateEdgeFocus(float Delta)
{
    if (!IsValid(EdgeFocus)) return;
    const bool bAtEdge = Action >= EAction::Stumble && Action <= EAction::Vault;
    const float Target = bAtEdge ? 1.f : 0.f;
    if (Target == FocusAmount) return;
    FocusAmount = FMath::FInterpConstantTo(FocusAmount, Target, Delta, bAtEdge ? 2.4f : 1.65f);
    const float Width = FMath::Lerp(RestWidth, RestWidth * .42f, Ease(FocusAmount));
    EdgeFocus->SetScalarParameterValue(TEXT("SideWidth"), Width);
}

bool ALomMenuSceneDirector::ReadMenu(float Delta)
{
    APlayerController* PC = GetWorld()->GetFirstPlayerController();
    float X, Y;
    if (!PC || !PC->IsLocalController() || !MenuPanel) return false;
    if (!PC->GetMousePosition(X, Y))
    {
        // Keep any completed stroke if a single swipe leaves the whole viewport.
        X = Y = -1.f;
    }
    RefreshTime -= Delta;
    if (RefreshTime <= 0.f)
    {
        RefreshTime = .6f;
        ActionPanels.Reset();
        TArray<UUserWidget*> Panels;
        UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Panels, MenuPanel, false);
        for (UUserWidget* Panel : Panels) ActionPanels.Add(Panel);
    }

    int32 W, H;
    PC->GetViewportSize(W, H);
    if (W < 1 || H < 1) return false;
    for (const auto& Ref : ActionPanels)
    {
        const FVector2D Pixel(X, Y);
        if (!SampleActionPanel(Ref.Get(), Pixel, *PointerInput)) continue;
        if (!PointerInput->Path.IsInside()) return true;
        const FVector2D Position(X / W, Y / H);
        // A brief exit can be followed by reentry at the opposite end of the
        // panel. Keep following the old ray until the head has turned away.
        const bool bTracking = bInsidePanel || CastMembers.ContainsByPredicate(
            [](const FLomMenuPerformer& Member) { return Member.Attention.Value > 0.f; });
        Cursor = bTracking ? FMath::Lerp(Cursor, Position, 1.f - FMath::Exp(-18.f * Delta)) : Position;
        FVector NearPoint;
        if (!PC->DeprojectScreenPositionToWorld(Cursor.X * W, Cursor.Y * H, NearPoint, CursorRay)) return false;
        FRotator ViewRotation;
        PC->GetPlayerViewPoint(ViewOrigin, ViewRotation);
        return true;
    }
    return false;
}

void ALomMenuSceneDirector::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const float Delta = FMath::Min(DeltaSeconds, .08f);
    if (!PointerInput) return;
    if (!ReadMenu(Delta)) PointerInput->Clear();
    auto& Path = PointerInput->Path;
    bInsidePanel = Path.IsInside();

    bStartFall = Approach.Update(Path, ApproachPanelHeights, Action == EAction::Repair, Delta);
    Curiosity = Approach.Seated.Value;
    MechanicApproach = Approach.Roof.Value;

    if (CastMembers.Num() == 4)
    {
        const float Attention = FMath::Max(CastMembers[1].Attention.Value, CastMembers[2].Attention.Value);
        RoundTime = FMath::Fmod(RoundTime + Delta * (1.f - Attention), 8.4f);
    }
    for (int32 I = 0; I < CastMembers.Num(); ++I)
    {
        Perform(I, Delta);
    }
    UpdateParticles(Delta);
    UpdateEdgeFocus(Delta);
}

void ALomMenuSceneDirector::LeanIn(FLomMenuPerformer& Member, int32 Index)
{
    const float Amount = Curiosity;
    if (Amount <= 0.f || CursorRay.IsNearlyZero()) return;
    const FVector ToCamera = ViewOrigin - Member.Origin.GetLocation();
    const FVector TowardMenu = (ToCamera + CursorRay * (.64 * ToCamera.Size())).GetSafeNormal2D();
    const FVector Axis = FVector::CrossProduct(FVector::UpVector, TowardMenu);
    if (Axis.IsNearlyZero()) return;
    const auto Wrist = [&Member](FName Name) { return MenuWorld(Member, Member.Mesh->GetBoneIndex(Name)); };
    const FTransform Right = Wrist(TEXT("hand_r"));
    const FTransform Left = Wrist(TEXT("hand_l"));
    const double Angle = FMath::DegreesToRadians((Index == 0 ? 14. : Index == 1 ? 12. : 17.) * Amount);
    RotateWorld(Member, TEXT("spine_01"), FQuat(Axis, Angle * .53));
    RotateWorld(Member, TEXT("spine_03"), FQuat(Axis, Angle * .47));
    if (Index != 0)
    {
        KeepGrip(Member, TEXT("hand_r"), Right);
        KeepGrip(Member, TEXT("hand_l"), Left);
    }
}


void ALomMenuSceneDirector::Perform(int32 Index, float Delta)
{
    FLomMenuPerformer& Member = CastMembers[Index];
    USkeletalMeshComponent* Mesh = Member.Mesh;
    if (!IsValid(Mesh) || !IsValid(Member.Pose) || !IsValid(Member.Actor)) return;

    // The eyes lead the neck. Each performer finishes the turn at a slightly
    // different time, then eases back into the interrupted activity.
    const float Response = ReactionInterval * (Index == 1 ? .85f : Index == 2 ? 1.f : Index == 0 ? 1.15f : 1.25f);
    const float TargetLook = bInsidePanel ? 1.f : 0.f;
    float EyeLook = Member.Glance.Update(TargetLook, bInsidePanel ? Response : .19f, Delta);
    float Look = Member.Attention.Update(TargetLook, bInsidePanel ? 2.6f * Response : .25f + Response, Delta);
    const float Idle = 1.f - Look;
    if (Index != 3) Member.Clock += Delta * Idle;
    else if (Action == EAction::Repair) Member.Clock += Delta * Idle * (1.f - Ease(MechanicApproach / .05f));
    const float T = Member.Clock;
    const FVector Origin = Member.Origin.GetLocation();
    const FVector Facing = Member.Origin.GetUnitAxis(EAxis::Y);
    const FVector Side = Member.Origin.GetUnitAxis(EAxis::X);
    const FVector Up = FVector::UpVector;
    const auto Move = [this](const TArray<TObjectPtr<AActor>>& Items, const FVector& Pivot,
                             const FQuat& Rotation, const FVector& Offset)
    {
        for (AActor* Item : Items)
        {
            if (IsValid(Item))
            {
                if (const FTransform* Rest = Origins.Find(Item))
                {
                    Item->SetActorTransform(Around(*Rest, Pivot, Rotation, Offset));
                }
            }
        }
    };
    TArray<FTransform>& Pose = Member.Pose->LocalPose;
    Pose = Member.Rest;
    const auto Turn = [&](FName Bone, FVector WorldAxis, float Degrees)
    {
        const int32 B = Mesh->GetBoneIndex(Bone);
        const int32 Parent = Mesh->GetBoneIndex(Mesh->GetParentBone(Bone));
        if (Pose.IsValidIndex(B) && Member.WorldRest.IsValidIndex(Parent))
        {
            const FVector LocalAxis = Member.WorldRest[Parent].InverseTransformVectorNoScale(WorldAxis);
            Pose[B].SetRotation((FQuat(LocalAxis, FMath::DegreesToRadians(Degrees)) * Pose[B].GetRotation()).GetNormalized());
        }
    };
    const float Beat = FMath::Sin(T * 1.8f + Index);
    float Nod = Beat * 1.4f;
    float Surprise = 0.f;
    float Doubt = 0.f;
    if (Index == 0)
    {
        const float Swing = RockDegrees * FMath::Sin(T * 1.62f) * Idle * (.9f + .1f * FMath::Cos(.49f * T))
            - 7.5f * Curiosity;
        const float Theta = FMath::DegreesToRadians(Swing);
        const FQuat Rock(Side, Theta);
        // The circular runner is centred 149 cm above the pivot in SM_Menu_Rocker.
        constexpr float Radius = 149.f;
        const FVector Roll = Radius * (Facing * (FMath::Sin(Theta) - Theta) + Up * (1.f - FMath::Cos(Theta)));
        Move(Chair, Origin, Rock, Roll);
        Member.Actor->SetActorTransform(Around(Member.Origin, Origin, Rock, Roll));
        Nod += 5.f * Idle + 1.5f * FMath::Sin(T * 1.62f - .5f);
    }
    else if (Index == 1)
    {
        // The free hand jumps at the reveal, then drums twice beside the pack.
        Surprise = Gesture(RoundTime, AceLands + .10f, .22f, 2.96f, .57f);
        Doubt = Gesture(RoundTime, 3.14f, .52f, 5.41f, .68f);
        const float Shake = Gesture(RoundTime, 3.52f, .21f, 4.26f, .21f)
            * FMath::Sin((RoundTime - 3.52f) * 10.f);
        const float Tap = Gesture(RoundTime, 4.52f, .16f, 4.69f, .14f)
            + .73f * Gesture(RoundTime, 4.92f, .14f, 5.07f, .16f);
        const float RestAngle = .7f * (1.f + Beat) * (1.f - Doubt);
        Turn(TEXT("lowerarm_l"), Side, RestAngle + 17.f * Surprise + 5.5f * Tap);
        Turn(TEXT("hand_l"), Side, 9.f * Surprise - 2.f * Tap);
        Turn(TEXT("neck_01"), Up, (3.f * FMath::Sin(.92f*T) - 17.f * Doubt + 8.f * Shake) * Idle);
        Turn(TEXT("neck_02"), Facing, -6.f * Doubt * Idle);
        Nod += 2.f * FMath::Sin(T * .84f) + 14.f * Surprise + 9.f * Doubt - 3.f * Tap;
    }
    else if (Index == 2)
    {
        // The play uses one clock, including when a hover stops it halfway.
        // Only the arm withdraws. The ace stays on the spread until pickup.
        const float Lift = Gesture(RoundTime, .38f, 1.02f, 1.64f, .42f);
        const float Tip = Gesture(RoundTime, 2.06f, AceLands - 2.06f, 6.62f, .73f);
        const float Withdraw = Gesture(RoundTime, AceLands + .09f, .70f, 5.80f, .73f);
        const float Press = FMath::Square(Tip) * (1.16f - .16f * FMath::Square(Tip));
        const float Raise = 10.5f * Lift - 9.f * Press;
        const float Sweep = 6.3f * Press;
        Turn(TEXT("upperarm_r"), Side, Raise - 9.25f * Withdraw);
        Turn(TEXT("upperarm_r"), Up, Sweep + 21.7f * Withdraw);
        Turn(TEXT("lowerarm_r"), Side, 27.f * Withdraw + 6.f * FMath::Sin(PI * Withdraw));
        Turn(TEXT("lowerarm_r"), Up, -57.f * Withdraw);
        Turn(TEXT("hand_r"), Side, -11.f * Withdraw);
        Turn(TEXT("thumb_01_r"), Up, 24.f * Ease((Tip - .015f) / .365f) - 16.f * Withdraw);
        Turn(TEXT("index_01_r"), Side, 7.f * Withdraw);

        const FVector Pivot = Member.WorldRest[Mesh->GetBoneIndex(TEXT("upperarm_r"))].GetLocation();
        const FQuat Arm = FQuat(Up, FMath::DegreesToRadians(Sweep)) * FQuat(Side, FMath::DegreesToRadians(Raise));
        for (AActor* Item : PlayedCard)
        {
            if (!IsValid(Item)) continue;
            if (const FTransform* Rest = Origins.Find(Item))
            {
                Item->SetActorTransform(PlaceAce(*Rest, Pivot, Arm, Tip));
            }
        }
        Doubt = Gesture(RoundTime, 3.21f, .58f, 5.41f, .77f);
        Nod += Lift * 7.f + 9.f * Doubt - 3.5f * Tip;
        Turn(TEXT("neck_01"), Up, (-7.f * Lift + 10.f * Doubt) * Idle);
    }
    else if (Action != EAction::Repair)
    {
        MoveMechanic(Member, Delta);
        Look *= GazeWeight;
        EyeLook *= GazeWeight;
        Surprise = Startle;
        Nod = 0.f;
    }
    else
    {
        // Two short steps along the eave and back. The tool travels with the hands.
        const float Phase = FMath::Fmod(T, 10.f);
        const float Walk = Ease((Phase-4.f)/1.45f) - Ease((Phase-6.1f)/1.45f);
        const bool bOut = Phase >= 4.f && Phase < 7.55f;
        const FVector Path = FVector(-.7617,.6479,0.) * StepLength;
        const float Leading = Ease((Phase-4.f)/.72f) - Ease((Phase-6.83f)/.72f);
        const float Trailing = Ease((Phase-4.73f)/.72f) - Ease((Phase-6.1f)/.72f);
        const FVector Travel = Path * Walk - Up * (4.6f * FMath::Square(Leading-Trailing));
        FTransform RepairPose = Member.Origin;
        RepairPose.AddToTranslation(Travel);
        Member.Actor->SetActorTransform(RepairPose);
        if (bOut)
        {
            const auto Place = [&](bool bLeft, float Progress)
            {
                const FVector Step = Path * Progress + Up * (7.f * FMath::Sin(PI * Progress));
                PlantLeg(Member, Pose, bLeft, Travel, Step);
            };
            Place(false, Leading);
            Place(true, Trailing);
        }
        const float Retract = FMath::Max(Look, Ease((Phase-3.55f)/.45f)*(1.f-Ease((Phase-7.55f)/.45f)));
        // A rigid two-handed grip needs a shared axis passing through both shoulders.
        const FVector Pivot = Member.WorldRest[Mesh->GetBoneIndex(TEXT("upperarm_r"))].GetLocation();
        const FVector Left = Member.WorldRest[Mesh->GetBoneIndex(TEXT("upperarm_l"))].GetLocation();
        const FVector ShoulderAxis = (Left - Pivot).GetSafeNormal(UE_SMALL_NUMBER, Side);
        const FVector Axis = FVector::DotProduct(ShoulderAxis, Side) < 0. ? -ShoulderAxis : ShoulderAxis;
        const float Angle = 8.f * Retract + .7f * FMath::Sin(T * 3.1f) * Idle;
        Turn(TEXT("upperarm_r"), Axis, Angle);
        Turn(TEXT("upperarm_l"), Axis, Angle);
        Move(Welder, Pivot, FQuat(Axis, FMath::DegreesToRadians(Angle)), Travel);
        const bool bOn = !bOut && Retract < .1f && FMath::Fmod(T,1.63f)<1.32f;
        SetWelding(bOn && !bInsidePanel && MechanicApproach <= 0.f);
        Nod += Retract * 14.f;
        if (MechanicApproach > 0.f)
        {
            PoseApproach(Member, MechanicApproach);
            Nod *= 1.f - MechanicApproach;
        }
    }

    if ((Index == 1 || Index == 2) && CardFans.IsValidIndex(Index-1))
    {
        AActor* Fan = CardFans[Index-1];
        // The hands nearest the camera hold the fans, faces towards each player.
        const FName HoldingArm = Index == 1 ? TEXT("lowerarm_r") : TEXT("lowerarm_l");
        const int32 Forearm = Mesh->GetBoneIndex(HoldingArm);
        if (IsValid(Fan) && Member.WorldRest.IsValidIndex(Forearm))
        {
            if (const FTransform* Rest = Origins.Find(Fan))
            {
                const float Inspect = Ease((RoundTime-4.f)/1.1f) * (1.f-Ease((RoundTime-6.1f)/1.2f));
                const float Angle = 1.9f * FMath::Sin(1.6f * T + Index)
                    + (Index == 1 ? 7.f : -3.f) * Inspect - 3.f * Look;
                Turn(HoldingArm, Side, Angle);
                const FVector Pivot = Member.WorldRest[Forearm].GetLocation();
                Fan->SetActorTransform(Around(*Rest, Pivot, FQuat(Side, FMath::DegreesToRadians(Angle)), FVector::ZeroVector));
            }
        }
    }
    if (Index != 3) LeanIn(Member, Index);
    FVector2D Pupils = FVector2D::ZeroVector;
    Turn(TEXT("head"), Side, Nod * Idle);
    if ((EyeLook > 0.f || Look > 0.f) && !CursorRay.IsNearlyZero())
    {
        const FQuat Target = AimFace(Member, Index, ViewOrigin, CursorRay, Pupils);
        FVector Axis;
        double Angle;
        Target.ToAxisAndAngle(Axis, Angle);
        const float Degrees = static_cast<float>(FMath::RadiansToDegrees(Angle)) * Look;
        // Use the *current* parent frame, also during the dash and the landing.
        const double Radians = FMath::DegreesToRadians(FMath::Min(Degrees, 116.f));
        RotateWorld(Member, TEXT("neck_01"), FQuat(Axis, Radians * .32));
        RotateWorld(Member, TEXT("neck_02"), FQuat(Axis, Radians * .28));
        RotateWorld(Member, TEXT("head"), FQuat(Axis, Radians * .40));
    }
    const float BlinkPhase = FMath::Fmod(GetWorld()->GetTimeSeconds()+.74f*Index, 4.3f+.37f*Index);
    const float Blink = Ease(BlinkPhase/.085f) * (1.f - Ease((BlinkPhase-.105f)/.16f));
    const float Breath = .5f + .5f * FMath::Sin(T * 1.53f + Index);
    const float Squint = Index == 1 ? .17f + .37f * Doubt : Index == 3 && bWelding ? .27f : .07f;
    const float Recoil = Index == 3 ? Flinch : .54f * Gesture(DustAge, .07f + .035f*Index, .055f, .22f, .095f);
    Mesh->SetMorphTarget(TEXT("Blink"), FMath::Max(Recoil, Index == 0 ? FMath::Max(Blink,Idle) : Blink));
    Mesh->SetMorphTarget(TEXT("Squint"), Squint * (1.f - Surprise) * Idle);
    Mesh->SetMorphTarget(TEXT("MouthOpen"), Index == 0 ? (.18f + .18f * Breath) * Idle : .14f * Look + .48f * Surprise * (Index == 3 ? 1.f : Idle));
    Mesh->SetMorphTarget(TEXT("MouthRound"), Index == 0 ? .12f * Breath * Idle : .09f * Look + .39f * Surprise * (Index == 3 ? 1.f : Idle));
    if (Member.Eyes)
    {
        const float Glance = Index == 1 ? .31f * Doubt : Index == 2 ? -.19f * Doubt : .03f * Beat;
        Member.Eyes->SetScalarParameterValue(TEXT("LookX"), FMath::Lerp(Glance, float(Pupils.X), EyeLook));
        Member.Eyes->SetScalarParameterValue(TEXT("LookY"), FMath::Lerp(-.19f + .09f * Glance, float(Pupils.Y), EyeLook));
    }
}


void ALomMenuSceneDirector::UpdateParticles(float Delta)
{
    if (!IsValid(Ladder) || Puffs.Num() != Smoke.Num()+Dust.Num()) return;
    SmokeAge = FMath::Fmod(SmokeAge + Delta, 896.f);
    DustAge = FMath::Min(2.f, DustAge + Delta);
    const FVector Side = Ladder->GetActorForwardVector();
    const FVector Front = -Ladder->GetActorRightVector().GetSafeNormal2D();
    const FVector Up = FVector::UpVector;
    if (IsValid(GroundContact) && CastMembers.IsValidIndex(3))
    {
        const FLomMenuPerformer& Mechanic = CastMembers[3];
        const bool bInYard = Action >= EAction::Drop && Action <= EAction::Ascend
            && IsValid(Mechanic.Mesh) && IsValid(Mechanic.Pose);
        if (bInYard)
        {
            const int32 Pelvis = Mechanic.Mesh->GetBoneIndex(TEXT("pelvis"));
            FVector Contact = MenuWorld(Mechanic, Pelvis).GetLocation();
            const float Weight = 1.f - Ease((Contact.Z - LandingPoint.Z - 23.) / 122.);
            Contact.Z = LandingPoint.Z + .1;
            const double Radius = .06 + .94*Weight;
            GroundContact->SetActorLocation(Contact);
            GroundContact->SetActorScale3D(FVector(1., Radius, Radius));
            const bool bHide = Weight <= .01f;
            if (GroundContact->IsHidden() != bHide) GroundContact->SetActorHiddenInGame(bHide);
        }
        else if (!GroundContact->IsHidden()) GroundContact->SetActorHiddenInGame(true);
    }
    for (int32 I = 0; I < Puffs.Num(); ++I)
    {
        const bool bDust = I >= Smoke.Num();
        const int32 J = bDust ? I - Smoke.Num() : I;
        AActor* Card = bDust ? Dust[J].Get() : Smoke[J].Get();
        UMaterialInstanceDynamic* Material = Puffs[I];
        if (!IsValid(Card) || !Material) continue;
        const FTransform* Rest = Origins.Find(Card);
        if (!Rest) continue;
        if (bDust && DustAge >= .92f)
        {
            if (!Card->IsHidden()) Card->SetActorHiddenInGame(true);
            continue;
        }
        if (Card->IsHidden()) Card->SetActorHiddenInGame(false);
        FVector Position;
        float Opacity, Width, Height;
        if (bDust)
        {
            // A fast, low ring followed by slower curling wisps around the ankles.
            const float Age = FMath::Clamp((DustAge - .019f * (J%4)) / (.64f + .065f * (J%4)), 0.f, 1.f);
            const float Angle = 2.f * PI * J / Dust.Num() + .24f;
            const FVector Out = Side * FMath::Cos(Angle) + Front * FMath::Sin(Angle);
            const float Spread = 1.f - FMath::Square(1.f-Age);
            Position = LandingPoint - 18.5*Side - 7.5*Front + Out * ((41.f + (J%3)*15.f) * Spread)
                + Up * (7.f + 19.f*Age + (10.f + 4.f*(J%3))*FMath::Sin(PI*Age));
            Opacity = .97f * Ease(Age/.08f) * (1.f-Ease((Age-.24f)/.76f));
            Width = .61f + .86f*Spread;
            Height = Width * (.58f + (J%3)*.12f);
        }
        else if (J == 0)
        {
            // This tall card has a flowing core; it never detaches from the tear.
            Position = Rest->GetLocation() + 18.*Side + 8.*Front + 71.*Up;
            Opacity = .77f + .036f * FMath::Sin(2.3f*SmokeAge);
            Width = 1.16f;
            Height = 1.62f;
        }
        else
        {
            const float Phase = J%2 ? .25f*(J/2) + .113f : (J/2-1)/3.f;
            const float Age = FMath::Frac(SmokeAge / (J%2 ? 3.2f : 2.8f) + Phase);
            const float Curl = FMath::Sin(2.f*PI*Age + 1.8f*J);
            Position = Rest->GetLocation() + Up * ((J%2 ? 93.f : 149.f) * Age)
                + Side * (62.f*Age*Age + 12.f*Curl*Age) + Front * (5.f*Curl);
            Opacity = (J%2 ? .48f : .32f) * Ease(Age/.22f) * (1.f-Ease((Age-.43f)/.57f));
            Width = .298f + .76f * Age;
            Height = Width * (1.22f + .13f * Curl);
        }
        Material->SetScalarParameterValue(TEXT("Fade"), Opacity);
        Card->SetActorTransform(FTransform(Rest->GetRotation(), Position, FVector(Width, Height, 1.)));
    }
}
