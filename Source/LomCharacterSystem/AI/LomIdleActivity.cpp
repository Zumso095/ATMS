#include "AI/LomIdleActivity.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "MotionWarpingComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"

const FLomActivityClip* FLomActivityClip::FindForSkeleton(TConstArrayView<FLomActivityClip> Clips, const USkeleton* Skeleton)
{
	if (!Skeleton) return nullptr;
	for (const FLomActivityClip& Entry : Clips)
	{
		const UAnimSequenceBase* Asset = Entry.Montage ? static_cast<UAnimSequenceBase*>(Entry.Montage.Get()) : Entry.Sequence.Get();
		if (IsValid(Asset) && Asset->GetSkeleton() == Skeleton && Entry.Length() > 0.f)
		{
			return &Entry;
		}
	}
	return nullptr;
}

float FLomActivityClip::Length() const
{
	return Montage ? Montage->GetPlayLength() : (Sequence ? Sequence->GetPlayLength() : 0.f);
}

float FLomActivityClip::Position(double Elapsed) const
{
	const double Duration = Length();
	if (Duration <= 0.) return 0.f;
	const double Time = FMath::Max(0., Elapsed) * FMath::Max(0.01f, PlayRate);
	return float(bLoop ? FMath::Fmod(Time, Duration) : FMath::Min(Time, Duration));
}

double ULomIdleActivityComponent::AnimationTime(const UWorld* World)
{
	if (!World) return 0.;
	const auto* State = World->GetGameState();
	return State ? State->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
}

ULomIdleActivityComponent::ULomIdleActivityComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void ULomIdleActivityComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ULomIdleActivityComponent, CurrentActivity);
	DOREPLIFETIME(ULomIdleActivityComponent, Playback);
}

FGameplayTag ULomIdleActivityComponent::GetIdleActivity(const AActor* Actor)
{
	const auto* Component = IsValid(Actor) ? Actor->FindComponentByClass<ULomIdleActivityComponent>() : nullptr;
	return Component ? Component->CurrentActivity : FGameplayTag();
}

void ULomIdleActivityComponent::OnRep_Activity(FGameplayTag Previous)
{
	OnActivityChanged.Broadcast(Previous, CurrentActivity);
}

bool ULomIdleActivityComponent::CanUse(const FLomIdleOption& Option, double Now) const
{
	return Option.Activity.IsValid() && Option.Weight > 0.f && Now >= ReadyAt.FindRef(Option.Activity);
}

void ULomIdleActivityComponent::DelayActivity(FGameplayTag Activity, double Until)
{
	double& Time = ReadyAt.FindOrAdd(Activity);
	Time = FMath::Max(Time, Until);
}

uint32 ULomIdleActivityComponent::BeginActivity(const FLomIdleOption& Option, double Now)
{
	DelayActivity(Option.Activity, Now + Option.Cooldown);
	LastChoice = Option.Activity;
	return ShowActivity(Option.Activity, Option.Animations, Option.Completion);
}

uint32 ULomIdleActivityComponent::ShowActivity(FGameplayTag Activity, TConstArrayView<FLomActivityClip> Animations,
	ELomActivityEnd Completion, FName WarpName)
{
	const uint32 Token = ++Generation;
	EndMode = Completion;
	Result = ELomActivityResult::Running;
	ExitBlend = 0.f;
	Playback = FLomActivityPlayback();
	if (AActor* Owner = GetOwner(); Owner && !Animations.IsEmpty())
	{
		const auto* Character = Cast<ACharacter>(Owner);
		const auto* Mesh = Character ? Character->GetMesh() : Owner->FindComponentByClass<USkeletalMeshComponent>();
		const auto* Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		if (const auto* Match = FLomActivityClip::FindForSkeleton(Animations, Asset ? Asset->GetSkeleton() : nullptr))
		{
			Playback.Clip = *Match;
			if (Completion == ELomActivityEnd::MontageCompleted) Playback.Clip.bLoop = false;
			if (InteractionTarget.IsSet() && !WarpName.IsNone())
			{
				const bool bNeedsWarp = Match->Montage ? Match->Montage->HasRootMotion() :
					Match->Sequence && Match->Sequence->HasRootMotion();
				if (bNeedsWarp && (!Character || !Character->FindComponentByClass<UMotionWarpingComponent>()))
				{
					// Fail before publishing a playback token, including on a headless server.
					StopPlayback();
					Playback = FLomActivityPlayback();
					const FGameplayTag Previous = CurrentActivity;
					CurrentActivity = FGameplayTag();
					Result = ELomActivityResult::Failed;
					if (Previous.IsValid()) OnRep_Activity(Previous);
					return Token;
				}
				Playback.WarpTransform = InteractionTarget.GetValue();
				Playback.WarpName = WarpName;
			}
			Playback.StartTime = AnimationTime(GetWorld());
			Playback.Generation = Token;
		}
	}
	const FGameplayTag Old = CurrentActivity;
	CurrentActivity = Activity;
	OnRep_Playback();
	if (Completion == ELomActivityEnd::MontageCompleted && !PlayingMontage.IsValid())
	{
		Result = ELomActivityResult::Failed;
	}
	OnRep_Activity(Old);
	return Token;
}

