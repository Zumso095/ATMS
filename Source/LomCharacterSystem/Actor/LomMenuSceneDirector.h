#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "GameFramework/Actor.h"
#include "LomMenuSceneDirector.generated.h"

class UAnimSequence;
class UMaterialInstanceDynamic;
class USkeletalMeshComponent;
class UUserWidget;

namespace LomMenuMotion
{
    // Retargetable cubic with a finite settling time. No spring overshoot.
    struct FSoftMotion
    {
        float Update(float Goal, float Seconds, float Delta);
        float Value = 0.f;

    private:
        float Target = 0.f;
        float Velocity = 0.f;
        float Remaining = 0.f;
    };
}

// The proxy only sees a snapshot of local transforms. Scene objects stay on the game thread.
UCLASS(Transient)
class LOMCHARACTERSYSTEM_API ULomMenuPoseInstance : public UAnimInstance
{
    GENERATED_BODY()
public:
    TArray<FTransform> LocalPose;
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;
};

USTRUCT()
struct FLomMenuPerformer
{
    GENERATED_BODY()
    UPROPERTY(EditInstanceOnly)
    TObjectPtr<AActor> Actor;
    UPROPERTY(Transient)
    TObjectPtr<USkeletalMeshComponent> Mesh;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> Eyes;
    UPROPERTY(Transient)
    TObjectPtr<ULomMenuPoseInstance> Pose;

    TArray<FTransform> Rest;
    TArray<FTransform> WorldRest;
    FTransform Origin;
    FQuat RestFace = FQuat::Identity;
    FVector EyeInHead = FVector::ZeroVector;
    float Clock = 0.f;
    LomMenuMotion::FSoftMotion Glance;
    LomMenuMotion::FSoftMotion Attention;
};

namespace LomMenuMotion
{
    class FMenuPointerInput;

    struct FFallSample
    {
        FVector Hips;
        float Fraction;
    };

    FFallSample SampleFall(const FVector& Start, const FVector& Ground, const FVector& SideOffset, double Seconds);

    // A stroke starts at the first sample inside the action panel. Store the
    // length in panel heights, so resizing the window never changes progress.
    struct FPointerPath
    {
        void Sample(const FVector2D& Pixel, const FVector2D& Size, bool bReanchor = false);
        void Reset();
        void Poll(const FVector2D& Pixel, const FVector2D& Size, bool bHasEvents, bool bNewLayout);
        void RebaseMechanic() { MechanicStart = Length; }
        // On reentry start from the displayed pose. Only measured travel can trigger a fall.
        bool ConsumeTargets(float FullDistance, bool bOnRoof, float& Seated, float& Roof);
        bool ReachedBeforeExit(float FullDistance) const;
        bool HasExited() const { return bExited; }
        bool IsInside() const { return bInside; }
        float Progress(float FullDistance) const;
        float MechanicProgress(float FullDistance) const;

    private:
        FVector2D LastPixel = FVector2D::ZeroVector;
        double Length = 0.;
        double MechanicStart = 0.;
        FVector2D LastPoll = FVector2D::ZeroVector;
        double CompletedTravel = 0.;
        float SeatedAtEntry = 0.f;
        float RoofAtEntry = 0.f;
        bool bInside = false;
        bool bEntered = false;
        bool bExited = false;
    };

    struct FApproach
    {
        bool Update(FPointerPath& Path, float FullDistance, bool bRepairing, float Delta);
        FSoftMotion Seated;
        FSoftMotion Roof;
        bool bReturnRequested = false;

    private:
        bool bCommitted = false;
    };

    FTransform MenuWorld(const FLomMenuPerformer& Member, int32 Bone);
    void RotateWorld(FLomMenuPerformer& Member, FName Bone, const FQuat& Rotation);
    void KeepGrip(FLomMenuPerformer& Member, FName Hand, const FTransform& Grip);
}

