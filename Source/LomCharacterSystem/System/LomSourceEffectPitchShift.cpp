#include "System/LomSourceEffectPitchShift.h"

#include "DSP/TapDelayPitchShifter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

struct FLomSourceEffectPitchShift::FChannel
{
	Audio::FDelay Delay;
	Audio::FTapDelayPitchShifter Shifter;
};

FLomSourceEffectPitchShift::FLomSourceEffectPitchShift() = default;
FLomSourceEffectPitchShift::~FLomSourceEffectPitchShift() = default;

void FLomSourceEffectPitchShift::Init(const FSoundEffectSourceInitData& InitData)
{
	NumChannels = InitData.SampleRate > 0.0f ? InitData.NumSourceChannels : 0;
	Channels.Reset();
	if (NumChannels <= 0 || NumChannels > USoundEffectSourcePreset::DefaultSupportedChannels)
	{
		NumChannels = 0;
		return;
	}

	SampleRate = InitData.SampleRate;
	RandomStream.Initialize(static_cast<int32>(InitData.ParentPresetUniqueId));
	ResetModulation();
	Channels = MakeUnique<FChannel[]>(NumChannels);
	for (int32 Index = 0; Index < NumChannels; ++Index)
	{
		FChannel& Channel = Channels[Index];
		Channel.Delay.Init(InitData.SampleRate, Audio::FTapDelayPitchShifter::MaxDelayLength * 0.001f);
		Channel.Shifter.Init(InitData.SampleRate, Params.Semitones, Params.DelayLengthMs);
	}
	SetEnabled(true);
}

void FLomSourceEffectPitchShift::OnPresetChanged()
{
	GET_EFFECT_SETTINGS(LomSourceEffectPitchShift)
	const bool bReset = Params.bEnableModulation != Settings.bEnableModulation
		|| Params.ModulationType != Settings.ModulationType;
	Params = Settings;
	Params.DepthSemitones = FMath::Clamp(Settings.DepthSemitones, 0.0f, 12.0f);
	Params.FrequencyHz = FMath::Clamp(Settings.FrequencyHz, 0.1f, 20.0f);
	Params.AmplitudeModulation = FMath::Clamp(Settings.AmplitudeModulation, 0.0f, 100.0f);
	Params.Smoothness = FMath::Clamp(Settings.Smoothness, 0.0f, 1.0f);
	if (bReset)
	{
		ResetModulation();
	}
	if (Params.AmplitudeModulation == 0.0f)
	{
		WetGain = 1.0f;
		WetGainStep = 0.0f;
	}
	Params.Semitones = FMath::Clamp(Settings.Semitones, -12.0f, 12.0f);
	Params.DelayLengthMs = FMath::Clamp(Settings.DelayLengthMs,
		Audio::FTapDelayPitchShifter::MinDelayLength, Audio::FTapDelayPitchShifter::MaxDelayLength);
	Params.WetLevel = FMath::Clamp(Settings.WetLevel, 0.0f, 1.0f);
	Params.DryLevel = FMath::Clamp(Settings.DryLevel, 0.0f, 1.0f);
	for (int32 Index = 0; Index < NumChannels; ++Index)
	{
		Channels[Index].Shifter.SetDelayLength(Params.DelayLengthMs);
		if (!Params.bEnableModulation || Params.DepthSemitones == 0.0f)
		{
			Channels[Index].Shifter.SetPitchShift(Params.Semitones);
			FramesUntilUpdate = 0;
		}
	}
}

void FLomSourceEffectPitchShift::ResetModulation()
{
	Phase = 0.0f;
	WetGain = 1.0f;
	WetGainStep = 0.0f;
	PreviousTarget = 0.0f;
	NextTarget = RandomStream.FRandRange(-1.0f, 1.0f);
	FramesUntilUpdate = 0;
}

void FLomSourceEffectPitchShift::UpdateModulation()
{
	// One shared control signal keeps stereo channels in phase across buffer boundaries.
	constexpr int32 UpdateFrames = 32;
	float Value;
	if (Params.ModulationType == ELomPitchModulationType::Sine)
	{
		Value = FMath::Sin(UE_TWO_PI * Phase);
	}
	else
	{
		const float Blend = Params.Smoothness > 0.0f ? FMath::SmoothStep(0.0f, Params.Smoothness, Phase) : 1.0f;
		Value = FMath::Lerp(PreviousTarget, NextTarget, Blend);
	}
	if (Params.DepthSemitones > 0.0f)
	{
		const float Pitch = FMath::Clamp(Params.Semitones + Params.DepthSemitones * Value, -12.0f, 12.0f);
		for (int32 Index = 0; Index < NumChannels; ++Index)
		{
			Channels[Index].Shifter.SetPitchShift(Pitch);
		}
	}
	// Ramp between control points to avoid stepping the audio level. Peak gain stays at unity.
	const float TargetGain = 1.0f - 0.005f * Params.AmplitudeModulation * (1.0f - Value);
	WetGainStep = (TargetGain - WetGain) / UpdateFrames;
	Phase += Params.FrequencyHz * UpdateFrames / SampleRate;
	if (Phase >= 1.0f)
	{
		Phase -= 1.0f;
		PreviousTarget = NextTarget;
		NextTarget = RandomStream.FRandRange(-1.0f, 1.0f);
	}
	FramesUntilUpdate = UpdateFrames;
}

