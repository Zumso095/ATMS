// Fill out your copyright notice in the Description page of Project Settings.


#include "System/LomGameUserSettings.h"
#include "HAL/IConsoleManager.h"

#include "FMODStudioModule.h"
#include "fmod_studio.hpp"

#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "VoipListenerSynthComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogLomVoiceMix, Log, All);

namespace
{
	FMOD::Studio::System* GetRuntimeStudioSystem()
	{
		if (!IFMODStudioModule::IsAvailable())
		{
			return nullptr;
		}

		return IFMODStudioModule::Get().GetStudioSystem(EFMODSystemContext::Runtime);
	}

    void ApplyBusVolume(FMOD::Studio::System* StudioSystem, const TCHAR* BusPath, float Volume)
    {
        if (!StudioSystem)
        {
            return;
        }

        FMOD::Studio::Bus* Bus = nullptr;

        const FMOD_RESULT GetResult = StudioSystem->getBus(TCHAR_TO_UTF8(BusPath), &Bus);

        if (GetResult != FMOD_OK || !Bus)
        {
            UE_LOG(LogTemp, Warning, TEXT("FMOD: Failed get Bus '%s'. Result: %d"), BusPath, static_cast<int32>(GetResult));
            return;
        }

        const FMOD_RESULT VolumeResult = Bus->setVolume(FMath::Clamp(Volume, 0.0f, 1.0f));
        if (VolumeResult != FMOD_OK)
        {
            UE_LOG(LogTemp, Warning, TEXT("FMOD: Failed set volume for Bus '%s'. Result: %d"), BusPath, static_cast<int32>(VolumeResult));
        }
    }

    void ApplySingleBusVolume(const TCHAR* BusPath, float Volume)
    {
        FMOD::Studio::System* StudioSystem = GetRuntimeStudioSystem();

        if (!StudioSystem)
        {
            return;
        }

        ApplyBusVolume(StudioSystem, BusPath, Volume);
    }
}

void ULomGameUserSettings::ApplyNonResolutionSettings()
{
	Super::ApplyNonResolutionSettings();
	OnVoiceVolumeChanged.Broadcast();
	OnPushToTalkChanged.Broadcast();
	ApplyMotionBlurSettings();
    ApplyAidioSettings();


}

void ULomGameUserSettings::SetMotionBlurEnabled(bool bEnabled)
{
	bMotionBlurEnabled = bEnabled;
}

void ULomGameUserSettings::SetMasterVolume(float Volume)
{
	MasterVolume = Volume;

    ApplySingleBusVolume(TEXT("bus:/MASTER"), MasterVolume);
}

void ULomGameUserSettings::SetMusicVolume(float Volume)
{
	MusicVolume = Volume;

    ApplySingleBusVolume(TEXT("bus:/MASTER/MUSIC"), MusicVolume);
}

void ULomGameUserSettings::SetSFXVolume(float Volume)
{
	SFXVolume = Volume;

    ApplySingleBusVolume(TEXT("bus:/MASTER/SFX"), SFXVolume);
}

void ULomGameUserSettings::SetAmbienceVolume(float Volume)
{
	AmbienceVolume = Volume;

    ApplySingleBusVolume(TEXT("bus:/MASTER/AMBIENCE"), AmbienceVolume);
}

void ULomGameUserSettings::SetUIVolume(float Volume)
{
	UIVolume = Volume;

    ApplySingleBusVolume(TEXT("bus:/MASTER/UI"), UIVolume);
}

void ULomGameUserSettings::SetVoiceChatVolume(float Volume)
{
	const float NewVolume = FMath::Clamp(Volume, 0.f, 1.f);
	if (VoiceChatVolume != NewVolume)
	{
		VoiceChatVolume = NewVolume;
		OnVoiceVolumeChanged.Broadcast();
	}
}

