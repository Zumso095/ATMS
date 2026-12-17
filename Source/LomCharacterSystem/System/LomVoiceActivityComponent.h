#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LomVoiceActivityComponent.generated.h"

namespace Audio { struct FPatchOutput; }
class APawn;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FLomVoiceActivityLevel, float, Level);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FLomVoiceActivityStopped);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FLomRemoteVoiceNoise, APawn*, Speaker, double, Level);

/** Measures the local OSS microphone stream while network voice is enabled. */
UCLASS(ClassGroup=(Audio), meta=(BlueprintSpawnableComponent))
class LOMCHARACTERSYSTEM_API ULomVoiceActivityComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ULomVoiceActivityComponent();

	/** Call on the local PlayerState after starting network voice. */
	UFUNCTION(BlueprintCallable, Category="Voice|Activity")
	bool StartMonitoring();

	UFUNCTION(BlueprintCallable, Category="Voice|Activity")
	void StopMonitoring();

	/** Normalized gameplay level, held through short pauses. */
	UFUNCTION(BlueprintPure, Category="Voice|Activity")
	float GetVoiceLevel() const { return VoiceLevel; }

	/** Latest RMS in dBFS, with silence at -100. */
	UFUNCTION(BlueprintPure, Category="Voice|Activity")
	float GetVoiceDecibels() const { return VoiceDecibels; }

	UFUNCTION(BlueprintPure, Category="Voice|Activity")
	bool IsVoiceActive() const { return bVoiceActive; }

	UPROPERTY(BlueprintAssignable, Category="Voice|Activity")
	FLomVoiceActivityLevel OnVoiceStarted;

	/** Periodic updates also serve as a heartbeat during steady speech. */
	UPROPERTY(BlueprintAssignable, Category="Voice|Activity")
	FLomVoiceActivityLevel OnVoiceLevelChanged;

	UPROPERTY(BlueprintAssignable, Category="Voice|Activity")
	FLomVoiceActivityStopped OnVoiceStopped;

	/** Server only, for remote players. Zero ends the noise on the previously reported pawn. */
	UPROPERTY(BlueprintAssignable, Category="Voice|Activity")
	FLomRemoteVoiceNoise OnRemoteVoiceNoise;

protected:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice|Activity", meta=(ClampMin="-99", ClampMax="-1"))
	float ThresholdDb = -40.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice|Activity", meta=(ClampMin="-98", ClampMax="0"))
	float FullLevelDb = -15.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice|Activity", meta=(ClampMin="0"))
	float ReleaseDelay = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice|Activity", meta=(ClampMin="0.05"))
	float UpdateInterval = 0.15f;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void ResetActivity();

	UFUNCTION(Server, Reliable)
	void ServerStartVoiceNoise(uint16 Phrase, uint8 Level);

	UFUNCTION(Server, Unreliable)
	void ServerUpdateVoiceNoise(uint16 Phrase, uint8 Level);

	UFUNCTION(Server, Reliable)
	void ServerStopVoiceNoise(uint16 Phrase);

	void ApplyRemoteLevel(uint8 Level);
	void ClearRemoteNoise();

	uint16 LocalPhrase = 0;
	uint16 RemotePhrase = 0;
	bool bRemotePhraseOpen = false;
	TWeakObjectPtr<APawn> RemoteSpeaker;
	FTimerHandle RemoteSilenceTimer;

	TSharedPtr<Audio::FPatchOutput, ESPMode::ThreadSafe> Microphone;
	TArray<float> Samples;
	float VoiceDecibels = -100.f;
	float VoiceLevel = 0.f;
	float SilenceSeconds = 0.f;
	float UpdateSeconds = 0.f;
	bool bVoiceActive = false;
};