UCLASS()
class LOMCHARACTERSYSTEM_API ALomMenuSceneDirector : public AActor
{
    GENERATED_BODY()
public:
    ALomMenuSceneDirector();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Tick(float DeltaSeconds) override;
private:
    UPROPERTY(EditInstanceOnly, Category="Scene")
    TArray<TObjectPtr<AActor>> Performers;
    UPROPERTY(EditInstanceOnly, Category="Scene")
    TArray<TObjectPtr<AActor>> Chair;
    UPROPERTY(EditInstanceOnly, Category="Scene")
    TArray<TObjectPtr<AActor>> PlayedCard;
    // Fans in the same order as the two seated players.
    UPROPERTY(EditInstanceOnly, Category="Scene")
    TArray<TObjectPtr<AActor>> CardFans;
    UPROPERTY(EditInstanceOnly, Category="Scene")
    TArray<TObjectPtr<AActor>> Welder;
    UPROPERTY(EditInstanceOnly, Category="Scene")
    TArray<TObjectPtr<AActor>> Sparks;
    UPROPERTY(EditInstanceOnly, Category="Scene")
    TSubclassOf<UUserWidget> MenuPanel;
    UPROPERTY(EditAnywhere, Category="Scene", meta=(ClampMin="0"))
    float RockDegrees = 6.f;
    UPROPERTY(EditAnywhere, Category="Scene", meta=(ClampMin="0"))
    float StepLength = 28.f;
    UPROPERTY(EditAnywhere, Category="Scene", meta=(ClampMin="0"))
    float ReactionInterval = 0.115f;
    // Cursor path from first contact to a missed step, in action-panel heights.
    UPROPERTY(EditAnywhere, Category="Scene|Pointer", meta=(ClampMin="0.05", UIMin="0.25", UIMax="3.0"))
    float ApproachPanelHeights = 1.5f;
    UPROPERTY(VisibleInstanceOnly, Transient, Category="Scene|Pointer")
    float Curiosity = 0.f;
    UPROPERTY(VisibleInstanceOnly, Transient, Category="Scene|Pointer")
    float MechanicApproach = 0.f;
    // All dependencies belong to this particular menu instance.
    UPROPERTY(EditInstanceOnly, Category="Scene|Mechanic")
    TObjectPtr<AActor> Ladder;
    UPROPERTY(EditInstanceOnly, Category="Scene|Mechanic")
    TObjectPtr<UAnimSequence> RoofWalk;
    UPROPERTY(EditInstanceOnly, Category="Scene|Mechanic")
    TObjectPtr<UAnimSequence> LadderClimb;
    UPROPERTY(EditInstanceOnly, Category="Scene|Mechanic")
    TObjectPtr<UAnimSequence> LadderLand;
    UPROPERTY(EditInstanceOnly, Category="Scene|Mechanic")
    TObjectPtr<UAnimSequence> Jump;
    UPROPERTY(EditInstanceOnly, Category="Scene|Mechanic")
    TArray<TObjectPtr<AActor>> Smoke;
    UPROPERTY(EditInstanceOnly, Category="Scene|Mechanic")
    TArray<TObjectPtr<AActor>> Dust;
    UPROPERTY(EditInstanceOnly, Category="Scene|Mechanic")
    TObjectPtr<AActor> GroundContact;
    UPROPERTY(EditInstanceOnly, Category="Scene")
    TObjectPtr<AActor> MenuCamera;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> EdgeFocus;
    float RestWidth = 0.f;
    float FocusAmount = 0.f;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMaterialInstanceDynamic>> Puffs;
    UPROPERTY(Transient)
    TArray<FLomMenuPerformer> CastMembers;
    TMap<AActor*, FTransform> Origins;
    TArray<TWeakObjectPtr<UUserWidget>> ActionPanels;
    TSharedPtr<LomMenuMotion::FMenuPointerInput> PointerInput;
    float RefreshTime = 0.f;
    bool bInsidePanel = false;
    bool bStartFall = false;
    LomMenuMotion::FApproach Approach;
    float RoundTime = 0.f;
    FVector2D Cursor = FVector2D::ZeroVector;
    FVector ViewOrigin = FVector::ZeroVector;
    FVector CursorRay = FVector::ZeroVector;
    bool bWelding = true;

    enum class EAction : uint8
    {
        Repair, Stumble, Drop, Impact, Stare,
        SpringUp, Scramble, Ascend, Vault, WalkHome, PickUp
    };
    EAction Action = EAction::Repair;
    float Elapsed = 0.f;
    float DustAge = 2.f;
    float SmokeAge = 0.f;
    float GazeWeight = 1.f;
    float Startle = 0.f;
    float Flinch = 0.f;
    FVector DepartureHip = FVector::ZeroVector;
    FVector LandingPoint = FVector::ZeroVector;
    FTransform Departure = FTransform::Identity;
    TArray<FTransform> DeparturePose;
    TArray<FTransform> ToolLowerPose;
    TArray<FTransform> LedgePose;
    TMap<const UAnimSequence*, TArray<int32>> BoneMap;
    void PrepareMechanic();
    void SetWelding(bool bOn);
    void BeginAction(EAction Next, FLomMenuPerformer& Member);
    void PoseApproach(FLomMenuPerformer& Member, float Amount);
    void PlaceWelder(FLomMenuPerformer& Member, const FTransform& Frame, float Lift, float Grip, bool bPickingUp);
    void MoveMechanic(FLomMenuPerformer& Member, float Delta);
    void PlayPose(FLomMenuPerformer& Member, UAnimSequence* Sequence, float Phase);
    void UpdateParticles(float Delta);
    void UpdateEdgeFocus(float Delta);
    void LeanIn(FLomMenuPerformer& Member, int32 Index);
    bool ReadMenu(float Delta);
    void StartPerformance();
    void Perform(int32 Index, float Delta);
};
