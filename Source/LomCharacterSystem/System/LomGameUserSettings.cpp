// Fill out your copyright notice in the Description page of Project Settings.


#include "System/LomGameUserSettings.h"
#include "UI/LomSettingsLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/InputKeySelector.h"
#include "Components/TextBlock.h"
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
		if (ULomGameUserSettings* Target = PreviewTarget.Get())
		{
			Target->VoicePreview = NewVolume;
			Target->OnVoiceVolumeChanged.Broadcast();
			return;
		}
		OnVoiceVolumeChanged.Broadcast();
	}
}

void ULomGameUserSettings::SetVoiceChatEnabled(bool bEnabled)
{
	if (bVoiceChatEnabled == bEnabled) return;
	bVoiceChatEnabled = bEnabled;
	if (PreviewTarget.IsValid()) return;
	OnVoiceVolumeChanged.Broadcast();
	OnPushToTalkChanged.Broadcast();
}

void ULomGameUserSettings::SetPushToTalkEnabled(bool bEnabled)
{
	if (bPushToTalkEnabled != bEnabled)
	{
		bPushToTalkEnabled = bEnabled;
		if (PreviewTarget.IsValid()) return;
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
    if (ULomGameUserSettings* Target = PreviewTarget.Get())
    {
        Target->OnFOVChanged.Broadcast(Value);
        return;
    }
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


// Menu edits never write config on the draft. Preview only the channels the player touched.
void ULomGameUserSettings::CopyMenuValues(const ULomGameUserSettings& Source)
{
    SetFullscreenMode(Source.GetFullscreenMode());
    SetScreenResolution(Source.GetScreenResolution());
    ScalabilityQuality = Source.ScalabilityQuality;
    SetFrameRateLimit(Source.GetFrameRateLimit());
    SetVSyncEnabled(Source.IsVSyncEnabled());
    bMotionBlurEnabled = Source.bMotionBlurEnabled;
    MasterVolume = Source.MasterVolume;
    MusicVolume = Source.MusicVolume;
    SFXVolume = Source.SFXVolume;
    UIVolume = Source.UIVolume;
    AmbienceVolume = Source.AmbienceVolume;
    VoiceChatVolume = Source.VoiceChatVolume;
    bVoiceChatEnabled = Source.bVoiceChatEnabled;
    bPushToTalkEnabled = Source.bPushToTalkEnabled;
    FieldOfView = Source.FieldOfView;
}

bool ULomGameUserSettings::VideoChanged(const ULomGameUserSettings& Other) const
{
    return !(ScalabilityQuality == Other.ScalabilityQuality)
        || !FMath::IsNearlyEqual(GetFrameRateLimit(), Other.GetFrameRateLimit())
        || IsVSyncEnabled() != Other.IsVSyncEnabled()
        || bMotionBlurEnabled != Other.bMotionBlurEnabled;
}

bool ULomGameUserSettings::PreviewChanged(const ULomGameUserSettings& Other) const
{
    return !FMath::IsNearlyEqual(MasterVolume, Other.MasterVolume)
        || !FMath::IsNearlyEqual(MusicVolume, Other.MusicVolume)
        || !FMath::IsNearlyEqual(SFXVolume, Other.SFXVolume)
        || !FMath::IsNearlyEqual(UIVolume, Other.UIVolume)
        || !FMath::IsNearlyEqual(AmbienceVolume, Other.AmbienceVolume)
        || !FMath::IsNearlyEqual(VoiceChatVolume, Other.VoiceChatVolume)
        || !FMath::IsNearlyEqual(FieldOfView, Other.FieldOfView);
}

void ULomGameUserSettings::RestorePreview(const ULomGameUserSettings& Previous, APlayerController* Player)
{
    VoicePreview.Reset();
    if (MasterVolume != Previous.MasterVolume) SetMasterVolume(MasterVolume);
    if (MusicVolume != Previous.MusicVolume) SetMusicVolume(MusicVolume);
    if (SFXVolume != Previous.SFXVolume) SetSFXVolume(SFXVolume);
    if (UIVolume != Previous.UIVolume) SetUIVolume(UIVolume);
    if (AmbienceVolume != Previous.AmbienceVolume) SetAmbienceVolume(AmbienceVolume);
    if (VoiceChatVolume != Previous.VoiceChatVolume) OnVoiceVolumeChanged.Broadcast();
    if (FieldOfView != Previous.FieldOfView) ApplyFieldOfView(Player);
}

namespace
{
    ULomGameUserSettings* LiveSettings()
    {
        return Cast<ULomGameUserSettings>(UGameUserSettings::GetGameUserSettings());
    }

    constexpr TCHAR HintsKey[] = TEXT("HideControlHints");
}

ULomSettingsMenu* ULomSettingsSection::GetSettingsMenu() const
{
    return GetTypedOuter<ULomSettingsMenu>();
}

ULomGameUserSettings* ULomSettingsSection::GetSettingsDraft() const
{
    ULomSettingsMenu* Menu = GetSettingsMenu();
    return Menu ? Menu->GetDraft() : nullptr;
}

void ULomSettingsSection::NotifySettingsEdited()
{
    if (ULomSettingsMenu* Menu = GetSettingsMenu()) Menu->UpdateActions();
}

ULomGameUserSettings* ULomSettingsMenu::GetDraft()
{
    if (!Draft && LiveSettings())
    {
        Draft = NewObject<ULomGameUserSettings>(this, NAME_None, RF_Transient);
        Draft->CopyMenuValues(*LiveSettings());
        Draft->PreviewTarget = LiveSettings();
    }
    return Draft;
}

void ULomSettingsMenu::NativeOnActivated()
{
    if (!bEditing && GetDraft()) BeginEdit();
    Super::NativeOnActivated();
    RefreshSections();
}

void ULomSettingsMenu::NativeOnDeactivated()
{
    CancelChanges();
    Super::NativeOnDeactivated();
}

void ULomSettingsMenu::NativeDestruct()
{
    CancelChanges();
    Super::NativeDestruct();
}

void ULomSettingsMenu::BeginEdit()
{
    Draft->CopyMenuValues(*LiveSettings());
    bOriginalHints = bPendingHints = ULomSettingsLibrary::ResolveSavedFloat(this, HintsKey, 0.f) > 0.f;
    bEditing = true;
    ShowStatus(FText::GetEmpty());
}

void ULomSettingsMenu::RefreshSections()
{
    if (!bEditing) return;
    {
        TGuardValue<bool> Guard(bRefreshing, true);
        WidgetTree->ForEachWidget([](UWidget* Widget)
        {
            if (ULomSettingsSection* Section = Cast<ULomSettingsSection>(Widget))
                Section->RefreshSection();
        });
    }
    UpdateActions();
}

bool ULomSettingsMenu::MouseChanged() const
{
    return bOriginalInvert != bPendingInvert || !FMath::IsNearlyEqual(OriginalSensitivity, PendingSensitivity);
}

bool ULomSettingsMenu::HasPendingChanges() const
{
    const ULomGameUserSettings* Live = LiveSettings();
    return bEditing && Draft && Live && (Live->VideoChanged(*Draft)
        || Live->GetFullscreenMode() != Draft->GetFullscreenMode()
        || Live->GetScreenResolution() != Draft->GetScreenResolution()
        || Live->PreviewChanged(*Draft) || Live->bPushToTalkEnabled != Draft->bPushToTalkEnabled
        || Live->bVoiceChatEnabled != Draft->bVoiceChatEnabled
        || bOriginalHints != bPendingHints || MouseChanged()
        || Keys.ContainsByPredicate([](const FKeyEdit& Key){ return Key.Selected() != Key.Mapping.NewKey; }));
}

void ULomSettingsMenu::ShowStatus(const FText& Text)
{
    if (UTextBlock* Status = Cast<UTextBlock>(GetWidgetFromName(TEXT("Status"))))
        Status->SetText(Text);
}

void ULomSettingsMenu::UpdateActions()
{
    if (bRefreshing || !bEditing) return;
    const bool bChanged = HasPendingChanges();
    if (UWidget* Button = GetWidgetFromName(TEXT("Apply")))
        Button->SetIsEnabled(bChanged);
    ShowStatus(bChanged
        ? NSLOCTEXT("LomSettings", "PendingChanges", "Confirm settings changes")
        : FText::GetEmpty());
}

void ULomSettingsMenu::CancelChanges()
{
    if (!bEditing) return;
    if (ULomGameUserSettings* Live = LiveSettings())
    {
        Live->RestorePreview(*Draft, GetOwningPlayer());
        Draft->CopyMenuValues(*Live);
    }
    bPendingHints = bOriginalHints;
    PendingSensitivity = OriginalSensitivity;
    bPendingInvert = bOriginalInvert;
    for (const FKeyEdit& Edit : Keys)
        if (Edit.Selector.IsValid()) Edit.Selector->SetSelectedKey(FInputChord(Edit.Mapping.NewKey));
    UpdateActions();
    bEditing = false;
}

void ULomSettingsMenu::ResetToDefaults()
{
    if (!bEditing) return;
    Draft->SetFullscreenMode(EWindowMode::Windowed);
    Draft->SetScreenResolution(FIntPoint(1920, 1080));
    Draft->SetOverallScalabilityLevel(3);
    Draft->SetResolutionScaleNormalized(1.f);
    Draft->SetFrameRateLimit(0.f);
    Draft->SetVSyncEnabled(false);
    Draft->SetMotionBlurEnabled(true);
    Draft->SetMasterVolume(1.f);
    Draft->SetMusicVolume(1.f);
    Draft->SetSFXVolume(1.f);
    Draft->SetAmbienceVolume(1.f);
    Draft->SetUIVolume(1.f);
    Draft->SetVoiceChatVolume(1.f);
    Draft->SetVoiceChatEnabled(true);
    Draft->SetPushToTalkEnabled(false);
    Draft->SetFieldOfView(90.f, GetOwningPlayer());
    bPendingHints = false;
    PendingSensitivity = 1.f;
    bPendingInvert = false;
    for (const FKeyEdit& Edit : Keys)
        if (Edit.Selector.IsValid()) Edit.Selector->SetSelectedKey(FInputChord(Edit.DefaultKey));
    ShowStatus(FText::GetEmpty());
    RefreshSections();
}

void ULomSettingsSection::InitializeMouse(UEnhancedInputUserSettings* Input, float Sensitivity, bool Inverted)
{
    if (ULomSettingsMenu* Menu = GetSettingsMenu())
    {
        Menu->InputSettings = Input;
        Menu->OriginalSensitivity = Menu->PendingSensitivity = Sensitivity;
        Menu->bOriginalInvert = Menu->bPendingInvert = Inverted;
        Menu->Keys.Reset();
    }
}

void ULomSettingsSection::EditSensitivity(float Value)
{
    if (ULomSettingsMenu* Menu = GetSettingsMenu())
    {
        if (Menu->bRefreshing || !Menu->bEditing) return;
        Menu->PendingSensitivity = Value;
        Menu->UpdateActions();
    }
}

void ULomSettingsSection::EditInversion(bool Inverted)
{
    if (ULomSettingsMenu* Menu = GetSettingsMenu())
    {
        if (Menu->bRefreshing || !Menu->bEditing) return;
        Menu->bPendingInvert = Inverted;
        Menu->UpdateActions();
    }
}

void ULomSettingsSection::EditHints(bool Hidden)
{
    if (ULomSettingsMenu* Menu = GetSettingsMenu())
    {
        if (Menu->bRefreshing || !Menu->bEditing) return;
        Menu->bPendingHints = Hidden;
        Menu->UpdateActions();
    }
}

bool ULomSettingsSection::GetPendingHints() const
{
    const ULomSettingsMenu* Menu = GetSettingsMenu();
    return Menu && Menu->bPendingHints;
}

float ULomSettingsSection::GetPendingSensitivity() const
{
    const ULomSettingsMenu* Menu = GetSettingsMenu();
    return Menu ? Menu->PendingSensitivity : 1.f;
}

bool ULomSettingsSection::GetPendingInversion() const
{
    const ULomSettingsMenu* Menu = GetSettingsMenu();
    return Menu && Menu->bPendingInvert;
}

FKey ULomSettingsMenu::FKeyEdit::Selected() const
{
    return Selector.IsValid() ? Selector->GetSelectedKey().Key : Mapping.NewKey;
}

void ULomSettingsSection::RegisterKeyRow(UUserWidget* Row, const FMapPlayerKeyArgs& Mapping, FKey DefaultKey)
{
    ULomSettingsMenu* Menu = GetSettingsMenu();
    UInputKeySelector* Selector = Row ? Cast<UInputKeySelector>(Row->GetWidgetFromName(TEXT("Control"))) : nullptr;
    if (!Menu || !Selector) return;
    auto& Edit = Menu->Keys.AddDefaulted_GetRef();
    Edit.Selector = Selector;
    Edit.Mapping = Mapping;
    Edit.DefaultKey = DefaultKey;
    Selector->SetSelectedKey(FInputChord(Mapping.NewKey));
    Selector->OnKeySelected.AddUniqueDynamic(Menu, &ULomSettingsMenu::KeyEdited);
}

void ULomSettingsMenu::KeyEdited(FInputChord Chord)
{
    UpdateActions();
}

bool ULomSettingsMenu::CommitKeys()
{
    TArray<FKeyEdit*> Changed;
    for (FKeyEdit& Edit : Keys)
        if (Edit.Selected() != Edit.Mapping.NewKey) Changed.Add(&Edit);
    if (Changed.IsEmpty() && !MouseChanged()) return true;
    UEnhancedInputUserSettings* Input = InputSettings.Get();
    if (!Input) return false;
    int32 Applied = 0;
    for (FKeyEdit* Edit : Changed)
    {
        FMapPlayerKeyArgs Args = Edit->Mapping;
        Args.NewKey = Edit->Selected();
        FGameplayTagContainer Errors;
        Input->MapPlayerKey(Args, Errors);
        if (!Errors.IsEmpty())
        {
            while (Applied > 0)
            {
                FGameplayTagContainer UndoErrors;
                Input->MapPlayerKey(Changed[--Applied]->Mapping, UndoErrors);
                ensureMsgf(UndoErrors.IsEmpty(), TEXT("Could not restore previous input mapping"));
            }
            return false;
        }
        ++Applied;
    }
    for (FKeyEdit* Edit : Changed) Edit->Mapping.NewKey = Edit->Selected();
    if (MouseChanged())
    {
        if (ULomSettingsSection* Controls = Cast<ULomSettingsSection>(GetWidgetFromName(TEXT("SectionControls"))))
            Controls->CommitSection();
        OriginalSensitivity = PendingSensitivity;
        bOriginalInvert = bPendingInvert;
    }
    Input->AsyncSaveSettings();
    return true;
}

void ULomSettingsMenu::ApplyChanges()
{
    if (bRefreshing || !HasPendingChanges()) return;
    const double Start = FPlatformTime::Seconds();
    if (!CommitKeys())
    {
        RefreshSections();
        ShowStatus(NSLOCTEXT("LomSettings", "InputError", "Не удалось применить назначение клавиш."));
        return;
    }
    const double AfterInput = FPlatformTime::Seconds();
    ULomGameUserSettings* Live = LiveSettings();
    const bool Display = Live->GetFullscreenMode() != Draft->GetFullscreenMode()
        || Live->GetScreenResolution() != Draft->GetScreenResolution();
    const bool Video = Live->VideoChanged(*Draft);
    const bool PushChanged = Live->bPushToTalkEnabled != Draft->bPushToTalkEnabled;
    const bool VoiceChanged = Live->bVoiceChatEnabled != Draft->bVoiceChatEnabled;
    const bool SaveConfig = Display || Video || PushChanged || VoiceChanged || Live->PreviewChanged(*Draft);
    Live->VoicePreview.Reset();
    if (SaveConfig)
    {
        Live->CopyMenuValues(*Draft);
        if (Display)
        {
            Live->ApplyResolutionSettings(false);
            Live->ConfirmVideoMode();
        }
        if (VoiceChanged) Live->OnVoiceVolumeChanged.Broadcast();
        if (PushChanged || VoiceChanged) Live->OnPushToTalkChanged.Broadcast();
        if (Video) Live->ApplyMenuVideo();
    }
    const double AfterVideo = FPlatformTime::Seconds();
    if (SaveConfig) Live->SaveSettings();
    if (bPendingHints != bOriginalHints)
    {
        if (ULomSettingsSection* Game = Cast<ULomSettingsSection>(GetWidgetFromName(TEXT("SectionGame"))))
            Game->CommitSection();
    }
    BeginEdit();
    RefreshSections();
    UE_LOG(LogTemp, Log, TEXT("Settings Apply (ms): Input %.2f, Video/Voice %.2f, Save/Refresh %.2f"),
        (AfterInput - Start) * 1000., (AfterVideo - AfterInput) * 1000.,
        (FPlatformTime::Seconds() - AfterVideo) * 1000.);
}

void ULomGameUserSettings::ApplyMenuVideo()
{
    // Startup still uses the full override, including FMOD and voice initialization.
    Super::ApplyNonResolutionSettings();
    ApplyMotionBlurSettings();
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
	const bool bMuted = Settings.IsValid() && !Settings->IsVoiceChatEnabled();
	for (auto It = Outputs.CreateIterator(); It; ++It)
	{
		UAudioComponent* Audio = It.Value().Audio.Get();
		if (!Audio)
		{
			It.RemoveCurrent();
			continue;
		}
		const float* PlayerVolume = PlayerVolumes.Find(It.Key());
		Audio->SetVolumeMultiplier(bMuted ? 0.f : It.Value().BaseVolume * VoiceVolume * (PlayerVolume ? *PlayerVolume : 1.f));
	}
}

