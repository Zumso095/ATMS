#include "AI/LomAIVoiceComponent.h"

#include "Engine/World.h"
#include "FMODAudioComponent.h"
#include "FMODBlueprintStatics.h"
#include "FMODEvent.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"

float FLomAIVoiceCue::Delay(bool bFirst) const
{
	const float Min = FMath::Max(bFirst ? 0.f : 0.1f, bFirst ? FirstDelayMin : IntervalMin);
	return FMath::FRandRange(Min, FMath::Max(Min, bFirst ? FirstDelayMax : IntervalMax));
}

float FLomAIVoiceCue::Cadence(float Concern) const
{
	return bRepeat && !bEmitGameplayNoise ? 1.f + FMath::Clamp(Concern, 0.f, 1.f) : 1.f;
}

void ULomAIVoiceComponent::SetConcern(float Normalized)
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return;
	const float Previous = Concern;
	Concern = FMath::Clamp(Normalized, 0.f, 1.f);
	if (Previous == Concern || !GetWorld()) return;
	const auto* Cue = FindCue(ActiveTag);
	if (!Cue || !Cue->bRepeat || Cue->bEmitGameplayNoise) return;
	// Preserve elapsed progress even when the sampling period is shorter than a call.
	const float Remaining = GetWorld()->GetTimerManager().GetTimerRemaining(Timer);
	if (Remaining > .01f) Schedule(Generation, Remaining * Cue->Cadence(Previous) / Cue->Cadence(Concern));
}

ULomAIVoiceComponent::ULomAIVoiceComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

const FLomAIVoiceCue* ULomAIVoiceComponent::FindCue(FGameplayTag Tag) const
{
	return Tag.IsValid() ? Cues.FindByPredicate([Tag](const FLomAIVoiceCue& Cue) { return Cue.Tag == Tag; }) : nullptr;
}

int32 ULomAIVoiceComponent::StartVoice(FGameplayTag Tag)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld()) return 0;
	const auto* Cue = FindCue(Tag);
	if (!Cue) return 0;
	StopVoice(Generation);
	Generation = Generation == MAX_int32 ? 1 : Generation + 1;
	ActiveTag = Tag;
	if (Cue->Event || Cue->bEmitGameplayNoise)
	{
		Schedule(Generation, Cue->Delay(true) / Cue->Cadence(Concern));
	}
	return Generation;
}

void ULomAIVoiceComponent::Schedule(int32 Token, float Seconds)
{
	// Defer the first pulse until BeginPlay bindings have been installed.
	auto Callback = FTimerDelegate::CreateUObject(this, &ULomAIVoiceComponent::Emit, Token);
	GetWorld()->GetTimerManager().SetTimer(Timer, Callback, FMath::Max(0.01f, Seconds), false);
}

void ULomAIVoiceComponent::Emit(int32 Token)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || Token != Generation) return;
	const auto* Cue = FindCue(ActiveTag);
	if (!Cue) return;
	if (Cue->bRepeat) Schedule(Token, FMath::Max(.1f, Cue->Delay(false) / Cue->Cadence(Concern)));
	if (Cue->Event && Cue->Volume > 0.f)
	{
		bSentAudio = true;
		MulticastPlayVoice(ActiveTag);
	}
	if (Cue->bEmitGameplayNoise) OnGameplayNoise.Broadcast();
}

void ULomAIVoiceComponent::StopVoice(int32 Token)
{
	if (!Token || Token != Generation || !ActiveTag.IsValid() || !GetOwner() || !GetOwner()->HasAuthority()) return;
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Timer);
	ActiveTag = FGameplayTag();
	if (bSentAudio) MulticastStopVoice();
	bSentAudio = false;
}

void ULomAIVoiceComponent::MulticastPlayVoice_Implementation(FGameplayTag Tag)
{
	if (GetNetMode() == NM_DedicatedServer || !GetOwner()) return;
	const auto* Cue = FindCue(Tag);
	auto* Root = GetOwner()->GetRootComponent();
	if (!Cue || !Cue->Event || !Root) return;
	StopLocal();
	UFMODAudioComponent* Audio = UFMODBlueprintStatics::PlayEventAttached(Cue->Event, Root, NAME_None,
		FVector::ZeroVector, EAttachLocation::KeepRelativeOffset, true, false, true);
	if (Audio)
	{
		Playing = Audio;
		Audio->Play();
		Audio->SetVolume(Cue->Volume);
	}
}

void ULomAIVoiceComponent::MulticastStopVoice_Implementation()
{
	StopLocal();
}

void ULomAIVoiceComponent::StopLocal()
{
	if (Playing.IsValid()) Playing->Stop();
	Playing.Reset();
}

void ULomAIVoiceComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Timer);
	ActiveTag = FGameplayTag();
	bSentAudio = false;
	StopLocal();
	Super::EndPlay(Reason);
}
