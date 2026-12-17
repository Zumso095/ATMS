#include "System/LomVoiceActivityComponent.h"

#include "DSP/MultithreadedPatching.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Interfaces/VoiceInterface.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemUtils.h"
#include "TimerManager.h"

namespace
{
	uint8 QuantizeVoiceLevel(float Level)
	{
		// Reserve zero for an explicit stop, even for speech just above the threshold.
		return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Level * 255.f), 1, 255));
	}
}

ULomVoiceActivityComponent::ULomVoiceActivityComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.bAllowTickOnDedicatedServer = false;
	PrimaryComponentTick.TickInterval = 0.05f;
}

bool ULomVoiceActivityComponent::StartMonitoring()
{
	const APlayerState* PlayerState = Cast<APlayerState>(GetOwner());
	const APlayerController* Controller = PlayerState ? Cast<APlayerController>(PlayerState->GetOwner()) : nullptr;
	if (!Controller || !Controller->IsLocalController())
	{
		StopMonitoring();
		return false;
	}

	if (Microphone.IsValid())
	{
		return true;
	}

	IOnlineSubsystem* Subsystem = Online::GetSubsystem(GetWorld());
	const IOnlineVoicePtr Voice = Subsystem ? Subsystem->GetVoiceInterface() : nullptr;
	if (!Voice.IsValid())
	{
		return false;
	}

	// Keep one patch for the entire transmission. Each call creates a new reader.
	Microphone = Voice->GetMicrophoneOutput();
	SetComponentTickEnabled(Microphone.IsValid());
	return Microphone.IsValid();
}

void ULomVoiceActivityComponent::StopMonitoring()
{
	SetComponentTickEnabled(false);
	Microphone.Reset();
	Samples.Reset();
	VoiceDecibels = -100.f;
	ResetActivity();
}

void ULomVoiceActivityComponent::ResetActivity()
{
	const bool bWasActive = bVoiceActive;
	bVoiceActive = false;
	VoiceLevel = 0.f;
	SilenceSeconds = 0.f;
	UpdateSeconds = 0.f;
	if (bWasActive)
	{
		if (IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed() && GetOwner()->GetNetMode() == NM_Client)
		{
			ServerStopVoiceNoise(LocalPhrase);
		}
		OnVoiceStopped.Broadcast();
	}
}

void ULomVoiceActivityComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Microphone.IsValid())
	{
		return;
	}

	// A newly created patch can remain pending until the first capture buffer arrives.
	const int32 Available = Microphone->GetNumSamplesAvailable();
	Samples.SetNumUninitialized(Available, EAllowShrinking::No);
	const int32 Count = Available > 0 ? Microphone->PopAudio(Samples.GetData(), Available, true) : 0;
	float Energy = 0.f;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Energy += FMath::Square(Samples[Index]);
	}
	const float MeanSquare = Count > 0 ? Energy / Count : 0.f;
	VoiceDecibels = 10.f * FMath::LogX(10.f, FMath::Clamp(MeanSquare, 1.e-10f, 1.f));

	if (VoiceDecibels > ThresholdDb)
	{
		SilenceSeconds = 0.f;
		const float Range = FMath::Max(FullLevelDb - ThresholdDb, 1.f);
		const float Level = FMath::Clamp((VoiceDecibels - ThresholdDb) / Range, 0.f, 1.f);
		if (!bVoiceActive)
		{
			bVoiceActive = true;
			VoiceLevel = Level;
			if (GetOwner()->GetNetMode() == NM_Client)
			{
				++LocalPhrase;
				ServerStartVoiceNoise(LocalPhrase, QuantizeVoiceLevel(VoiceLevel));
			}
			OnVoiceStarted.Broadcast(VoiceLevel);
			return;
		}
		VoiceLevel = FMath::FInterpTo(VoiceLevel, Level, DeltaTime, 12.f);
	}
	else
	{
		if (!bVoiceActive)
		{
			return;
		}
		SilenceSeconds += DeltaTime;
		if (SilenceSeconds >= ReleaseDelay)
		{
			ResetActivity();
			return;
		}
	}

	UpdateSeconds += DeltaTime;
	if (UpdateSeconds >= UpdateInterval)
	{
		UpdateSeconds = 0.f;
		if (GetOwner()->GetNetMode() == NM_Client)
		{
			ServerUpdateVoiceNoise(LocalPhrase, QuantizeVoiceLevel(VoiceLevel));
		}
		OnVoiceLevelChanged.Broadcast(VoiceLevel);
	}
}

void ULomVoiceActivityComponent::ServerStartVoiceNoise_Implementation(uint16 Phrase, uint8 Level)
{
	if (Level == 0 || (bRemotePhraseOpen && RemotePhrase == Phrase))
	{
		return;
	}
	if (bRemotePhraseOpen)
	{
		ClearRemoteNoise();
	}
	RemotePhrase = Phrase;
	bRemotePhraseOpen = true;
	ApplyRemoteLevel(Level);
}

void ULomVoiceActivityComponent::ServerUpdateVoiceNoise_Implementation(uint16 Phrase, uint8 Level)
{
	// An unreliable sample can arrive after the reliable stop or during a later phrase.
	if (bRemotePhraseOpen && RemotePhrase == Phrase && Level > 0)
	{
		ApplyRemoteLevel(Level);
	}
}

void ULomVoiceActivityComponent::ServerStopVoiceNoise_Implementation(uint16 Phrase)
{
	if (bRemotePhraseOpen && RemotePhrase == Phrase)
	{
		bRemotePhraseOpen = false;
		ClearRemoteNoise();
	}
}

void ULomVoiceActivityComponent::ApplyRemoteLevel(uint8 Level)
{
	const APlayerState* State = Cast<APlayerState>(GetOwner());
	const APlayerController* Controller = State ? Cast<APlayerController>(State->GetOwner()) : nullptr;
	APawn* Speaker = State ? State->GetPawn() : nullptr;
	if (!Controller || Controller->IsLocalController() || !IsValid(Speaker) || Controller->GetPawn() != Speaker)
	{
		ClearRemoteNoise();
		return;
	}

	if (RemoteSpeaker.IsValid() && RemoteSpeaker.Get() != Speaker)
	{
		ClearRemoteNoise();
	}
	RemoteSpeaker = Speaker;
	// A gap silences the pawn. A matching heartbeat may resume the still-open phrase.
	GetWorld()->GetTimerManager().SetTimer(RemoteSilenceTimer, this,
		&ULomVoiceActivityComponent::ClearRemoteNoise, 1.f, false);
	OnRemoteVoiceNoise.Broadcast(Speaker, static_cast<double>(Level) / 255.0);
}

void ULomVoiceActivityComponent::ClearRemoteNoise()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RemoteSilenceTimer);
	}
	APawn* Speaker = RemoteSpeaker.Get();
	RemoteSpeaker.Reset();
	if (Speaker)
	{
		OnRemoteVoiceNoise.Broadcast(Speaker, 0.0);
	}
}

void ULomVoiceActivityComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopMonitoring();
	bRemotePhraseOpen = false;
	ClearRemoteNoise();
	Super::EndPlay(EndPlayReason);
}