void FLomSourceEffectPitchShift::ProcessAudio(const FSoundEffectSourceInputData& InData, float* OutAudioBufferData)
{
	const float* Input = InData.InputSourceEffectBufferPtr;
	if (InData.NumSamples <= 0)
	{
		return;
	}
	if (!NumChannels || InData.NumSamples % NumChannels != 0)
	{
		FMemory::Memmove(OutAudioBufferData, Input, InData.NumSamples * sizeof(float));
		return;
	}

	// Keep the delay lines current even during bypass, so enabling pitch never replays an old phrase.
	const bool bVibrato = Params.bEnableModulation && Params.DepthSemitones > 0.0f;
	const bool bModulate = bVibrato || (Params.bEnableModulation && Params.AmplitudeModulation > 0.0f);
	const bool bShift = (bVibrato || !FMath::IsNearlyZero(Params.Semitones)) && Params.WetLevel > 0.0f;
	for (int32 Frame = 0; Frame < InData.NumSamples; Frame += NumChannels)
	{
		if (bModulate)
		{
			if (FramesUntilUpdate == 0)
			{
				UpdateModulation();
			}
			WetGain += WetGainStep;
			--FramesUntilUpdate;
		}
		for (int32 Index = 0; Index < NumChannels; ++Index)
		{
			FChannel& Channel = Channels[Index];
			const float Dry = Input[Frame + Index];
			const float Wet = bShift ? Channel.Shifter.ReadDopplerShiftedTapFromDelay(Channel.Delay) : Dry;
			Channel.Delay.WriteDelayAndInc(Dry);
			OutAudioBufferData[Frame + Index] = Dry * Params.DryLevel + Wet * Params.WetLevel * WetGain;
		}
	}
}