void ULomIdleActivityComponent::StopActivity(uint32 Token)
{
	if (Token == Generation && CurrentActivity.IsValid())
	{
		const FGameplayTag Previous = CurrentActivity;
		CurrentActivity = FGameplayTag();
		ExitBlend = PlayingMontage.IsValid() ? StopBlend : 0.f;
		StopPlayback();
		Playback = FLomActivityPlayback();
#if WITH_GAMEPLAY_DEBUGGER
		DebugRemaining = -1.f;
#endif
		OnRep_Activity(Previous);
	}
}

ELomActivityResult ULomIdleActivityComponent::Poll(uint32 Token, float Remaining) const
{
	if (Token != Generation || !CurrentActivity.IsValid()) return ELomActivityResult::Failed;
	if (Result != ELomActivityResult::Running) return Result;
	if (Remaining > 0.f) return ELomActivityResult::Running;
	return EndMode == ELomActivityEnd::Duration ? ELomActivityResult::Succeeded : ELomActivityResult::Failed;
}

bool ULomIdleActivityComponent::CompleteActivity(int64 Token, bool bSuccess)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || EndMode != ELomActivityEnd::ExternalEvent ||
		Token <= 0 || Token != GetActivityToken() || Result != ELomActivityResult::Running) return false;
	Result = bSuccess ? ELomActivityResult::Succeeded : ELomActivityResult::Failed;
	return true;
}

void ULomIdleActivityComponent::OnRep_Playback()
{
	StopPlayback();
	const auto& Clip = Playback.Clip;
	if (!Playback.Generation || !GetOwner() || Clip.Length() <= 0.f) return;
	auto* Character = Cast<ACharacter>(GetOwner());
	auto* Mesh = Character ? Character->GetMesh() : GetOwner()->FindComponentByClass<USkeletalMeshComponent>();
	auto* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	if (!Anim) return;
	const float Position = Clip.Position(AnimationTime(GetWorld()) - Playback.StartTime);
	if (!Clip.bLoop && Position >= Clip.Length()) return;
	UAnimMontage* Montage = Clip.Montage;
	if (!Montage)
	{
		Montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(Clip.Sequence, TEXT("DefaultSlot"),
			Clip.BlendIn, Clip.BlendOut, 1.f, Clip.bLoop ? 1000 : 1);
	}
	if (!Montage) return;
	if (Character && !Playback.WarpName.IsNone() && Montage->HasRootMotion())
	{
		auto* Warping = Character->FindComponentByClass<UMotionWarpingComponent>();
		// A root-motion interaction needs an authored warp component on this character.
		if (!Warping)
		{
			Result = ELomActivityResult::Failed;
			return;
		}
		WarpComponent = Warping;
		ActiveWarp = Playback.WarpName;
		Warping->AddOrUpdateWarpTargetFromTransform(ActiveWarp, Playback.WarpTransform);
	}
	if (Anim->Montage_Play(Montage, FMath::Max(0.01f, Clip.PlayRate), EMontagePlayReturnType::MontageLength, Position, false) <= 0.f)
	{
		StopPlayback();
		return;
	}
	PlayingInstance = Anim;
	PlayingMontage = Montage;
	StopBlend = Clip.BlendOut;
	FOnMontageEnded Handler;
	Handler.BindUObject(this, &ULomIdleActivityComponent::MontageEnded, Playback.Generation);
	Anim->Montage_SetEndDelegate(Handler, Montage);
}

void ULomIdleActivityComponent::MontageEnded(UAnimMontage* Montage, bool bInterrupted, uint32 Token)
{
	if (Token != Playback.Generation || Montage != PlayingMontage.Get()) return;
	PlayingMontage.Reset();
	PlayingInstance.Reset();
	if (bInterrupted) Result = ELomActivityResult::Failed;
	else if (EndMode == ELomActivityEnd::MontageCompleted) Result = ELomActivityResult::Succeeded;
}

void ULomIdleActivityComponent::StopPlayback()
{
	UAnimMontage* Montage = PlayingMontage.Get();
	PlayingMontage.Reset();
	if (Montage && PlayingInstance.IsValid() && PlayingInstance->Montage_IsActive(Montage))
	{
		PlayingInstance->Montage_Stop(StopBlend, Montage);
	}
	PlayingInstance.Reset();
	if (WarpComponent.IsValid()) WarpComponent->RemoveWarpTarget(ActiveWarp);
	WarpComponent.Reset();
	ActiveWarp = NAME_None;
}

void ULomIdleActivityComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	StopPlayback();
	Super::EndPlay(Reason);
}