void ULomGameUserSettings::SetPushToTalkEnabled(bool bEnabled)
{
	if (bPushToTalkEnabled != bEnabled)
	{
		bPushToTalkEnabled = bEnabled;
		OnPushToTalkChanged.Broadcast();
	}
}

void ULomGameUserSettings::ApplyFieldOfView(APlayerController* PlayerController) const
{
    /*if (!IsValid(PlayerController))
    {
        return;
    }

    APlayerCameraManager* CameraManager =
        PlayerController->PlayerCameraManager;

    if (!IsValid(CameraManager))
    {
        return;
    }

    CameraManager->SetFOV(FieldOfView);*/

    OnFOVChanged.Broadcast(FieldOfView);

}

void ULomGameUserSettings::SetFieldOfView(float Value, APlayerController* PlayerController)
{
    FieldOfView = Value;
    ApplyFieldOfView(PlayerController);
}

void ULomGameUserSettings::ApplyAidioSettings()
{
    FMOD::Studio::System* StudioSystem = GetRuntimeStudioSystem();

    if (!StudioSystem)
    {
        return;
    }

    ApplyBusVolume(StudioSystem, TEXT("bus:/MASTER"), MasterVolume);
    ApplyBusVolume(StudioSystem, TEXT("bus:/MASTER/MUSIC"), MusicVolume);
    ApplyBusVolume(StudioSystem, TEXT("bus:/MASTER/SFX"), SFXVolume);
    ApplyBusVolume(StudioSystem, TEXT("bus:/MASTER/AMBIENCE"), AmbienceVolume);
    ApplyBusVolume(StudioSystem, TEXT("bus:/MASTER/UI"), UIVolume);

}

void ULomGameUserSettings::ApplyMotionBlurSettings()
{
	if (IConsoleVariable* MotionBlurQuality = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality")))
	{
		MotionBlurQuality->Set(bMotionBlurEnabled ? 3 : 0, ECVF_SetByGameSetting);
	}
}

namespace
{
	FString VoicePlayerKey(const APlayerState* Speaker)
	{
		return IsValid(Speaker) && Speaker->GetUniqueId().IsValid()
			? Speaker->GetUniqueId().ToString() : FString();
	}
}

void ULomVoiceMixSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Settings = Cast<ULomGameUserSettings>(GEngine->GetGameUserSettings());
	if (Settings.IsValid())
	{
		Settings->OnVoiceVolumeChanged.AddUObject(this, &ThisClass::RefreshVolumes);
	}
	FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &ThisClass::OnWorldBeginTearDown);
	FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &ThisClass::OnMapLoaded);
}

void ULomVoiceMixSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldBeginTearDown.RemoveAll(this);
	FCoreUObjectDelegates::PostLoadMapWithWorld.RemoveAll(this);
	if (Settings.IsValid())
	{
		Settings->OnVoiceVolumeChanged.RemoveAll(this);
	}
	Outputs.Reset();
	PlayerVolumes.Reset();
	Super::Deinitialize();
}

