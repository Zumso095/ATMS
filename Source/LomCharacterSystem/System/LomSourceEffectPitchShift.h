#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundEffectSource.h"
#include "LomSourceEffectPitchShift.generated.h"

UENUM(BlueprintType)
enum class ELomPitchModulationType : uint8
{
	Sine,
	Random
};

USTRUCT(BlueprintType)
struct LOMCHARACTERSYSTEM_API FLomSourceEffectPitchShiftSettings
{
	GENERATED_BODY()

	/** Pitch change without changing the playback rate. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pitch Shift", meta=(ClampMin="-12", ClampMax="12"))
	float Semitones = 0.0f;

	/** Longer windows favor low voices at the cost of more delay. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pitch Shift", meta=(DisplayName="Delay Length", Units="ms", ClampMin="10", ClampMax="100"))
	float DelayLengthMs = 40.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pitch Shift", meta=(ClampMin="0", ClampMax="1"))
	float WetLevel = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pitch Shift", meta=(ClampMin="0", ClampMax="1"))
	float DryLevel = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modulation")
	bool bEnableModulation = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modulation", meta=(EditCondition="bEnableModulation"))
	ELomPitchModulationType ModulationType = ELomPitchModulationType::Random;

	/** Maximum deviation above or below the base pitch, in semitones. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modulation", meta=(EditCondition="bEnableModulation", ClampMin="0", ClampMax="12"))
	float DepthSemitones = 7.0f;

	/** Sine cycles or new random targets per second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modulation", meta=(EditCondition="bEnableModulation", ClampMin="0.1", ClampMax="20", Units="Hz"))
	float FrequencyHz = 6.0f;

	/** Maximum attenuation of the wet signal in percent. 50% varies gain from 0.5 to 1.0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modulation", meta=(EditCondition="bEnableModulation", DisplayName="Amplitude Modulation (%)", ClampMin="0", ClampMax="100"))
	float AmplitudeModulation = 0.0f;

	/** Fraction of each random interval spent gliding to the next pitch. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modulation", meta=(EditCondition="bEnableModulation && ModulationType == ELomPitchModulationType::Random", ClampMin="0", ClampMax="1"))
	float Smoothness = 0.4f;
};

class LOMCHARACTERSYSTEM_API FLomSourceEffectPitchShift final : public FSoundEffectSource
{
public:
	FLomSourceEffectPitchShift();
	virtual ~FLomSourceEffectPitchShift() override;
	virtual void Init(const FSoundEffectSourceInitData& InitData) override;
	virtual void OnPresetChanged() override;
	virtual void ProcessAudio(const FSoundEffectSourceInputData& InData, float* OutAudioBufferData) override;

private:
	struct FChannel;
	TUniquePtr<FChannel[]> Channels;
	int32 NumChannels = 0;
	FLomSourceEffectPitchShiftSettings Params;
	bool bReceivedSettings = false;
	void ApplySettings(const FLomSourceEffectPitchShiftSettings& Settings);
#if !UE_BUILD_SHIPPING
	bool bLoggedBypass = false;
	bool bLoggedSignal = false;
	int32 WarmupSamples = 0;
#endif
	void ResetModulation();
	void UpdateModulation();
	FRandomStream RandomStream;
	float Phase = 0.0f;
	float PreviousTarget = 0.0f;
	float NextTarget = 0.0f;
	float WetGain = 1.0f;
	float WetGainStep = 0.0f;
	float SampleRate = 0.0f;
	int32 FramesUntilUpdate = 0;
};

UCLASS(ClassGroup=AudioSourceEffect, meta=(DisplayName="Lom Pitch Shift"))
class LOMCHARACTERSYSTEM_API ULomSourceEffectPitchShiftPreset : public USoundEffectSourcePreset
{
	GENERATED_BODY()

public:
	EFFECT_PRESET_METHODS(LomSourceEffectPitchShift)

	virtual void PostLoad() override;

	UFUNCTION(BlueprintCallable, Category="Audio|Effects")
	void SetSettings(const FLomSourceEffectPitchShiftSettings& InSettings);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="SourceEffectPreset", meta=(ShowOnlyInnerProperties))
	FLomSourceEffectPitchShiftSettings Settings;
};
