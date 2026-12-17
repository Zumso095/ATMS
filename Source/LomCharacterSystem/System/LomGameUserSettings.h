// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameUserSettings.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "LomGameUserSettings.generated.h"

/**
 * 
 */

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnFOVChangedSignature, float, NewValue);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnLomPushToTalkChanged);
DECLARE_MULTICAST_DELEGATE(FOnLomVoiceVolumeChanged);


class APlayerController;
class APlayerState;
class UAudioComponent;

UCLASS(BlueprintType)
class LOMCHARACTERSYSTEM_API ULomGameUserSettings : public UGameUserSettings
{
	GENERATED_BODY()
	

private: 

	UPROPERTY(Config)
	float MasterVolume = 1.0f;

	UPROPERTY(Config)
	float MusicVolume = 1.0f;

	UPROPERTY(Config)
	float SFXVolume = 1.0f;

	UPROPERTY(Config)
	float AmbienceVolume = 1.0f;

	UPROPERTY(Config)
	float UIVolume = 1.0f;

	UPROPERTY(Config)
	float VoiceChatVolume = 1.0f;

	UPROPERTY(Config)
	bool bPushToTalkEnabled = false;

	UPROPERTY(Config)
	bool bMotionBlurEnabled = true;

	UPROPERTY(Config)
	float FieldOfView = 90.0f;

public: 

	virtual void ApplyNonResolutionSettings() override;

	UFUNCTION(BlueprintCallable)
	void SetMotionBlurEnabled(bool bEnabled);

	UFUNCTION(BlueprintCallable)
	void SetMasterVolume(float Volume);

	UFUNCTION(BlueprintCallable)
	void SetMusicVolume(float Volume);

	UFUNCTION(BlueprintCallable)
	void SetSFXVolume(float Volume);

	UFUNCTION(BlueprintCallable)
	void SetAmbienceVolume(float Volume);

	UFUNCTION(BlueprintCallable)
	void SetUIVolume(float Volume);

	UFUNCTION(BlueprintPure, Category="Voice")
	float GetVoiceChatVolume() const { return FMath::Clamp(VoiceChatVolume, 0.f, 1.f); }

	UFUNCTION(BlueprintCallable, Category="Voice")
	void SetVoiceChatVolume(float Volume);

	UFUNCTION(BlueprintPure, Category="Voice")
	bool IsPushToTalkEnabled() const { return bPushToTalkEnabled; }

	UFUNCTION(BlueprintCallable, Category="Voice")
	void SetPushToTalkEnabled(bool bEnabled);

	UPROPERTY(BlueprintAssignable, Category="Voice")
	FOnLomPushToTalkChanged OnPushToTalkChanged;

	FOnLomVoiceVolumeChanged OnVoiceVolumeChanged;

	UFUNCTION(BlueprintCallable)
	void ApplyFieldOfView(APlayerController* PlayerController) const;

	UFUNCTION(BlueprintCallable)
	void SetFieldOfView(float Value, APlayerController* PlayerController);

	UPROPERTY(BlueprintAssignable)
	FOnFOVChangedSignature OnFOVChanged;


	UFUNCTION(BlueprintCallable, BlueprintPure)
	const bool GetMotionBlurEnabled() { return bMotionBlurEnabled; };

	UFUNCTION(BlueprintCallable, BlueprintPure)
	const float GetFieldOfView() { return FieldOfView; };

	UFUNCTION(BlueprintCallable, BlueprintPure)
	const float GetMusicVolume() { return MusicVolume; };

	UFUNCTION(BlueprintCallable, BlueprintPure)
	const float GetMasterVolume() { return MasterVolume; };

	UFUNCTION(BlueprintCallable, BlueprintPure)
	const float GetAnbienceVolume() { return AmbienceVolume; };

	UFUNCTION(BlueprintCallable, BlueprintPure)
	const float GetUIVolume() { return UIVolume; };

	UFUNCTION(BlueprintCallable, BlueprintPure)
	const float GetSFXVolume() { return SFXVolume; };

	UFUNCTION(BlueprintCallable)
	void ApplyAidioSettings();

	UFUNCTION(BlueprintCallable)
	void ApplyMotionBlurSettings();

private: 




};

// Listener-local mix. Keep preferences across pawn changes and seamless travel.
UCLASS()
class LOMCHARACTERSYSTEM_API ULomVoiceMixSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category="Voice")
	void ApplyTalkerVolume(APlayerState* Speaker, UAudioComponent* Audio, float BaseVolume);

	UFUNCTION(BlueprintPure, Category="Voice")
	float GetPlayerVoiceVolume(APlayerState* Speaker) const;

	UFUNCTION(BlueprintCallable, Category="Voice")
	void SetPlayerVoiceVolume(APlayerState* Speaker, float Multiplier);

	UFUNCTION(BlueprintCallable, Category="Voice")
	void ResetPlayerVoiceVolume(APlayerState* Speaker);

private:
	struct FVoiceOutput
	{
		TWeakObjectPtr<UAudioComponent> Audio;
		float BaseVolume = 1.f;
	};

	void RefreshVolumes();
	void OnWorldBeginTearDown(UWorld* World);
	void OnMapLoaded(UWorld* World);
	TMap<FString, float> PlayerVolumes;
	TMap<FString, FVoiceOutput> Outputs;
	TWeakObjectPtr<ULomGameUserSettings> Settings;
};