void ULomVoiceMixSubsystem::OnWorldBeginTearDown(UWorld* World)
{
	if (!World || World->GetGameInstance() != GetGameInstance() || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	// OSS creates transient listeners without an owning actor. Its post-load reset runs
	// after the old scene has been released, including on the first leg of seamless travel.
	TArray<TWeakObjectPtr<UVoipListenerSynthComponent>> Listeners;
	for (TObjectIterator<UVoipListenerSynthComponent> It; It; ++It)
	{
		UVoipListenerSynthComponent* Listener = *It;
		if (IsValid(Listener) && Listener->GetOuter() == GetTransientPackage()
			&& Listener->IsRegistered() && Listener->GetWorld() == World)
		{
			Listeners.Add(Listener);
		}
	}

	int32 RemovedOutputs = 0;
	for (auto It = Outputs.CreateIterator(); It; ++It)
	{
		const UAudioComponent* Audio = It.Value().Audio.Get();
		if (!Audio || Audio->GetWorld() == World)
		{
			It.RemoveCurrent();
			++RemovedOutputs;
		}
	}

	int32 ReleasedListeners = 0;
	int32 UnregisteredAudio = 0;
	for (const TWeakObjectPtr<UVoipListenerSynthComponent>& WeakListener : Listeners)
	{
		UVoipListenerSynthComponent* Listener = WeakListener.Get();
		if (!Listener || Listener->IsBeingDestroyed() || !Listener->IsRegistered() || Listener->GetWorld() != World)
		{
			continue;
		}

		UAudioComponent* Audio = Listener->GetAudioComponent();
		if (IsValid(Audio) && Audio->IsRegistered() && Audio->GetWorld() != World)
		{
			UE_LOG(LogLomVoiceMix, Warning, TEXT("Skipping VOIP listener %s with audio registered in a different world"),
				*Listener->GetName());
			continue;
		}

		Listener->Stop();
		if (IsValid(Audio) && Audio->IsRegistered())
		{
			Audio->UnregisterComponent();
			++UnregisteredAudio;
		}

		// DestroyComponent unregisters the synth and invalidates the OSS weak reference.
		// Leave packet stream shutdown to the listener's own destruction path.
		Listener->DestroyComponent();
		++ReleasedListeners;
	}

	UE_LOG(LogLomVoiceMix, Log, TEXT("VOIP teardown | World=%s Listeners=%d Audio=%d Outputs=%d"),
		*World->GetName(), ReleasedListeners, UnregisteredAudio, RemovedOutputs);
}

void ULomVoiceMixSubsystem::OnMapLoaded(UWorld* World)
{
	// Returning to the offline menu ends the session. Lobby and match are networked.
	if (World && World->GetGameInstance() == GetGameInstance() && World->GetNetMode() == NM_Standalone)
	{
		Outputs.Reset();
		PlayerVolumes.Reset();
	}
}

float ULomVoiceMixSubsystem::GetPlayerVoiceVolume(APlayerState* Speaker) const
{
	const float* Value = PlayerVolumes.Find(VoicePlayerKey(Speaker));
	return Value ? *Value : 1.f;
}

void ULomVoiceMixSubsystem::SetPlayerVoiceVolume(APlayerState* Speaker, float Multiplier)
{
	const FString Key = VoicePlayerKey(Speaker);
	if (Key.IsEmpty())
	{
		return;
	}
	if (Multiplier == 1.f)
	{
		PlayerVolumes.Remove(Key);
	}
	else
	{
		PlayerVolumes.Add(Key, FMath::Clamp(Multiplier, 0.f, 2.f));
	}
	RefreshVolumes();
}

void ULomVoiceMixSubsystem::ResetPlayerVoiceVolume(APlayerState* Speaker)
{
	SetPlayerVoiceVolume(Speaker, 1.f);
}

void ULomVoiceMixSubsystem::ApplyTalkerVolume(APlayerState* Speaker, UAudioComponent* Audio, float BaseVolume)
{
	if (!IsValid(Audio))
	{
		return;
	}
	const FString Key = VoicePlayerKey(Speaker);
	FVoiceOutput& Output = Outputs.FindOrAdd(Key);
	Output.Audio = Audio;
	Output.BaseVolume = FMath::Max(BaseVolume, 0.f);
	RefreshVolumes();
}

void ULomVoiceMixSubsystem::RefreshVolumes()
{
	const float VoiceVolume = Settings.IsValid() ? Settings->GetVoiceChatVolume() : 1.0f;
	for (auto It = Outputs.CreateIterator(); It; ++It)
	{
		UAudioComponent* Audio = It.Value().Audio.Get();
		if (!Audio)
		{
			It.RemoveCurrent();
			continue;
		}
		const float* PlayerVolume = PlayerVolumes.Find(It.Key());
		Audio->SetVolumeMultiplier(It.Value().BaseVolume * VoiceVolume * (PlayerVolume ? *PlayerVolume : 1.f));
	}
}