void ULomSourceEffectPitchShiftPreset::SetSettings(const FLomSourceEffectPitchShiftSettings& InSettings)
{
	UpdateSettings(InSettings);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomPitchShiftTest, "Lom.Audio.SourceEffectPitchShift",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomPitchShiftTest::RunTest(const FString& Parameters)
{
	constexpr int32 SampleRate = 48000;
	constexpr float InputHz = 200.0f;
	for (const int32 ChannelCount : {1, 2})
	{
		ULomSourceEffectPitchShiftPreset* Preset = NewObject<ULomSourceEffectPitchShiftPreset>();
		Preset->Init();
		FSoundEffectSourceInitData InitData;
		InitData.SampleRate = SampleRate;
		InitData.NumSourceChannels = ChannelCount;
		InitData.ParentPresetUniqueId = Preset->GetUniqueID();
		auto Effect = USoundEffectPreset::CreateInstance<FSoundEffectSourceInitData, FLomSourceEffectPitchShift>(InitData, *Preset);

		constexpr int32 BlockFrames = 480;
		float Input[BlockFrames * 2] = {};
		float Output[BlockFrames * 2] = {};
		FSoundEffectSourceInputData Block;
		Block.NumSamples = BlockFrames * ChannelCount;
		Block.InputSourceEffectBufferPtr = Input;
		for (int32 Frame = 0; Frame < BlockFrames; ++Frame)
		{
			Input[Frame * ChannelCount] = 0.5f * FMath::Sin(UE_TWO_PI * InputHz * Frame / SampleRate);
		}

		for (const float Shift : {3.0f, -5.0f, 0.0f})
		{
			FLomSourceEffectPitchShiftSettings Settings;
			Settings.Semitones = Shift;
			Preset->SetSettings(Settings);
			Effect->OnPresetChanged();
			int32 RisingEdges = 0;
			float Previous = 0.0f;
			bool bValid = true;
			// Skip the first 200 ms, then count positive zero crossings for one second.
			for (int32 Index = 0; Index < 120; ++Index)
			{
				Effect->ProcessAudio(Block, Output);
				for (int32 Sample = 0; Sample < Block.NumSamples; Sample += ChannelCount)
				{
					const float Value = Output[Sample];
					bValid &= FMath::IsFinite(Value) && (ChannelCount == 1 || Output[Sample + 1] == 0.0f);
					bValid &= Shift != 0.0f || Value == Input[Sample];
					if (Index >= 20 && Previous <= 0.0f && Value > 0.0f)
					{
						++RisingEdges;
					}
					Previous = Value;
				}
			}
			const float ExpectedHz = InputHz * FMath::Pow(2.0f, Shift / 12.0f);
			AddInfo(FString::Printf(TEXT("%d channels, %+.0f semitones: %d Hz (expected %.1f Hz)"),
				ChannelCount, Shift, RisingEdges, ExpectedHz));
			TestTrue(TEXT("Finite samples, silent right channel and exact zero-shift bypass"), bValid);
			TestTrue(TEXT("Pitch within two Hz"), FMath::Abs(RisingEdges - ExpectedHz) <= 2.0f);
		}

		if (ChannelCount == 2)
		{
			for (int32 Frame = 0; Frame < BlockFrames; ++Frame)
			{
				Input[2 * Frame + 1] = Input[2 * Frame];
			}
		}
		for (const auto Mode : {ELomPitchModulationType::Random, ELomPitchModulationType::Sine})
		{
			FLomSourceEffectPitchShiftSettings Settings;
			Settings.bEnableModulation = true;
			Settings.ModulationType = Mode;
			Preset->SetSettings(Settings);
			Effect->OnPresetChanged();
			bool bValid = true;
			int32 MinEdges = MAX_int32;
			int32 MaxEdges = 0;
			float Previous = 0.0f;
			// Measure variation in 50 ms windows after the previous delay contents have drained.
			for (int32 Window = 0; Window < 44; ++Window)
			{
				int32 Edges = 0;
				for (int32 Index = 0; Index < 5; ++Index)
				{
					Effect->ProcessAudio(Block, Output);
					for (int32 Sample = 0; Sample < Block.NumSamples; Sample += ChannelCount)
					{
						const float Value = Output[Sample];
						bValid &= FMath::IsFinite(Value);
						if (Window >= 4 && ChannelCount == 2)
						{
							bValid &= FMath::IsNearlyEqual(Value, Output[Sample + 1]);
						}
						Edges += Previous <= 0.0f && Value > 0.0f;
						Previous = Value;
					}
				}
				if (Window >= 4)
				{
					MinEdges = FMath::Min(MinEdges, Edges);
					MaxEdges = FMath::Max(MaxEdges, Edges);
				}
			}
			TestTrue(TEXT("Modulation is finite and synchronized across channels"), bValid);
			TestTrue(TEXT("Modulation changes pitch at zero base shift"), MaxEdges - MinEdges >= 2);
		}

		// A constant input isolates the amplitude envelope from pitch and delay processing.
		FLomSourceEffectPitchShiftSettings Tremolo;
		Tremolo.bEnableModulation = true;
		Tremolo.ModulationType = ELomPitchModulationType::Sine;
		Tremolo.FrequencyHz = 4.0f;
		Tremolo.DepthSemitones = 0.0f;
		Tremolo.AmplitudeModulation = 50.0f;
		Preset->SetSettings(Tremolo);
		Effect->Setup(InitData);
		Effect->OnPresetChanged();
		for (float& Sample : Input)
		{
			Sample = 1.0f;
		}
		float MaxError = 0.0f;
		for (int32 Index = 0; Index < 100; ++Index)
		{
			Effect->ProcessAudio(Block, Output);
			for (int32 Sample = 0; Sample < Block.NumSamples; ++Sample)
			{
				const int32 Frame = Index * BlockFrames + Sample / ChannelCount;
				if (Frame >= 32)
				{
					const float Expected = 0.75f + 0.25f * FMath::Sin(UE_TWO_PI * 4.0f * Frame / SampleRate);
					MaxError = FMath::Max(MaxError, FMath::Abs(Output[Sample] - Expected));
				}
			}
		}
		TestTrue(TEXT("4 Hz sine tremolo follows the 50% envelope"), MaxError < 0.006f);
		Tremolo.AmplitudeModulation = 0.0f;
		Preset->SetSettings(Tremolo);
		Effect->OnPresetChanged();
		Effect->ProcessAudio(Block, Output);
		TestTrue(TEXT("Zero tremolo depth restores unity gain"), FMemory::Memcmp(Input, Output, Block.NumSamples * sizeof(float)) == 0);
	}
	return true;
}
#endif
