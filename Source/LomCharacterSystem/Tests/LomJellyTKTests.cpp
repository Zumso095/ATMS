#include "Telekinesis/LomTKNetworkPilot.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AbilitySystem/LomAbilitySystemComponent.h"
#include "AbilitySystem/Attribute/HealthAttributeSet.h"
#include "GameplayEffect.h"
#include "GameplayEffectExtension.h"
#include "AbilitySystemGlobals.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Inventory/LomInventoryItemDefinition.h"
#include "Misc/CoreDelegates.h"
#include "Telekinesis/LomJellyTKPilot.h"
#include "Telekinesis/LomTKPickupAdapter.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "Telekinesis/LomGameplayAbility_Telekinesis.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"

namespace LomTKNetworkPilot
{
	// Compare the original AbilitySet grant on the owner and server across pilot teardown.
	// Never keep a spec pointer across input callbacks or replication.
	struct FTrialGrant
	{
		TWeakObjectPtr<ULomAbilitySystemComponent> ASC;
		FGameplayAbilitySpecHandle Handle;
		FGameplayTag InputTag;

		const FGameplayAbilitySpec* FindUnique() const
		{
			if (!ASC.IsValid()) return nullptr;
			const FGameplayAbilitySpec* Match = nullptr;
			for (const FGameplayAbilitySpec& Spec : ASC->GetActivatableAbilities())
			{
				if (!Spec.Ability || !Spec.Ability->IsA<ULomGameplayAbility_Telekinesis>()) continue;
				if (Match) return nullptr;
				Match = &Spec;
			}
			return Match;
		}

		bool Capture(APawn* Pawn)
		{
			ASC = Cast<ULomAbilitySystemComponent>(UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Pawn, true));
			const auto* Spec = FindUnique();
			if (!Spec || !Spec->Handle.IsValid() || Spec->IsActive() || Spec->InputPressed
				|| Spec->GetDynamicSpecSourceTags().Num() != 1) return false;
			Handle = Spec->Handle;
			InputTag = Spec->GetDynamicSpecSourceTags().First();
			return InputTag.IsValid();
		}

		bool LegacyActive() const
		{
			static const FName LegacyClass(TEXT("GA_J_Telekinetic_C"));
			if (!ASC.IsValid()) return false;
			for (const FGameplayAbilitySpec& Spec : ASC->GetActivatableAbilities())
			{
				if (Spec.Ability && Spec.IsActive() && Spec.Ability->GetClass()->GetFName() == LegacyClass) return true;
			}
			return false;
		}

		bool NewGrant(bool bActive) const
		{
			const auto* Spec = FindUnique();
			return Spec && Spec->Handle == Handle && !Spec->SourceObject.IsValid()
				&& Spec->Ability->GetClass()->GetFName() == TEXT("GA_J_Telekinetic_New_C")
				&& Spec->IsActive() == bActive && Spec->GetDynamicSpecSourceTags().Num() == 1
				&& Spec->GetDynamicSpecSourceTags().HasTagExact(InputTag);
		}

		bool HoldEffects(bool bActive) const
		{
			const auto Cue = FGameplayTag::RequestGameplayTag(TEXT("GameplayCue.Telekinetic"), false);
			const auto Block = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Effects.BlockManaRegen"), false);
			return ASC.IsValid() && Cue.IsValid() && Block.IsValid()
				&& ASC->HasMatchingGameplayTag(Cue) == bActive && ASC->HasMatchingGameplayTag(Block) == bActive;
		}

		const FGameplayAbilitySpec* ThrowSpec() const
		{
			if (!ASC.IsValid()) return nullptr;
			const FGameplayTag Throw = FGameplayTag::RequestGameplayTag(TEXT("Jelly.Input.ThrowObject"), false);
			for (const auto& Spec : ASC->GetActivatableAbilities())
				if (Spec.Ability && Spec.Ability->GetClass()->GetFName() == TEXT("GA_J_ThrowItem_C"))
					return Spec.GetDynamicSpecSourceTags().HasTagExact(Throw) ? &Spec : nullptr;
			return nullptr;
		}

		bool Charging() const
		{
			const auto* Pawn = ASC.IsValid() ? ASC->GetAvatarActor() : nullptr;
			const auto* Flag = Pawn ? FindFProperty<FBoolProperty>(Pawn->GetClass(), TEXT("bChargingThrow")) : nullptr;
			return Flag && Flag->GetPropertyValue_InContainer(Pawn);
		}

		bool ThrowIdle() const
		{
			const auto* Spec = ThrowSpec();
			return Spec && !Spec->IsActive() && !Spec->InputPressed && !Charging();
		}

		bool Clean() const
		{
			const auto* Spec = FindUnique();
			const auto* Avatar = ASC.IsValid() ? ASC->GetAvatarActor() : nullptr;
			const auto* Input = IsValid(Avatar) ? Avatar->FindComponentByClass<ULomJellyTKPilot>() : nullptr;
			return Spec && Spec->Handle == Handle && !Spec->IsActive() && !Spec->InputPressed
				&& Spec->GetDynamicSpecSourceTags().HasTagExact(InputTag)
				&& IsValid(Avatar) && (!Input || (Input->UsesWorldTargets() && Input->OwnsGrant(Handle)));
		}
	};

	// Exercise the same GAS path as a local button press on each connection.
	// Never teleport a Jelly pawn or change a level actor to make the test pass.
	struct FTrial : TSharedFromThis<FTrial>
	{
		struct FPickupRest
		{
			bool bGravity = false;
			float UpdateHz = 0.f;
			ECollisionResponse PawnResponse = ECR_Ignore;
			FLomTKPhysicsProfile CartRest, CartHeld;

			bool ReadCart(const UObject& Data)
			{
				auto Number = [&Data](FName Name)
				{
					const auto* Field = FindFProperty<FNumericProperty>(Data.GetClass(), Name);
					return Field && Field->IsFloatingPoint()
						? static_cast<float>(Field->GetFloatingPointPropertyValue(Field->ContainerPtrToValuePtr<void>(&Data))) : -1.f;
				};
				CartRest.MassKg = Number(TEXT("Mass"));
				CartRest.LinearDamping = Number(TEXT("LinearDamping"));
				CartRest.AngularDamping = Number(TEXT("AnagullrDamping"));
				CartHeld.MassKg = Number(TEXT("TKMass"));
				CartHeld.LinearDamping = Number(TEXT("TKLinearDamping"));
				CartHeld.AngularDamping = Number(TEXT("TKAngularDamping"));
				return CartRest.IsValid() && CartHeld.IsValid();
			}

			bool SoloLift() const { return CartHeld.MassKg <= 40.f; }

			void Capture(const UStaticMeshComponent& Mesh)
			{
				bGravity = Mesh.IsGravityEnabled();
				UpdateHz = Mesh.GetOwner()->GetNetUpdateFrequency();
				PawnResponse = Mesh.GetCollisionResponseToChannel(ECC_Pawn);
			}

			bool MatchesProfile(const UStaticMeshComponent& Mesh, bool bCart, bool bCarried) const
			{
				const auto& Profile = bCarried ? CartHeld : CartRest;
				return FMath::IsNearlyEqual(Mesh.GetMass(), bCart ? Profile.MassKg : 8.f, 0.01f)
					&& FMath::IsNearlyEqual(Mesh.GetLinearDamping(), bCart ? Profile.LinearDamping : (bCarried ? 10.f : 2.f), 0.01f)
					&& FMath::IsNearlyEqual(Mesh.GetAngularDamping(), bCart ? Profile.AngularDamping : (bCarried ? 18.f : 5.f), 0.01f);
			}

			bool Matches(const ALomTelekinesisBody& Body, int32 Expected, bool bCart = false) const
			{
				const bool bCarried = Expected > 0;
				const bool bLift = bCarried && (!bCart || SoloLift() || Expected >= 2);
				const bool bProxy = bCarried && !Body.HasAuthority();
				const auto* Mesh = Body.GetMesh();
				return IsValid(Mesh) && Mesh->IsSimulatingPhysics() && Body.GetMinGrabbers() == 1
					&& (!Body.HasAuthority() || Mesh->GetOwner()->GetNetUpdateFrequency() == UpdateHz)
					&& Body.GetGripCount() == Expected && Body.IsActorTickEnabled() == bCarried
					&& Body.IsShowingVisualMesh() == bProxy && (Body.HasAuthority() || Mesh->IsVisible() != bProxy)
					&& Mesh->IsGravityEnabled() == (bGravity && !(bProxy && bLift && Body.UsesTK10()))
					&& Mesh->GetCollisionResponseToChannel(ECC_Pawn) == (bCarried ? ECR_Ignore : PawnResponse)
					&& MatchesProfile(*Mesh, bCart, bCarried);
			}
		};

		enum class EStep { Aim, Solo, Pair, Lift, DropOne, Repeat, Vote, Interrupted, Resume, Release, Cleanup,
			AbilityHeld, AbilityCanceled, AbilityRepeat, Unload };
		bool bAbilityTrial = false;
		bool bHostTrial = false;
		bool bCanceled = false;
		FGameplayTag OriginalInput, TemporaryInput;
		float HoldCost = 0.f;
		float CostAtStop = 0.f;
		int32 HoldTicks = 0;
		int32 ExtraCosts = 0;
		double HoldObservedSince = -1.;
		double SustainedSeconds = 0.;
		float ManaGainedDuringHold = 0.f;
		FGameplayTag InterruptedHoldTag;
		bool bWatchingAbilityTags = false;
		FDelegateHandle RotationFrame;
		TStrongObjectPtr<UInputAction> LookAction;
		FQuat RotationStart[3], RotationView;
		double RotationDegrees[3] = {};
		double CameraDegrees = 0., RotationSince = -1., AltReleasedAt = -1.;
		int32 InjectedDegrees = 0;
		bool bAltDown = false, bAltCleared = false;
		int32 RotationFrames = 0;
		bool bObservedAltKey = false, bObservedAltFlag = false;
		const TCHAR* RotationFailure = nullptr;
		enum class EThrowInput { None, Client, Host, Quick, Cancel, Legacy };
		EThrowInput ThrowInput = EThrowInput::None;
		bool bRightDown = false;
		bool bSawCharge = false;
		FDelegateHandle ManaHandle;
		float ThrowCost = 0.f;
		double ChargeSeconds = 0.;
		FVector Forward, Launch[3];
		double Travel[3] = {};
		EStep Step = EStep::Aim;
		TWeakObjectPtr<UWorld> Server;
		TWeakObjectPtr<ALomTelekinesisBody> Beam;
		bool bWorldTrial = false;
		bool bCart = false;
		bool bWithCargo = false;
		bool bReload = false, bRegripped = false, bHeavyLoad = false;
		TWeakObjectPtr<AActor> ExtraCargo;
		TWeakObjectPtr<AActor> Cargo;
		TWeakObjectPtr<AActor> CargoCopies[2];
		FDelegateHandle CargoFrame;
		FTransform CargoSeat;
		int32 CargoSamples = 0;
		double CargoErrorCm = 0., CargoErrorDeg = 0.;
		bool bLostCargo = false;
		FVector CartAnchor[2] = {};
		FVector DragDirection = FVector::ZeroVector;
		double DragCm = 0.;
		double SoloHeight = 0., RemainingHeight = 0., ThrowSentAt = -1.;
		float TrialKg = 0.f;
		ELomItemTelekinesisMode Mode = ELomItemTelekinesisMode::SharedPhysics;
		// In an isolated, unattended PIE process the server and both clients share the
		// same class defaults. Restore the in-memory override even if PIE stops early.
		TStrongObjectPtr<ULomInventoryItemDefinition> TestDefaults;
		TUniquePtr<TGuardValue<ELomItemTelekinesisMode>> ModeOverride;
		TUniquePtr<TGuardValue<float>> FloatOverride;
		TUniquePtr<TGuardValue<double>> DoubleOverride;
		FDelegateHandle TearDownHandle;
		int32 TestPlayer = INDEX_NONE;
		TWeakObjectPtr<AActor> LocalFixture;
		FVector LegacyRest[2];
		double LegacyPull[2] = {};
		double LegacyYaw = 0.;
		bool bLegacyRotation = false;
		FQuat LegacyStart[2];
		int32 LegacyTurns = 0;
		double LastLegacyTurn = 0.;
		TWeakObjectPtr<AActor> Fixture;
		TWeakObjectPtr<ALomTelekinesisBody> Copies[2];
		FPickupRest ServerRest, LocalRest[2];
		TWeakObjectPtr<APawn> Local[2];
		FTrialGrant OwnerGrants[2];
		FTrialGrant ServerGrants[2];
		bool bHeld[2] = {};
		FRotator InitialView[2];
		FVector Rest = FVector::ZeroVector;
		double Since = 0.;
		double Peak = 0.;

		bool SetTrialInput(FGameplayTag Tag)
		{
			auto& Grant = ServerGrants[TestPlayer];
			auto* ASC = Grant.ASC.Get();
			auto* Spec = ASC ? ASC->FindAbilitySpecFromHandle(Grant.Handle) : nullptr;
			if (!Spec || !Tag.IsValid()) return false;
			auto& Tags = Spec->GetDynamicSpecSourceTags();
			if (Tags.Num() != 1 || !Tags.HasTagExact(Grant.InputTag)) return false;
			Tags.RemoveTag(Grant.InputTag);
			Tags.AddTag(Tag);
			Grant.InputTag = Tag;
			OwnerGrants[TestPlayer].InputTag = Tag;
			// Only authority writes the live grant. Wait for the owner's actual
			// replicated spec before pressing or declaring restoration.
			ASC->MarkAbilitySpecDirty(*Spec);
			if (auto* Owner = ASC->GetOwner()) Owner->ForceNetUpdate();
			return true;
		}

		void OnHoldTagChanged(FGameplayTag Tag, int32 Count)
		{
			// Detect even a removal and re-addition between two timer samples.
			if (HoldObservedSince >= 0. && Count == 0) InterruptedHoldTag = Tag;
		}

		void WatchAbilityTags(bool bWatch)
		{
			if (bWatch == bWatchingAbilityTags) return;
			bWatchingAbilityTags = bWatch;
			auto* ServerASC = ServerGrants[TestPlayer].ASC.Get();
			auto* OwnerASC = OwnerGrants[TestPlayer].ASC.Get();
			for (auto* ASC : {ServerASC, OwnerASC})
			{
				if (!ASC) continue;
				for (const TCHAR* Name : { TEXT("GameplayCue.Telekinetic"), TEXT("Jelly.Effects.BlockManaRegen") })
				{
					auto& Event = ASC->RegisterGameplayTagEvent(FGameplayTag::RequestGameplayTag(Name), EGameplayTagEventType::NewOrRemoved);
					if (bWatch) Event.AddSP(AsShared(), &FTrial::OnHoldTagChanged);
					else Event.RemoveAll(this);
				}
				if (ServerASC == OwnerASC) break;
			}
		}

		bool PrepareAbility()
		{
			auto& Grant = ServerGrants[TestPlayer];
			if (!FApp::IsUnattended() || !FParse::Param(FCommandLine::Get(), TEXT("JellyTKItemModeTrial"))
				|| !Grant.NewGrant(false) || !OwnerGrants[TestPlayer].NewGrant(false)) return false;
			OriginalInput = Grant.InputTag;
			for (const TCHAR* Name : { TEXT("InputTag.AutoFire"), TEXT("InputTag.Reload"), TEXT("Jelly.Input.ScrollDNA") })
			{
				const auto Candidate = FGameplayTag::RequestGameplayTag(Name, false);
				if (!Candidate.IsValid()) continue;
				bool bUsed = false;
				for (const auto& Spec : Grant.ASC->GetActivatableAbilities())
					bUsed |= Spec.GetDynamicSpecSourceTags().HasTagExact(Candidate);
				if (!bUsed) { TemporaryInput = Candidate; break; }
			}
			if (!TemporaryInput.IsValid()) return false;
			LookAction.Reset(LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_Look.IA_Look")));
			if (!LookAction.IsValid()) return false;
			WatchAbilityTags(true);
			TearDownHandle = FWorldDelegates::OnWorldBeginTearDown.AddSP(AsShared(), &FTrial::OnTearDown);
			ManaHandle = Grant.ASC->GetGameplayAttributeValueChangeDelegate(UHealthAttributeSet::GetManaAttribute()).AddSP(AsShared(), &FTrial::OnMana);
			return SetTrialInput(TemporaryInput);
		}

		void ResetOverrides()
		{
			StopRotationProbe();
			if (CargoFrame.IsValid())
			{
				FCoreDelegates::OnEndFrame.Remove(CargoFrame);
				CargoFrame.Reset();
			}
			if (bWatchingAbilityTags) WatchAbilityTags(false);
			if (OriginalInput.IsValid() && ServerGrants[TestPlayer].InputTag != OriginalInput)
				SetTrialInput(OriginalInput);
			if (ManaHandle.IsValid() && ServerGrants[TestPlayer].ASC.IsValid())
			{
				ServerGrants[TestPlayer].ASC->GetGameplayAttributeValueChangeDelegate(UHealthAttributeSet::GetManaAttribute()).Remove(ManaHandle);
				ManaHandle.Reset();
			}
			if (TearDownHandle.IsValid())
			{
				FWorldDelegates::OnWorldBeginTearDown.Remove(TearDownHandle);
				TearDownHandle.Reset();
			}
			FloatOverride.Reset();
			DoubleOverride.Reset();
			ModeOverride.Reset();
		}

		~FTrial() { ResetOverrides(); }

		void OnTearDown(UWorld* World)
		{
			if (World == Server.Get()) ResetOverrides();
		}

		bool ConfigureCart()
		{
			for (auto* Data : TestDefaults->Fragments)
			{
				if (!IsValid(Data) || Data->GetClass()->GetFName() != TEXT("B_J_SpecificData_C")) continue;
				if (TrialKg > 0.f)
				{
					// Guard the exact serialized type so a double's original precision
					// survives the test. The CDO pins the instanced fragment throughout.
					auto* Field = Data->GetClass()->FindPropertyByName(TEXT("TKMass"));
					if (auto* Single = CastField<FFloatProperty>(Field))
						FloatOverride = MakeUnique<TGuardValue<float>>(*Single->ContainerPtrToValuePtr<float>(Data), TrialKg);
					else if (auto* Real = CastField<FDoubleProperty>(Field))
						DoubleOverride = MakeUnique<TGuardValue<double>>(*Real->ContainerPtrToValuePtr<double>(Data), double(TrialKg));
					else return false;
				}
				return ServerRest.ReadCart(*Data) && (TrialKg == 0.f || ServerRest.CartHeld.MassKg == TrialKg);
			}
			return false;
		}

		bool Press(int32 Index)
		{
			const auto& Grant = OwnerGrants[Index];
			if (!Grant.ASC.IsValid() || bHeld[Index]) return false;
			bHeld[Index] = true;
			Grant.ASC->PressInputWithTag(Grant.InputTag);
			const auto* Spec = Grant.FindUnique();
			return Spec && Spec->Handle == Grant.Handle && Spec->IsActive() && !Grant.LegacyActive();
		}

		void Release(int32 Index)
		{
			if (!bHeld[Index]) return;
			bHeld[Index] = false;
			const auto& Grant = OwnerGrants[Index];
			if (Grant.ASC.IsValid()) Grant.ASC->ReleaseInputWithTag(Grant.InputTag);
		}

		bool RightMouse(bool bDown)
		{
			auto* PC = Local[TestPlayer].IsValid() ? Cast<APlayerController>(Local[TestPlayer]->GetController()) : nullptr;
			auto* Viewport = PC ? PC->GetWorld()->GetGameViewport() : nullptr;
			if (!Viewport || !Viewport->Viewport) return false;
			FInputKeyEventArgs Event(Viewport->Viewport, IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(),
				EKeys::RightMouseButton, bDown ? IE_Pressed : IE_Released, bDown ? 1.f : 0.f, false, FPlatformTime::Cycles64());
			PC->InputKey(Event);
			bRightDown = bDown;
			return true;
		}

		bool SendAlt(bool bDown)
		{
			auto* PC = Local[TestPlayer].IsValid() ? Cast<APlayerController>(Local[TestPlayer]->GetController()) : nullptr;
			auto* Viewport = PC ? PC->GetWorld()->GetGameViewport() : nullptr;
			if (!Viewport || !Viewport->Viewport) return false;
			FInputKeyEventArgs Event(Viewport->Viewport, IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(),
				EKeys::LeftAlt, bDown ? IE_Pressed : IE_Released, bDown ? 1.f : 0.f, false, FPlatformTime::Cycles64());
			const bool bHandled = PC->InputKey(Event);
			UE_LOG(LogTemp, Display, TEXT("JellyTK Alt pawn=%s press=%d handled=%d"),
				*GetNameSafe(PC->GetPawn()), bDown, bHandled);
			bAltDown = bDown;
			return true;
		}

		void StopRotationProbe()
		{
			if (RotationFrame.IsValid())
			{
				FCoreDelegates::OnEndFrame.Remove(RotationFrame);
				RotationFrame.Reset();
			}
			if (bAltDown) SendAlt(false);
		}

		void SampleRotation()
		{
			if (RotationFailure || !Server.IsValid() || Step != EStep::AbilityHeld) return;
			auto* Pawn = Local[TestPlayer].Get();
			auto* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
			const auto* Flag = Pawn ? FindFProperty<FBoolProperty>(Pawn->GetClass(), TEXT("AltHold")) : nullptr;
			auto* Input = PC ? ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()) : nullptr;
			if (!Input || !Flag) { RotationFailure = TEXT("missing AltHold or Enhanced Input"); return; }
			const double Now = Server->GetTimeSeconds();
			++RotationFrames;
			const bool bFlag = Flag->GetPropertyValue_InContainer(Pawn);
			const bool bKey = PC->IsInputKeyDown(EKeys::LeftAlt);
			bObservedAltKey |= bKey;
			bObservedAltFlag |= bFlag;
			const bool bRotating = bFlag || bKey;
			CameraDegrees = FMath::Max(CameraDegrees, FMath::RadiansToDegrees(RotationView.AngularDistance(PC->GetControlRotation().Quaternion())));
			if (RotationSince < 0. && !bRotating) return;
			for (int32 I = 0; I < 3; ++I)
			{
				auto* Body = I ? Copies[I - 1].Get() : Beam.Get();
				if (!Body || !IsValid(Body->GetMesh())) { RotationFailure = TEXT("missing rotation replica"); return; }
				const FQuat Pose = Body->GetVisualTransform().GetRotation();
				if (RotationSince < 0.) RotationStart[I] = Pose;
				const double Angle = FMath::RadiansToDegrees(RotationStart[I].AngularDistance(Pose));
				RotationDegrees[I] = FMath::Max(RotationDegrees[I], Angle);
			}
			if (RotationSince < 0.) RotationSince = Now;
			if (!bAltDown) { bAltCleared |= !bRotating; return; }
			if (!bRotating) { RotationFailure = TEXT("AltHold ended before key release"); return; }
			// Queue one action per frame at most. Keep Alt down until the final
			// action has gone through the local player's Enhanced Input stack.
			if (InjectedDegrees >= 70)
			{
				if (!SendAlt(false)) RotationFailure = TEXT("failed to release Alt");
				else AltReleasedAt = Now;
				return;
			}
			const int32 Goal = FMath::Min(70, FMath::FloorToInt((Now - RotationSince) * 87.5));
			const int32 Delta = FMath::Clamp(Goal - InjectedDegrees, 0, 3);
			if (Delta <= 0) return;
			Input->InjectInputForAction(LookAction.Get(), FInputActionValue(FVector2D(Delta, 0.)), {}, {});
			InjectedDegrees += Delta;
		}

		void OnMana(const FOnAttributeChangeData& Change)
		{
			if (bAbilityTrial && HoldCost > CostAtStop && (Step == EStep::AbilityHeld || Step == EStep::AbilityRepeat))
				ManaGainedDuringHold += FMath::Max(0.f, Change.NewValue - Change.OldValue);
			// Count actual server deltas by effect, independently of regen and throw cost.
			const auto* Mod = Change.GEModData;
			if (!Mod || !Mod->EffectSpec.Def) return;
			const FName Name = Mod->EffectSpec.Def->GetClass()->GetFName();
			const float Cost = FMath::Max(0.f, Change.OldValue - Change.NewValue);
			if (Name == TEXT("GE_J_ThrowChargeCost_C")) ThrowCost += Cost;
			if (bAbilityTrial && Name == TEXT("GE_J_Tele_Cost_C") && Cost > 0.f) ++ExtraCosts;
			if (bAbilityTrial && Name == TEXT("GE_Telekinetic_C") && Cost > 0.f)
			{
				HoldCost += Cost;
				++HoldTicks;
			}
		}

		bool BeginCharge()
		{
			auto* ASC = ServerGrants[TestPlayer].ASC.Get();
			if (!ASC || !OwnerGrants[TestPlayer].ThrowIdle() || !ServerGrants[TestPlayer].ThrowIdle()) return false;
			ManaHandle = ASC->GetGameplayAttributeValueChangeDelegate(UHealthAttributeSet::GetManaAttribute()).AddSP(AsShared(), &FTrial::OnMana);
			return RightMouse(true);
		}

		bool CostMatches() const
		{
			if (ThrowInput == EThrowInput::Cancel) return ThrowCost == 0.f;
			if (ThrowInput == EThrowInput::Quick) return ThrowCost > 0.f && ThrowCost < 29.f;
			return FMath::IsNearlyEqual(ThrowCost, 30.f, 1.f);
		}

		void AdvanceCharge(double Now, double Age)
		{
			auto& Owner = OwnerGrants[TestPlayer];
			const auto* LocalSpec = Owner.ThrowSpec();
			const auto* ServerSpec = ServerGrants[TestPlayer].ThrowSpec();
			if (!LocalSpec || !ServerSpec || Age > 3.) return Finish(TEXT("throw charge unavailable or timed out"));
			if (ThrowCost > 0.f || (Beam.IsValid() && (Beam->GetThrowCount() || Beam->GetPendingThrowCount())))
				return Finish(TEXT("throw or mana cost before RMB release"));
			const bool bCharging = LocalSpec->IsActive() && ServerSpec->IsActive() && Owner.Charging();
			bSawCharge |= bCharging;
			if (!bSawCharge) return Schedule();
			if (ThrowInput == EThrowInput::Cancel)
			{
				if (Age < .35) return Schedule();
				if (bHeld[TestPlayer])
				{
					Release(TestPlayer);
					return Schedule();
				}
				if (Owner.Charging() || LocalSpec->IsActive() || ServerSpec->IsActive()) return Schedule();
			}
			else
			{
				if (!bCharging) return Finish(TEXT("GA or charging flag ended before RMB release"));
				if (Age < (ThrowInput == EThrowInput::Quick ? .12 : 1.12)) return Schedule();
			}
			FVector Eye;
			FRotator View;
			CastChecked<APlayerController>(Local[TestPlayer]->GetController())->GetPlayerViewPoint(Eye, View);
			Forward = View.Vector().GetSafeNormal2D();
			Launch[0] = Fixture->GetRootComponent()->Bounds.Origin;
			if (ThrowInput == EThrowInput::Legacy) Launch[1] = LocalFixture->GetRootComponent()->Bounds.Origin;
			else for (int32 I = 0; I < 2; ++I)
			{
				if (!Copies[I].IsValid() || !IsValid(Copies[I]->GetMesh())) return Finish(TEXT("missing copy during charge"));
				Launch[I + 1] = Copies[I]->GetMesh()->Bounds.Origin;
			}
			ChargeSeconds = Age;
			if (!RightMouse(false)) return Finish(TEXT("RMB release failed"));
			Since = Now;
			Schedule();
		}

		void Finish(const TCHAR* Failure)
		{
			if (Mode == ELomItemTelekinesisMode::Legacy)
				UE_LOG(LogTemp, Display, TEXT("JellyTK legacy pull serverCm=%.1f clientCm=%.1f cart=%d turns=%d"),
					LegacyPull[0], LegacyPull[1], bCart, LegacyTurns);
			if (bAbilityTrial)
				UE_LOG(LogTemp, Display, TEXT("JellyTK rotation %s player=%d input=%d server=%.1f copies=%.1f/%.1f camera=%.2f altCleared=%d frames=%d key=%d flag=%d"),
					Failure ? TEXT("failed") : TEXT("ok"), TestPlayer, InjectedDegrees, RotationDegrees[0],
					RotationDegrees[1], RotationDegrees[2], CameraDegrees, bAltCleared, RotationFrames, bObservedAltKey, bObservedAltFlag);
			if (bRightDown) RightMouse(false);
			for (int32 I = 0; I < 2; ++I) Release(I);
			// Destroy only the test's own actors, never the rest of the cart contents.
			if (ExtraCargo.IsValid()) ExtraCargo->Destroy();
			if (Cargo.IsValid()) Cargo->Destroy();
			if (bWorldTrial && Fixture.IsValid()) Fixture->Destroy();
			ResetOverrides();
			if (Beam.IsValid() && Manual::Session.Beam == Beam) StopPilot(Server.Get());
			for (int32 I = 0; I < 2; ++I)
				if (Local[I].IsValid() && Local[I]->IsLocallyControlled() && Local[I]->GetController())
					Local[I]->GetController()->SetControlRotation(InitialView[I]);
			if (Failure)
			{
				if (bAbilityTrial)
					UE_LOG(LogTemp, Warning, TEXT("JellyTK ability player=%d canceled=%d ticks=%d mana=%.2f extra=%d gained=%.2f lostTag=%s"),
						TestPlayer, bCanceled, HoldTicks, HoldCost, ExtraCosts, ManaGainedDuringHold, *InterruptedHoldTag.ToString());
				if (ThrowInput != EThrowInput::None)
					UE_LOG(LogTemp, Warning, TEXT("JellyTK throw player=%d lift=%.1f server=%.1f copies=%.1f/%.1f charge=%.2f active=%d mana=%.2f"),
						TestPlayer, Peak, Travel[0], Travel[1], Travel[2], ChargeSeconds, bSawCharge, ThrowCost);
				if (bCart)
					UE_LOG(LogTemp, Warning, TEXT("JellyTK cart restKg=%.2f tkKg=%.2f soloLift=%.1f drag=%.1f lift=%.1f afterDrop=%.1f"),
						ServerRest.CartRest.MassKg, ServerRest.CartHeld.MassKg, SoloHeight, DragCm, Peak, RemainingHeight);
				if (bWithCargo)
					UE_LOG(LogTemp, Warning, TEXT("JellyTK cargo samples=%d lost=%d maxCm=%.3f maxDeg=%.3f"),
						CargoSamples, bLostCargo, CargoErrorCm, CargoErrorDeg);
				UE_LOG(LogTemp, Warning, TEXT("JellyTK trial world=%d stage=%d FAIL %s"), bWorldTrial, int32(Step), Failure);
				return;
			}
			if (bAbilityTrial)
			{
				UE_LOG(LogTemp, Display, TEXT("JellyTK %s PASS player=%d host=%d tag=%s temporary=%s restored=1 active=1 cue=1 regenBlocked=1 ticks=%d mana=%.2f canceled=1 regrab=1 clean=1 sustained=%.2f gained=%.2f"),
					bHostTrial ? TEXT("AbilityHostTrial") : TEXT("AbilityTrial"), TestPlayer, Local[TestPlayer]->HasAuthority(),
					*OriginalInput.ToString(), *TemporaryInput.ToString(), HoldTicks, HoldCost, SustainedSeconds, ManaGainedDuringHold);
				return;
			}
			if (ThrowInput != EThrowInput::None)
			{
				const TCHAR* Name = ThrowInput == EThrowInput::Cancel ? TEXT("ThrowCancelTrial")
					: ThrowInput == EThrowInput::Legacy ? TEXT("ThrowLegacyTrial")
					: ThrowInput == EThrowInput::Quick ? TEXT("ThrowQuickTrial")
					: ThrowInput == EThrowInput::Host ? TEXT("ThrowHostTrial") : TEXT("ThrowTrial");
				UE_LOG(LogTemp, Display, TEXT("JellyTK %s PASS player=%d host=%d lift=%.1f server=%.1f copies=%.1f/%.1f gasClean=1 charge=%.2f mana=%.2f"),
					Name, TestPlayer, Local[TestPlayer]->HasAuthority(), Peak, Travel[0], Travel[1], Travel[2], ChargeSeconds, ThrowCost);
				return;
			}
			if (Mode != ELomItemTelekinesisMode::SharedPhysics)
			{
				if (bLegacyRotation)
					UE_LOG(LogTemp, Display, TEXT("JellyTK LegacyRotationTrial PASS client=%d turns=%d ownerDuringHold=0"), TestPlayer, LegacyTurns);
				UE_LOG(LogTemp, Display, TEXT("JellyTK ItemMode PASS mode=%s client=%d directHit=1 shared=0 ownerDuringHold=0 released=1 cart=%d"),
					*UEnum::GetValueAsString(Mode), TestPlayer, bCart);
				return;
			}
			if (bCart)
			{
				if (bWithCargo)
					UE_LOG(LogTemp, Display, TEXT("JellyTK CartCargoTrial PASS samples=%d maxCm=%.3f maxDeg=%.3f noLoad=1 unloaded=1 massRestored=1"),
						CargoSamples, CargoErrorCm, CargoErrorDeg);
				UE_LOG(LogTemp, Display, TEXT("JellyTK %s PASS drag=%.1f lift=%.1f grips=1/2/1/0 landed=1 smoothSync=0 ownerUnchanged=1 restored=1 cargo=%d restKg=%.2f tkKg=%.2f soloLift=%.1f afterDrop=%.1f soloThrow=0"),
					TrialKg > 0.f ? TEXT("CartMassTrial") : TEXT("CartWorldTrial"), DragCm, Peak, bWithCargo,
					ServerRest.CartRest.MassKg, ServerRest.CartHeld.MassKg, SoloHeight, RemainingHeight);
				return;
			}
			if (bWorldTrial)
			{
				UE_LOG(LogTemp, Display, TEXT("TK09 WorldTrial PASS grips=2 lift=%.1f ownerUnchanged=1 gmdPreserved=2 pickupSurvived=1 singleSupport=1 regrab=2 restored=1"), Peak);
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("JellyTK trial solo=1 pair=2 lift=%.1f cancel=1 regrab=2 voteCleared=1 gmdPreserved=2 legacyActive=0 PASS"), Peak);
		}

		void Schedule()
		{
			FTimerHandle Timer;
			Server->GetTimerManager().SetTimer(Timer,
				FTimerDelegate::CreateWeakLambda(Server.Get(), [Self=AsShared()] { Self->Advance(); }), .05f, false);
		}

		bool SpawnFixture(APawn* First, APawn* Second)
		{
			// Match a regular deferred world spawn. Only the world subsystem can bind it.
			auto* Class = LoadClass<AActor>(nullptr, bCart
				? TEXT("/Game/Jelly/Items/Base/B_Pickupable_Cart.B_Pickupable_Cart_C")
				: TEXT("/Game/Jelly/Items/Base/B_Pickupable.B_Pickupable_C"));
			auto* Definition = LoadClass<ULomInventoryItemDefinition>(nullptr, bCart
				? TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_Cart.ID_A_Cart_C")
				: TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_MetalBox.ID_A_MetalBox_C"));
			const auto* Field = Class ? FindFProperty<FClassProperty>(Class, TEXT("InventoryItemDef")) : nullptr;
			FBox Bounds(ForceInit);
			FTransform Spawn;
			// Legacy has a 300 cm reach. Center its placement search on the client
			// that will actually press Fire, regardless of the listen host's spawn.
			if ((bCart && Mode != ELomItemTelekinesisMode::SharedPhysics) || ThrowInput == EThrowInput::Legacy)
			{
				if (ThrowInput == EThrowInput::Legacy ? TestPlayer == 1 : Local[0]->HasAuthority()) First = Second;
				Second = First;
			}
			if (!Field || !Definition || !LomTKPickupAdapter::GetItemBounds(bCart ? TEXT("cart") : TEXT("box"), Bounds)
				|| !Manual::FindSpawn(Server.Get(), First, Second, Spawn, Bounds)) return false;
			if (Mode != ELomItemTelekinesisMode::SharedPhysics || TrialKg > 0.f)
			{
				if (!FApp::IsUnattended() || !FParse::Param(FCommandLine::Get(), TEXT("JellyTKItemModeTrial"))) return false;
				TearDownHandle = FWorldDelegates::OnWorldBeginTearDown.AddSP(AsShared(), &FTrial::OnTearDown);
			}
			TestDefaults.Reset(Definition->GetDefaultObject<ULomInventoryItemDefinition>());
			if (bCart && !ConfigureCart()) return false;
			if (Mode != ELomItemTelekinesisMode::SharedPhysics)
			{
				ModeOverride = MakeUnique<TGuardValue<ELomItemTelekinesisMode>>(TestDefaults->TelekinesisMode, Mode);
			}
			AActor* Item = Server->SpawnActorDeferred<AActor>(Class, Spawn, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!IsValid(Item)) return false;
			Fixture = Item;
			Field->SetObjectPropertyValue_InContainer(Item, Definition);
			Item->FinishSpawning(Spawn);
			return Fixture.IsValid();
		}

		bool SpawnCargo(bool bExtra = false)
		{
			auto* Class = LoadClass<AActor>(nullptr, TEXT("/Game/Jelly/Items/Base/B_Pickupable.B_Pickupable_C"));
			auto* ID = LoadClass<ULomInventoryItemDefinition>(nullptr, TEXT("/Game/AllienTookMyStaff/ItemsS/ID_A_Lock.ID_A_Lock_C"));
			const auto* Field = Class ? FindFProperty<FClassProperty>(Class, TEXT("InventoryItemDef")) : nullptr;
			const auto* Offset = FindFProperty<FStructProperty>(Fixture->GetClass(), TEXT("InsideOffset"));
			FBox Bounds(ForceInit);
			if (!Field || !ID || !Offset || Offset->Struct != TBaseStructure<FVector>::Get()
				|| !LomTKPickupAdapter::GetItemBounds(TEXT("lock"), Bounds)) return false;
			// Drop the loose pickup through the open top, without attaching it or
			// setting ContainedItems. The cart's own scan must detect it.
			const FVector Shift(0., bReload ? (bExtra ? 13. : -13.) : 0., 0.);
			const FVector Center = Fixture->GetActorTransform().TransformPosition(*Offset->ContainerPtrToValuePtr<FVector>(Fixture.Get()) + Shift);
			const FVector Above = Center + FVector(0., 0., (bExtra ? 90. : 30.) + Bounds.GetExtent().Z);
			const FTransform Spawn(Fixture->GetActorQuat(), Above - Fixture->GetActorQuat().RotateVector(Bounds.GetCenter()));
			AActor* Lock = Server->SpawnActorDeferred<AActor>(Class, Spawn, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!IsValid(Lock)) return false;
			if (bExtra) ExtraCargo = Lock;
			else Cargo = Lock;
			Field->SetObjectPropertyValue_InContainer(Lock, ID);
			Lock->FinishSpawning(Spawn);
			return IsValid(Lock);
		}

		bool CheckReload()
		{
			// Exercise the server grip on an already seated, query-only pickup.
			// The original fixture still goes through normal player input for the cart.
			auto* Cart = Cast<ALomTKJellyPickupBody>(Beam.Get());
			if (!Cart || Cart->GetCarriedItem(0) != Cargo.Get()) return false;
			if (!bRegripped)
			{
				auto* Pawn = ServerGrants[0].ASC.IsValid() ? Cast<APawn>(ServerGrants[0].ASC->GetAvatarActor()) : nullptr;
				for (TActorIterator<ALomTKJellyPickupBody> It(Server.Get()); It; ++It)
				{
					if (It->GetExternalPickup() != Cargo.Get() || !It->GetMesh()) continue;
					const FVector Point = It->GetMesh()->Bounds.Origin;
					if (!It->TryGrip(Pawn, 1, Point, Point)) return false;
					bRegripped = It->GetMesh()->IsSimulatingPhysics() && !Cart->GetCarriedItem(0);
					It->ReleaseGrip(Pawn, 1);
					if (!bRegripped || !SpawnCargo(true)) Finish(TEXT("failed to extract or reload cargo"));
					return false;
				}
				return false;
			}
			auto* Extra = ExtraCargo.IsValid() ? Cast<UPrimitiveComponent>(ExtraCargo->GetRootComponent()) : nullptr;
			if (!Extra) return false;
			if (!bHeavyLoad && Extra->IsSimulatingPhysics())
			{
				// Change only this transient server fixture, never the shared ItemDefinition.
				Extra->SetMassOverrideInKg(NAME_None, 25.f);
				bHeavyLoad = FMath::IsNearlyEqual(Extra->GetMass(), 25.f, .01f);
			}
			return bHeavyLoad && Cart->GetCarriedItem(1) == ExtraCargo.Get() && !Extra->IsSimulatingPhysics();
		}

		bool HasCargo() const
		{
			const auto* Items = FindFProperty<FArrayProperty>(Fixture->GetClass(), TEXT("ContainedItems"));
			const auto* Entry = Items ? CastField<FObjectPropertyBase>(Items->Inner) : nullptr;
			if (!Cargo.IsValid() || !Entry || Cargo->GetOwner()) return false;
			FScriptArrayHelper Array(Items, Items->ContainerPtrToValuePtr<void>(Fixture.Get()));
			for (int32 I = 0; I < Array.Num(); ++I)
				if (Entry->GetObjectPropertyValue(Array.GetRawPtr(I)) == Cargo.Get()) return true;
			return false;
		}

		bool BindCargoCopies()
		{
			for (int32 I = 0; I < 3; ++I)
			{
				const auto* Cart = Cast<ALomTKJellyPickupBody>(I ? Copies[I - 1].Get() : Beam.Get());
				auto* Item = Cart ? Cart->GetCarriedItem(0) : nullptr;
				const auto* Mesh = IsValid(Item) ? Cast<UPrimitiveComponent>(Item->GetRootComponent()) : nullptr;
				if (!IsValid(Mesh) || Item->GetOwner() || Mesh->IsSimulatingPhysics()) return false;
				if (bReload && !Cart->GetCarriedItem(1)) return false;
				if (!I)
				{
					if (Item != Cargo.Get()) return false;
					CargoSeat = Item->GetActorTransform().GetRelativeTransform(Cart->GetVisualTransform());
				}
				else CargoCopies[I - 1] = Item;
			}
			// Timers fire before post-physics presentation. Measure once all PIE worlds
			// have finished, including frames that change the cart's visual mesh.
			if (bReload) UE_LOG(LogTemp, Display, TEXT("JellyTK cart regrip=1 reseated=1 count=2 secondKg=25"));
			CargoFrame = FCoreDelegates::OnEndFrame.AddSP(AsShared(), &FTrial::SampleCargo);
			return true;
		}

		void SampleCargo()
		{
			if (Step == EStep::Unload || Step == EStep::Cleanup || bLostCargo) return;
			for (int32 I = 0; I < 3; ++I)
			{
				const auto* Cart = Cast<ALomTKJellyPickupBody>(I ? Copies[I - 1].Get() : Beam.Get());
				const auto* Item = I ? CargoCopies[I - 1].Get() : Cargo.Get();
				const auto* Mesh = Item ? Cast<UPrimitiveComponent>(Item->GetRootComponent()) : nullptr;
				if (!Cart || !Mesh || Cart->GetCarriedItem(0) != Item || (bReload && !Cart->GetCarriedItem(1))
					|| Item->GetOwner() || Mesh->IsSimulatingPhysics()
					|| !Mesh->IsQueryCollisionEnabled() || Mesh->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block)
				{
					bLostCargo = true;
					return;
				}
				const FTransform Pose = Item->GetActorTransform().GetRelativeTransform(Cart->GetVisualTransform());
				CargoErrorCm = FMath::Max(CargoErrorCm, FVector::Dist(Pose.GetLocation(), CargoSeat.GetLocation()));
				CargoErrorDeg = FMath::Max(CargoErrorDeg, FMath::RadiansToDegrees(Pose.GetRotation().AngularDistance(CargoSeat.GetRotation())));
			}
			++CargoSamples;
		}

		bool CargoReleased() const
		{
			if (bReload)
			{
				const auto* Extra = ExtraCargo.IsValid() ? Cast<UPrimitiveComponent>(ExtraCargo->GetRootComponent()) : nullptr;
				if (!Extra || !Extra->IsSimulatingPhysics() || !FMath::IsNearlyEqual(Extra->GetMass(), 25.f, .01f)) return false;
			}
			for (int32 I = 0; I < 3; ++I)
			{
				const auto* Cart = Cast<ALomTKJellyPickupBody>(I ? Copies[I - 1].Get() : Beam.Get());
				const auto* Item = I ? CargoCopies[I - 1].Get() : Cargo.Get();
				const auto* Mesh = Item ? Cast<UPrimitiveComponent>(Item->GetRootComponent()) : nullptr;
				if (!Cart || Cart->GetCarriedItem(0) || !Mesh || Item->GetOwner() || !Mesh->IsSimulatingPhysics()
					|| !FMath::IsNearlyEqual(Mesh->GetMass(), 1.f, .01f) || !Mesh->IsGravityEnabled()
					|| Mesh->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block) return false;
			}
			for (TActorIterator<ALomTKJellyPickupBody> It(Server.Get()); It; ++It)
				if (It->IsWorldPickup() && It->GetExternalPickup() == Cargo.Get()) return It->IsAvailableForGrip();
			return false;
		}

		bool ProbePush(AActor* Item) const
		{
			// Broadcast the same server event as a side hit, without moving a player.
			const auto& Remote = ServerGrants[Local[0]->HasAuthority() ? 1 : 0];
			auto* Pawn = Remote.ASC.IsValid() ? Cast<APawn>(Remote.ASC->GetAvatarActor()) : nullptr;
			auto* Other = Pawn ? Cast<UPrimitiveComponent>(Pawn->GetRootComponent()) : nullptr;
			auto* Mesh = Item ? Cast<UPrimitiveComponent>(Item->GetRootComponent()) : nullptr;
			const auto* Grab = Item ? FindFProperty<FBoolProperty>(Item->GetClass(), TEXT("CanGrab")) : nullptr;
			if (!Other || !Mesh || !Grab || !Pawn->HasAuthority() || Pawn->IsLocallyControlled() || !Pawn->IsPlayerControlled()
				|| !Mesh->OnComponentHit.IsBound() || Item->GetOwner() || !CartSyncStopped(*Item)) return false;
			auto Hit = [&]()
			{
				const FHitResult Contact(Pawn, Other, Item->GetActorLocation(), FVector::ForwardVector);
				Mesh->OnComponentHit.Broadcast(Mesh, Pawn, Other, FVector::ZeroVector, Contact);
			};
			Hit();
			UE_LOG(LogTemp, Display, TEXT("JellyTK push item=%s remote=%s canGrab=%d owner=%s"),
				*Item->GetName(), *Pawn->GetName(), Grab->GetPropertyValue_InContainer(Item), *GetNameSafe(Item->GetOwner()));
			if (Item->GetOwner() || !ULomTKPickupLibrary::HasSharedPickupBinding(Item)) return false;
			// Standing can reset the legacy permission independently of the binding.
			auto* Start = Item->FindFunction(TEXT("PlayerStartStanding"));
			auto* Stop = Item->FindFunction(TEXT("PlayerStopStanding"));
			if (!Start || !Stop || Start->NumParms || Stop->NumParms) return false;
			Item->ProcessEvent(Start, nullptr);
			Item->ProcessEvent(Stop, nullptr);
			Hit();
			UE_LOG(LogTemp, Display, TEXT("JellyTK push afterStanding item=%s canGrab=%d owner=%s remoteOwner=%d"),
				*Item->GetName(), Grab->GetPropertyValue_InContainer(Item), *GetNameSafe(Item->GetOwner()), Item->GetOwner() == Pawn);
			if (Item->GetOwner() || !Mesh->IsSimulatingPhysics()) return false;
			for (TActorIterator<ALomTKJellyPickupBody> It(Server.Get()); It; ++It)
			{
				if (It->GetExternalPickup() != Item) continue;
				const FVector Point = Mesh->Bounds.Origin;
				if (!It->TryGrip(Pawn, 2, Point, Point)) return false;
				It->ReleaseGrip(Pawn, 2);
				return !Item->GetOwner() && It->IsAvailableForGrip();
			}
			return false;
		}

		static FVector CartTarget(const AActor& Cart, double Age)
		{
			// The center can be empty. Start at the lower quarter, then try the
			// floor and side wall if a particular viewing angle missed the mesh.
			const auto& Bounds = Cart.GetRootComponent()->Bounds;
			constexpr double Heights[] = { .25, .12, .40 };
			const double Height = Heights[FMath::FloorToInt(FMath::Max(0., Age - 1.) * 2.) % UE_ARRAY_COUNT(Heights)];
			return Bounds.Origin + FVector(0., 0., Bounds.BoxExtent.Z * (2. * Height - 1.));
		}

		static void AimCart(APawn* Pawn, const FVector& Target, ULomJellyTKPilot* Holding = nullptr)
		{
			auto* PC = CastChecked<APlayerController>(Pawn->GetController());
			FVector Eye;
			FRotator View;
			PC->GetPlayerViewPoint(Eye, View);
			const FRotator Focus = PC->GetControlRotation() + ((Target - Eye).Rotation() - View).GetNormalized();
			PC->SetControlRotation(FRotator(Focus.Pitch, Focus.Yaw, 0.).GetNormalized());
			if (Holding) Holding->AdjustDistance(static_cast<float>((Target - Eye).Size()) - Holding->GetHoldDistance());
		}

		static bool CartSyncStopped(const AActor& Actor, bool bLog = false)
		{
			for (const auto* Component : Actor.GetComponents())
			{
				if (!Component || Component->GetFName() != TEXT("SmoothSync")) continue;
				// A wake event can set the enable flag even after the adapter
				// unregisters the tick. Verify actual scheduling and replication.
				const bool bRegistered = Component->PrimaryComponentTick.IsTickFunctionRegistered();
				const bool bStopped = !bRegistered && !Component->GetIsReplicated() && !Component->IsActive();
				if (bLog || !bStopped)
					UE_LOG(LogTemp, Display, TEXT("JellyTK cart sync net=%d enabled=%d registered=%d replicated=%d active=%d"),
						int32(Actor.GetNetMode()), Component->IsComponentTickEnabled(), bRegistered,
						Component->GetIsReplicated(), Component->IsActive());
				return bStopped;
			}
			return false;
		}

		bool CheckLegacyPush(APawn* Pusher) const
		{
			auto* Item = Fixture.Get();
			auto* Mesh = Cast<UPrimitiveComponent>(Item->GetRootComponent());
			auto* Other = IsValid(Pusher) ? Cast<UPrimitiveComponent>(Pusher->GetRootComponent()) : nullptr;
			auto* Stand = Item->FindFunction(TEXT("PlayerStartStanding"));
			auto* Leave = Item->FindFunction(TEXT("PlayerStopStanding"));
			const auto* Grab = FindFProperty<FBoolProperty>(Item->GetClass(), TEXT("CanGrab"));
			if (!Mesh || !Other || !Mesh->OnComponentHit.IsBound() || !Pusher->HasAuthority() || Pusher->IsLocallyControlled()
				|| !Pusher->IsPlayerControlled() || !Stand || !Leave || Stand->NumParms || Leave->NumParms || !Grab) return false;
			const FHitResult Hit(Pusher, Other, Item->GetActorLocation(), FVector::ForwardVector);
			Mesh->OnComponentHit.Broadcast(Mesh, Pusher, Other, FVector::ZeroVector, Hit);
			if (Item->GetOwner()) return false;
			Item->ProcessEvent(Stand, nullptr);
			Item->ProcessEvent(Leave, nullptr);
			Mesh->OnComponentHit.Broadcast(Mesh, Pusher, Other, FVector::ZeroVector, Hit);
			UE_LOG(LogTemp, Display, TEXT("JellyTK legacy push afterStanding item=%s canGrab=%d owner=%s"),
				*Item->GetName(), Grab->GetPropertyValue_InContainer(Item), *GetNameSafe(Item->GetOwner()));
			return !Item->GetOwner() && Grab->GetPropertyValue_InContainer(Item) && Mesh->IsSimulatingPhysics();
		}

		void AdvanceItemMode(double Now, double Age)
		{
			if (!Fixture.IsValid() || Age > 8.) return Finish(TEXT("item mode fixture lost or timed out"));
			const bool bLegacy = Mode == ELomItemTelekinesisMode::Legacy;
			if (bLegacy && (Fixture->GetOwner() || (LocalFixture.IsValid() && LocalFixture->GetOwner())))
				return Finish(TEXT("legacy item acquired an actor owner"));
			const auto* CartMesh = bCart ? Cast<UStaticMeshComponent>(Fixture->GetRootComponent()) : nullptr;
			if (bCart && !IsValid(CartMesh)) return Finish(TEXT("missing cart physics mesh"));
			if (ULomTKPickupLibrary::AllowsLegacyTelekinesis(Fixture.Get()) != bLegacy)
				return Finish(TEXT("wrong server permission"));
			for (TActorIterator<ALomTKJellyPickupBody> It(Server.Get()); It; ++It)
				if (It->GetExternalPickup() == Fixture.Get()) return Finish(TEXT("unexpected shared binding"));
			if (Step == EStep::Aim)
			{
				if (Age < 1.) return Schedule();
				if (bCart && !ServerRest.MatchesProfile(*CartMesh, true, false)) return Schedule();
				const FVector Target = bCart ? CartTarget(*Fixture.Get(), Age) : Fixture->GetRootComponent()->Bounds.Origin;
				for (int32 I = 0; I < 2; ++I)
				{
					auto* Pawn = Local[I].Get();
					auto* Camera = Pawn->FindComponentByClass<UCameraComponent>();
					if (!Camera || Pawn->HasAuthority() || !OwnerGrants[I].Clean()) continue;
					if (ThrowInput == EThrowInput::Legacy && I != TestPlayer) continue;
					const FVector Start = Camera->GetComponentLocation();
					Pawn->GetController()->SetControlRotation((Target - Start).Rotation());
					FHitResult Hit;
					if (!Pawn->GetWorld()->LineTraceSingleByChannel(Hit, Start, Start + Camera->GetForwardVector() * 300.,
						ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(TKItemMode), false, Pawn))) continue;
					AActor* Replica = Hit.GetActor();
					if (!Replica || Replica->GetClass() != Fixture->GetClass()
						|| FVector::Dist(Replica->GetActorLocation(), Fixture->GetActorLocation()) > 15.) continue;
					const auto* ID = FindFProperty<FClassProperty>(Replica->GetClass(), TEXT("InventoryItemDef"));
					if (!ID || ID->GetObjectPropertyValue_InContainer(Replica) != TestDefaults->GetClass()) continue;
					if (bCart)
					{
						const auto* Authority = ServerGrants[I].ASC.IsValid() ? ServerGrants[I].ASC->GetAvatarActor() : nullptr;
						const auto* ServerPawn = Cast<APawn>(Authority);
						if (!ServerPawn || Hit.GetComponent() != Replica->GetRootComponent()
							|| FVector::DotProduct(ServerPawn->GetControlRotation().Vector(), Pawn->GetControlRotation().Vector()) < .995) continue;
					}
					if (ULomTKPickupLibrary::AllowsLegacyTelekinesis(Replica) != bLegacy)
						return Finish(TEXT("wrong client permission"));
					TestPlayer = I;
					LocalFixture = Replica;
					if (bLegacy)
					{
						if (Replica->GetOwner()) return Finish(TEXT("legacy client item already owned"));
						LegacyRest[0] = Fixture->GetActorLocation();
						LegacyRest[1] = Replica->GetActorLocation();
						LegacyYaw = Pawn->GetControlRotation().Yaw;
					}
					auto& Grant = OwnerGrants[I];
					bool bAttempted = false;
					auto Handle = Grant.ASC->AbilityActivatedCallbacks.AddLambda([&bAttempted](UGameplayAbility* Ability)
					{
						if (Ability && Ability->GetClass()->GetFName() == TEXT("GA_J_Telekinetic_C")) bAttempted = true;
					});
					bHeld[I] = true;
					Grant.ASC->PressInputWithTag(Grant.InputTag);
					Grant.ASC->AbilityActivatedCallbacks.Remove(Handle);
					if (!bAttempted) return Finish(TEXT("input did not reach original ability"));
					Step = EStep::Solo;
					Since = Now;
					break;
				}
				return Schedule();
			}
			const auto& Authority = ServerGrants[TestPlayer];
			const auto& Owner = OwnerGrants[TestPlayer];
			auto* Avatar = Authority.ASC.IsValid() ? Authority.ASC->GetAvatarActor() : nullptr;
			const auto* Picked = Avatar ? FindFProperty<FObjectPropertyBase>(Avatar->GetClass(), TEXT("PickedItem")) : nullptr;
			if (!Picked || !LocalFixture.IsValid() || !Authority.Clean() || !Owner.Clean())
				return Finish(TEXT("missing player state or shared ability active"));
			const auto* Held = Picked->GetObjectPropertyValue_InContainer(Avatar);
			const auto* LocalHeld = Picked->GetObjectPropertyValue_InContainer(Local[TestPlayer].Get());
			if (ThrowInput == EThrowInput::Legacy && Step == EStep::Vote)
			{
				if (bRightDown)
				{
					if (Held != Fixture.Get() || LocalHeld != LocalFixture.Get()) return Finish(TEXT("legacy dropped before throw release"));
					return AdvanceCharge(Now, Age);
				}
				Travel[0] = FMath::Max(Travel[0], FVector::DotProduct(Fixture->GetRootComponent()->Bounds.Origin - Launch[0], Forward));
				Travel[1] = FMath::Max(Travel[1], FVector::DotProduct(LocalFixture->GetRootComponent()->Bounds.Origin - Launch[1], Forward));
				if (Age < .5 || Held || LocalHeld || Owner.LegacyActive() || Authority.LegacyActive() || !Owner.ThrowIdle() || !Authority.ThrowIdle())
					return Schedule();
				if (!CostMatches()) return Finish(TEXT("legacy throw cost mismatch"));
				if (Travel[0] < 5. || Travel[1] < 5.) return Schedule();
				Release(TestPlayer);
				Step = EStep::Release;
				Since = Now;
				return Schedule();
			}
			if (Step == EStep::Solo)
			{
				if (bLegacy && Age > .3 && Held == Fixture.Get())
				{
					// Lift the aim and add lateral travel for carts that can only roll.
					auto* PC = Local[TestPlayer]->GetController();
					PC->SetControlRotation(FRotator(5., LegacyYaw + (bCart ? 12. : 0.), 0.));
					LegacyPull[0] = FMath::Max(LegacyPull[0], FVector::Dist(Fixture->GetActorLocation(), LegacyRest[0]));
					LegacyPull[1] = FMath::Max(LegacyPull[1], FVector::Dist(LocalFixture->GetActorLocation(), LegacyRest[1]));
				}
				if (!bLegacy && (Held || Fixture->GetOwner() || LocalFixture->GetOwner())) return Finish(TEXT("disabled item grabbed"));
				if (Age < 1.) return Schedule();
				if (bCart && !ServerRest.MatchesProfile(*CartMesh, true, bLegacy))
					return Finish(TEXT("unexpected legacy or disabled cart physics profile"));
				if (bLegacy)
				{
					if (Held != Fixture.Get() || LocalHeld != LocalFixture.Get() || !Owner.LegacyActive())
						return Finish(TEXT("legacy server or client grab missing"));
					bool bSync = false;
					for (const auto* Component : LocalFixture->GetComponents())
						if (Component && Component->GetFName() == TEXT("SmoothSync"))
							bSync = Component->IsComponentTickEnabled() && Component->PrimaryComponentTick.IsTickFunctionRegistered();
					if (!bSync) return Finish(TEXT("legacy client Smooth Sync not ticking"));
					if (LocalFixture->IsHidden() || !LocalFixture->GetRootComponent()->IsVisible())
						return Finish(TEXT("legacy client pickup hidden"));
					if (LegacyPull[0] < 5. || LegacyPull[1] < 5.)
					{
						if (Age > 4.) return Finish(TEXT("legacy pull did not move item on both peers"));
						return Schedule();
					}
					if (bLegacyRotation)
					{
						if (Age < 1.5) return Schedule();
						if (!LegacyTurns)
						{
							LegacyStart[0] = Fixture->GetActorQuat();
							LegacyStart[1] = LocalFixture->GetActorQuat();
						}
						if (LegacyTurns < 10)
						{
							if (!ULomTKPickupLibrary::RotateSharedPickup(Local[TestPlayer].Get(), FVector2D(4., 0.)))
								return Finish(TEXT("legacy client rotation input rejected"));
							++LegacyTurns;
							LastLegacyTurn = Now;
							return Schedule();
						}
						if (Now - LastLegacyTurn < .45) return Schedule();
						const double Turn = FMath::RadiansToDegrees(LegacyStart[0].AngularDistance(Fixture->GetActorQuat()));
						const double LocalTurn = FMath::RadiansToDegrees(LegacyStart[1].AngularDistance(LocalFixture->GetActorQuat()));
						const double Gap = FMath::RadiansToDegrees(Fixture->GetActorQuat().AngularDistance(LocalFixture->GetActorQuat()));
						UE_LOG(LogTemp, Display, TEXT("JellyTK legacy turn server=%.1f client=%.1f gap=%.1f"), Turn, LocalTurn, Gap);
						if (Turn < 10. || LocalTurn < 10. || Gap > 10.)
						{
							if (Now - LastLegacyTurn > 1.5) return Finish(TEXT("legacy rotation did not converge"));
							return Schedule();
						}
					}
				}
				if (ThrowInput == EThrowInput::Legacy)
				{
					if (!BeginCharge()) return Finish(TEXT("legacy throw input unavailable"));
					Step = EStep::Vote;
					Since = Now;
					return Schedule();
				}
				Release(TestPlayer);
				Since = Now;
				Step = EStep::Release;
				return Schedule();
			}
			if (Age < .4 || Held || (bLegacy && LocalHeld) || Fixture->GetOwner() || Owner.LegacyActive() || Authority.LegacyActive()) return Schedule();
			if (bCart && !ServerRest.MatchesProfile(*CartMesh, true, false)) return Schedule();
			if (bLegacy && Step == EStep::Release)
			{
				if (!CheckLegacyPush(Cast<APawn>(Avatar))) return Finish(TEXT("legacy push or step-off changed owner or physics"));
				Step = EStep::Cleanup;
				Since = Now;
				return Schedule();
			}
			return Finish(nullptr);
		}

		void AdvanceAbility(double Now, double Age)
		{
			auto& Owner = OwnerGrants[TestPlayer];
			auto& Authority = ServerGrants[TestPlayer];
			if (!Authority.ASC.IsValid() || !Owner.ASC.IsValid()) return Finish(TEXT("lost ability system"));
			const bool bActive = Step == EStep::AbilityHeld || Step == EStep::AbilityRepeat;
			if (Age >= .4 && Step != EStep::Aim)
			{
				for (const auto& Copy : Copies)
				{
					if (!CartSyncStopped(*Copy->GetExternalPickup())) return Finish(TEXT("grip restarted Smooth Sync"));
					if ((Copy->GetMesh()->GetOverlayMaterial() != nullptr) != bActive)
						return Finish(TEXT("pickup overlay did not follow the replicated grip"));
					if (!Copy->IsShowingVisualMesh()) continue;
					TInlineComponentArray<UStaticMeshComponent*> Meshes(Copy.Get());
					for (auto* Component : Meshes)
						if (Component->IsVisible() && Component->GetOverlayMaterial() != Copy->GetMesh()->GetOverlayMaterial())
							return Finish(TEXT("client visual is missing the grip overlay"));
				}
			}
			int32 Effects = 0;
			for (const auto Handle : Authority.ASC->GetActiveEffects(FGameplayEffectQuery()))
			{
				const auto* Effect = Authority.ASC->GetActiveGameplayEffect(Handle);
				if (Effect && Effect->Spec.Def && Effect->Spec.Def->GetClass()->GetFName() == TEXT("GE_Telekinetic_C")) ++Effects;
			}
			if (Effects > 1 || ExtraCosts || !FMath::IsNearlyEqual(HoldCost, HoldTicks * .5f, .01f))
				return Finish(TEXT("duplicate telekinesis effect or unexpected mana cost"));
			if (ManaGainedDuringHold > 0.f) return Finish(TEXT("mana increased while holding the pickup"));
			if (InterruptedHoldTag.IsValid()) return Finish(TEXT("hold tag disappeared before cancellation or release"));
			if (!Owner.NewGrant(bActive) || !Authority.NewGrant(bActive)
				|| !Owner.HoldEffects(bActive) || !Authority.HoldEffects(bActive)
				|| Effects != int32(bActive) || (!bActive && (!Owner.Clean() || !Authority.Clean())))
			{
				// Allow initial replication and the separate post-spend regen block to settle.
				if (HoldObservedSince >= 0. || Age >= 9.)
				{
					UE_LOG(LogTemp, Warning, TEXT("JellyTK ability expected=%d grantOwner=%d grantServer=%d tagsOwner=%d tagsServer=%d effects=%d"),
						bActive, Owner.NewGrant(bActive), Authority.NewGrant(bActive),
						Owner.HoldEffects(bActive), Authority.HoldEffects(bActive), Effects);
					return Finish(TEXT("grant, input tag or active effects did not converge"));
				}
				return Schedule();
			}
			if (Step == EStep::Aim)
			{
				if (Owner.InputTag != (bCanceled ? OriginalInput : TemporaryInput) || !Press(TestPlayer))
					return Finish(TEXT("ability did not activate on its current tag"));
				Step = bCanceled ? EStep::AbilityRepeat : EStep::AbilityHeld;
			}
			else if (bActive)
			{
				if (HoldObservedSince < 0.)
				{
					HoldObservedSince = Now;
					// Lift clear of the floor before measuring rotation about the grab point.
					if (Step == EStep::AbilityHeld)
					{
						auto* Pawn = Local[TestPlayer].Get();
						Pawn->GetController()->SetControlRotation((Rest + FVector(0, 0, 120) - Pawn->GetPawnViewLocation()).Rotation());
					}
				}
				const double Observed = Now - HoldObservedSince;
				if (Step == EStep::AbilityHeld && Observed >= 1.3)
				{
					if (!RotationFrame.IsValid())
					{
						RotationView = Local[TestPlayer]->GetControlRotation().Quaternion();
						if (!SendAlt(true)) return Finish(TEXT("failed to press Alt"));
						RotationFrame = FCoreDelegates::OnEndFrame.AddSP(AsShared(), &FTrial::SampleRotation);
					}
					if (RotationFailure) return Finish(RotationFailure);
					if (Observed >= 4.)
					{
						if (!bAltCleared || InjectedDegrees != 70 || Now - AltReleasedAt < .4)
							return Finish(TEXT("Alt rotation input did not complete"));
						if (CameraDegrees > 1.) return Finish(TEXT("rotation moved the camera"));
						for (double Angle : RotationDegrees)
							if (Angle < 12.) return Finish(TEXT("insufficient held rotation on one or more peers"));
						StopRotationProbe();
					}
				}
				if (Observed < (Step == EStep::AbilityHeld ? 4. : .55) || HoldCost - CostAtStop < 1.f) return Schedule();
				HoldObservedSince = -1.;
				CostAtStop = HoldCost;
				if (Step == EStep::AbilityHeld)
				{
					SustainedSeconds = Observed;
					if (HoldTicks < 35) return Finish(TEXT("periodic mana cost did not persist for four seconds"));
					auto* Cancel = LoadClass<UGameplayEffect>(nullptr, TEXT("/Game/Jelly/Character/Ability/GE_J_CancelTelekinetic.GE_J_CancelTelekinetic_C"));
					if (!Cancel) return Finish(TEXT("missing GE_J_CancelTelekinetic"));
					// Keep the button pressed until the effect alone has ended both sides.
					Authority.ASC->ApplyGameplayEffectToSelf(Cancel->GetDefaultObject<UGameplayEffect>(), 1.f, Authority.ASC->MakeEffectContext());
					Step = EStep::AbilityCanceled;
				}
				else
				{
					Release(TestPlayer);
					Step = EStep::Release;
				}
			}
			else if (Step == EStep::AbilityCanceled)
			{
				if (Age < .5) return Schedule();
				if (HoldCost != CostAtStop) return Finish(TEXT("mana drain continued after server cancellation"));
				Release(TestPlayer);
				if (!SetTrialInput(OriginalInput)) return Finish(TEXT("cannot restore original grant tag"));
				bCanceled = true;
				Step = EStep::Aim;
			}
			else
			{
				// Allow the final input release to reach authority, then check that
				// at least three more periods pass without another debit.
				if (Age < .35) { CostAtStop = HoldCost; return Schedule(); }
				if (HoldCost != CostAtStop) return Finish(TEXT("mana drain continued after input release"));
				if (Age < .8) return Schedule();
				if (!Beam->Destroy()) return Finish(TEXT("idle ability binding teardown failed"));
				Step = EStep::Cleanup;
			}
			Since = Now;
			Schedule();
		}

		void AdvanceWorld(double Now, double Age)
		{
			if (!Fixture.IsValid() || Fixture->GetOwner()) return Finish(TEXT("world pickup lost or ownership changed"));
			if (Age > 10.) return Finish(TEXT("world binding, ability grip or release timed out"));
			if (Step == EStep::Unload)
			{
				if (Age < .25 || !CargoReleased())
				{
					if (Age > 4.) return Finish(TEXT("tipped cart did not restore cargo physics on all peers"));
					return Schedule();
				}
				if (!ProbePush(Cargo.Get()) || !ProbePush(Fixture.Get()))
					return Finish(TEXT("push, standing or subsequent shared grip failed"));
				if (!Beam.IsValid() || Beam->IsActorTickEnabled() || !Beam->Destroy()) return Finish(TEXT("cart teardown failed"));
				Step = EStep::Cleanup;
				Since = Now;
				return Schedule();
			}
			if (bWithCargo && Step != EStep::Cleanup && !HasCargo())
			{
				if (Step == EStep::Aim && Age < 3.) return Schedule();
				if (Cargo.IsValid())
					UE_LOG(LogTemp, Warning, TEXT("JellyTK cart lock local=%s owner=%s"),
						*Fixture->GetActorTransform().InverseTransformPosition(Cargo->GetActorLocation()).ToString(), *GetNameSafe(Cargo->GetOwner()));
				return Finish(TEXT("cart did not retain the loose lock"));
			}
			if (Step == EStep::Cleanup)
			{
				if (Age < .5 || Beam.IsValid() || Copies[0].IsValid() || Copies[1].IsValid()) return Schedule();
				if (!IsValid(Fixture->GetRootComponent())) return Finish(TEXT("binding destroyed its pickup"));
				return Finish(nullptr);
			}
			if (bLostCargo || CargoErrorCm > .5 || CargoErrorDeg > 1.)
				return Finish(TEXT("cargo lost, simulating or moving relative to visible cart"));
			if (Step == EStep::Aim)
			{
				int32 Matches = 0;
				for (TActorIterator<ALomTKJellyPickupBody> It(Server.Get()); It; ++It)
					if (It->IsWorldPickup() && It->GetExternalPickup() == Fixture.Get()) { Beam = *It; ++Matches; }
				if (Matches > 1) return Finish(TEXT("duplicate world binding"));
				if (!Matches || !Beam->IsAvailableForGrip() || Age < 1.) return Schedule();
				if (Beam->IsActorTickEnabled() || Beam->bAlwaysRelevant) return Finish(TEXT("idle binding ticks or is always relevant"));
				Rest = Beam->GetMesh()->Bounds.Origin;
				ServerRest.Capture(*Beam->GetMesh());
			}
			if (!Beam.IsValid() || Beam->GetExternalPickup() != Fixture.Get()) return Finish(TEXT("world body disappeared"));
			const bool bFlight = ThrowInput != EThrowInput::None && Step == EStep::Vote;
			if (bFlight)
			{
				if (bRightDown) return AdvanceCharge(Now, Age);
				if (Beam->GetThrowCount() > 1) return Finish(TEXT("duplicate throw impulse"));
				if (ThrowInput == EThrowInput::Cancel)
				{
					if (Beam->GetThrowCount() || Beam->GetPendingThrowCount() || !CostMatches())
						return Finish(TEXT("canceled charge produced a throw or mana cost"));
				}
				else if (Age > 3. && !Beam->GetThrowCount()) return Finish(TEXT("no server impulse from throw input"));
				Travel[0] = FMath::Max(Travel[0], FVector::DotProduct(Beam->GetMesh()->Bounds.Origin - Launch[0], Forward));
			}
			// Keep Fire down for the real mouse test. The throw itself must end the hold.
			const bool bEnded = bFlight || Step == EStep::AbilityCanceled;
			const int32 Expected = bEnded ? 0 : int32(bHeld[0]) + int32(bHeld[1]);
			const bool bSoloLift = bCart && ServerRest.SoloLift();
			const double MinDrag = ServerRest.CartHeld.MassKg >= 900.f ? 3. : 15.;
			bool bReady = Beam->GetGripCount() == Expected && Beam->GetLastForceCount() == Expected;
			if (bCart && !CartSyncStopped(*Fixture.Get(), Step == EStep::Aim)) return Finish(TEXT("server cart Smooth Sync not suppressed"));
			if (bCart && (Beam->GetPendingThrowCount() || Beam->GetThrowCount())) return Finish(TEXT("solo cart throw or vote accepted"));
			if (Step != EStep::Aim || bCart) bReady &= ServerRest.Matches(*Beam.Get(), Expected, bCart);
			if (Step == EStep::Solo)
			{
				const FVector Delta = Beam->GetMesh()->Bounds.Origin - Rest;
				SoloHeight = Delta.Z;
				if (!bSoloLift && SoloHeight > 15.) return Finish(TEXT("one player lifted the heavy cart"));
				DragCm = FVector::DotProduct(Delta, DragDirection);
				if (Age >= 9.5 && (bSoloLift ? SoloHeight < 30. : DragCm < MinDrag))
					return Finish(bSoloLift ? TEXT("no solo lift of light cart") : TEXT("no solo drag of heavy cart"));
			}
			if (bCart && Age >= 9.5)
				UE_LOG(LogTemp, Warning, TEXT("JellyTK cart stage=%d expected=%d grips=%d forces=%d mass=%.1f drag=%.1f lift=%.1f height=%.1f"),
					int32(Step), Expected, Beam->GetGripCount(), Beam->GetLastForceCount(), Beam->GetMesh()->GetMass(),
					DragCm, Peak, Beam->GetMesh()->Bounds.Origin.Z - Rest.Z);
			if (Age >= 9.5 && !bReady)
				return Finish(TEXT("server grip count, force, physics or replication rate did not converge"));
			for (int32 I = 0; I < 2; ++I)
			{
				APawn* Pawn = Local[I].Get();
				auto* Input = Pawn->FindComponentByClass<ULomJellyTKPilot>();
				if (!Input || !Input->UsesWorldTargets() || !Input->OwnsGrant(OwnerGrants[I].Handle))
				{
					if (Age >= 9.5) return Finish(TEXT("lost owner pilot or ability handle"));
					return Schedule();
				}
				const auto* ServerPawn = ServerGrants[I].ASC.IsValid() ? Cast<APawn>(ServerGrants[I].ASC->GetAvatarActor()) : nullptr;
				if (!IsValid(ServerPawn)) return Finish(TEXT("lost server pawn"));
				if (bCart && Step == EStep::Aim)
				{
					AimCart(Pawn, CartTarget(*Fixture.Get(), Age));
				}
				else if (bCart && Step == EStep::Solo && I == 0)
				{
					// Give loose cargo a gradual start. A heavy cart must stay grounded
					// even when the requested drag has a large upward component.
					const FVector Offset = bSoloLift ? FVector(0, 0, 65. * FMath::Min(Age / .6, 1.))
						: DragDirection * 60. + FVector(0, 0, 100);
					AimCart(Pawn, CartAnchor[0] + Offset, Input);
				}
				else if (bCart && Step == EStep::Lift)
				{
					// The second grip attached at the new height. Move both anchors
					// by the same additional distance when the cart was already aloft.
					const FVector Offset = bSoloLift ? FVector(0, 0, (I == 0 ? 65. : 0.) + 45. * FMath::Min(Age / .5, 1.))
						: (I == 0 ? DragDirection * 60. : FVector::ZeroVector) + FVector(0, 0, 150);
					AimCart(Pawn, CartAnchor[I] + Offset, Input);
				}
				else if (Step == EStep::Aim || Step == EStep::Lift)
				{
					const FVector Goal = Step == EStep::Aim ? Rest : Rest + FVector(0, 0, 160);
					Pawn->GetController()->SetControlRotation((Goal - Pawn->GetPawnViewLocation()).Rotation());
				}
				if (Step == EStep::Aim)
				{
					FHitResult Hit;
					auto* Copy = Input->TraceBody(Hit);
					if (!Copy || !Copy->IsWorldPickup() || !Copy->IsAvailableForGrip()
						|| Copy->GetMesh()->GetStaticMesh() != Beam->GetMesh()->GetStaticMesh()
						|| FVector::Dist(Copy->GetMesh()->Bounds.Origin, Rest) > 30.) return Schedule();
					Copies[I] = Copy;
					if (bCart) LocalRest[I] = ServerRest;
					LocalRest[I].Capture(*Copy->GetMesh());
					if (bCart)
					{
						const auto* Cart = Copy->GetExternalPickup();
						if (!IsValid(Cart) || Cart->GetClass() != Fixture->GetClass() || Hit.GetComponent() != Copy->GetMesh())
							return Schedule();
						if (Cart->GetOwner() || !CartSyncStopped(*Cart, true)) return Finish(TEXT("unexpected client cart owner or Smooth Sync"));
						bReady &= LocalRest[I].Matches(*Copy, 0, true);
						CartAnchor[I] = Hit.ImpactPoint;
					}
					bReady &= FVector::DotProduct(ServerPawn->GetControlRotation().Vector(),
						Pawn->GetControlRotation().Vector()) > 0.995;
				}
				else
				{
					auto* Copy = Copies[I].Get();
					if (!Copy || !IsValid(Copy->GetMesh()) || !IsValid(Copy->GetExternalPickup()) || Copy->GetExternalPickup()->GetOwner())
						return Finish(TEXT("client binding or pickup owner changed"));
					if ((Step == EStep::DropOne || Step == EStep::Repeat)
						&& (!Copy->GetGripCount() || !LocalRest[I].Matches(*Copy, Copy->GetGripCount())))
						return Finish(TEXT("lost pickup support while first player still holding"));
					if (bCart && !CartSyncStopped(*Copy->GetExternalPickup())) return Finish(TEXT("client cart Smooth Sync resumed"));
					const bool bHolding = !bEnded && bHeld[I];
					bReady &= LocalRest[I].Matches(*Copy, Expected, bCart) && Input->IsGripConfirmed() == bHolding
						&& Input->GetLocalBody() == (bHolding ? Copy : nullptr) && Input->IsPilotAbilityActive() == bHolding;
					if (bFlight)
					{
						Travel[I + 1] = FMath::Max(Travel[I + 1], FVector::DotProduct(Copy->GetMesh()->Bounds.Origin - Launch[I + 1], Forward));
						bReady &= OwnerGrants[I].Clean() && ServerGrants[I].Clean()
							&& OwnerGrants[I].ThrowIdle() && ServerGrants[I].ThrowIdle() && !Copy->GetPendingThrowCount();
					}
					if (!bReady && Age >= 9.5)
					{
						UE_LOG(LogTemp, Warning, TEXT("JellyTK state player=%d expected=%d holding=%d profile=%d count=%d tick=%d visual=%d visible=%d gravity=%d pawn=%d confirmed=%d local=%s active=%d clean=%d/%d throwIdle=%d/%d votes=%d"),
							I, Expected, bHolding, LocalRest[I].Matches(*Copy, Expected, bCart), Copy->GetGripCount(),
							Copy->IsActorTickEnabled(), Copy->IsShowingVisualMesh(), Copy->GetMesh()->IsVisible(),
							Copy->GetMesh()->IsGravityEnabled(), int32(Copy->GetMesh()->GetCollisionResponseToChannel(ECC_Pawn)),
							Input->IsGripConfirmed(), *GetNameSafe(Input->GetLocalBody()), Input->IsPilotAbilityActive(),
							OwnerGrants[I].Clean(), ServerGrants[I].Clean(), OwnerGrants[I].ThrowIdle(), ServerGrants[I].ThrowIdle(),
							Copy->GetPendingThrowCount());
						return Finish(TEXT("local grip, ability or item state did not converge"));
					}
					if (Step == EStep::Solo && I == 1)
					{
						// The cart has moved since the first grip. Reacquire its current
						// replica and wait for the second player's view on the server.
						AimCart(Pawn, CartTarget(*Copy->GetExternalPickup(), Age));
						FHitResult Hit;
						bReady &= Input->TraceBody(Hit) == Copy && Hit.GetComponent() == Copy->GetMesh()
							&& FVector::DotProduct(ServerPawn->GetControlRotation().Vector(), Pawn->GetControlRotation().Vector()) > .995;
						CartAnchor[1] = Hit.ImpactPoint;
					}
					if (Step == EStep::DropOne && I == 1)
					{
						// The first player keeps the original lifted target. Re-aim the
						// second player's camera, including its offset from the pawn's eyes.
						const FVector Center = Copy->GetMesh()->Bounds.Origin;
						auto* Controller = CastChecked<APlayerController>(Pawn->GetController());
						FVector Camera;
						FRotator View;
						Controller->GetPlayerViewPoint(Camera, View);
						const FRotator Correction = ((Center - Camera).Rotation() - View).GetNormalized();
						const FRotator Focus = Controller->GetControlRotation() + Correction;
						Controller->SetControlRotation(FRotator(Focus.Pitch, Focus.Yaw, 0.).GetNormalized());
						FHitResult Hit;
						const bool bOnTarget = Input->TraceBody(Hit) == Copy;
						const bool bAligned = FVector::DotProduct(ServerPawn->GetControlRotation().Vector(),
							Pawn->GetControlRotation().Vector()) > .995;
						const bool bClean = OwnerGrants[I].Clean() && ServerGrants[I].Clean();
						if (Age >= 9.5 && !bOnTarget)
						{
							UE_LOG(LogTemp, Warning, TEXT("TK11 repeat camera=%s view=%s center=%s first=%s"),
								*Camera.ToString(), *View.ToString(), *Center.ToString(), *GetNameSafe(Hit.GetActor()));
							return Finish(TEXT("second player cannot see held mesh"));
						}
						if (Age >= 9.5 && !bAligned) return Finish(TEXT("second player's aim never reached the server"));
						if (Age >= 9.5 && !bClean) return Finish(TEXT("second player's ability did not return to idle"));
						bReady &= Age >= .6 && bOnTarget && bAligned && bClean;
					}
				}
			}
			if (!bReady) return Schedule();
			if (bReload && Step == EStep::Aim && !CheckReload())
			{
				if (Fixture.IsValid()) Schedule();
				return;
			}
			if (bWithCargo && Step == EStep::Aim && !BindCargoCopies()) return Schedule();
			if (bAbilityTrial) return AdvanceAbility(Now, Age);
			if (ThrowInput != EThrowInput::None && Step == EStep::Aim)
			{
				if (!OwnerGrants[TestPlayer].ThrowIdle() || !ServerGrants[TestPlayer].ThrowIdle())
					return Finish(TEXT("missing or busy Jelly throw grant"));
				if (!Press(TestPlayer)) return Finish(TEXT("solo throw grip rejected"));
				Step = EStep::Lift;
			}
			else if (ThrowInput != EThrowInput::None && Step == EStep::Lift)
			{
				Peak = Beam->GetMesh()->Bounds.Origin.Z - Rest.Z;
				if (Age < 1.2 || Peak < 35. || Beam->GetMesh()->GetPhysicsLinearVelocity().Size() > 80.) return Schedule();
				if (!BeginCharge()) return Finish(TEXT("throw input unavailable"));
				Step = EStep::Vote;
			}
			else if (bFlight)
			{
				const bool bCancel = ThrowInput == EThrowInput::Cancel;
				if (Age < 1. || Beam->GetThrowCount() != (bCancel ? 0 : 1) || Beam->GetPendingThrowCount()) return Schedule();
				if (!CostMatches()) return Finish(TEXT("charged throw mana cost mismatch"));
				const double Minimum = ThrowInput == EThrowInput::Quick ? 4. : 25.;
				if (!bCancel && (Travel[0] < Minimum || Travel[1] < Minimum * .5 || Travel[2] < Minimum * .5))
				{
					if (Age >= 4.) return Finish(TEXT("insufficient forward throw travel"));
					return Schedule();
				}
				Release(TestPlayer);
				Step = EStep::Release;
			}
			else if (Step == EStep::Aim)
			{
				if (!Press(0) || (!bCart && !Press(1))) return Finish(TEXT("world GMD input rejected or routed to legacy"));
				if (bCart)
					DragDirection = FVector::CrossProduct(FVector::UpVector, (Rest - Local[0]->GetPawnViewLocation()).GetSafeNormal2D());
				Step = bCart ? EStep::Solo : EStep::Pair;
			}
			else if (Step == EStep::Solo)
			{
				if (Age < 1. || (bSoloLift ? SoloHeight < 30. : DragCm < MinDrag)) return Schedule();
				if (ThrowSentAt < 0.)
				{
					// A world cart must reject a lone throw through the regular RMB grant.
					TestPlayer = 0;
					if (!RightMouse(true)) return Finish(TEXT("missing cart RMB input"));
					ThrowSentAt = Now;
					return Schedule();
				}
				if (bRightDown && Now - ThrowSentAt >= .18 && !RightMouse(false)) return Finish(TEXT("missing cart RMB release"));
				if (Now - ThrowSentAt < .6 || !OwnerGrants[0].ThrowIdle() || !ServerGrants[0].ThrowIdle()) return Schedule();
				UE_LOG(LogTemp, Display, TEXT("JellyTK cart solo tkKg=%.2f serverKg=%.2f copyKg=%.2f/%.2f drag=%.1f height=%.1f"),
					ServerRest.CartHeld.MassKg, Beam->GetMesh()->GetMass(), Copies[0]->GetMesh()->GetMass(),
					Copies[1]->GetMesh()->GetMass(), DragCm, SoloHeight);
				if (!Press(1)) return Finish(TEXT("second cart grip rejected or routed to legacy"));
				Step = EStep::Pair;
			}
			else if (Step == EStep::Pair) Step = EStep::Lift;
			else if (Step == EStep::Lift)
			{
				Peak = FMath::Max(Peak, Beam->GetMesh()->Bounds.Origin.Z - Rest.Z);
				if (Peak < (bSoloLift ? SoloHeight + 15. : 30.)) return Schedule();
				Release(1);
				Step = bCart ? EStep::Interrupted : EStep::DropOne;
			}
			else if (bCart && Step == EStep::Interrupted)
			{
				RemainingHeight = Beam->GetMesh()->Bounds.Origin.Z - Rest.Z;
				if (Age < .8) return Schedule();
				if (bSoloLift && RemainingHeight < 20.) return Finish(TEXT("light cart fell after losing second grip"));
				if (!bSoloLift && RemainingHeight > 10.) return Schedule();
				Release(0);
				Step = EStep::Release;
			}
			else if (Step == EStep::DropOne)
			{
				if (Beam->GetMesh()->Bounds.Origin.Z < Rest.Z + 20.) return Finish(TEXT("single grip failed to sustain lift"));
				if (!Press(1)) return Finish(TEXT("world re-grab rejected or routed to legacy"));
				Step = EStep::Repeat;
			}
			else if (Step == EStep::Repeat)
			{
				if (Age < .25) return Schedule();
				Release(0);
				Release(1);
				Step = EStep::Release;
			}
			else
			{
				if (Age < .35) return Schedule();
				if (bCart && Beam->GetMesh()->Bounds.Origin.Z > Rest.Z + 10.) return Schedule();
				for (int32 I = 0; I < 2; ++I)
					if (!OwnerGrants[I].Clean() || !ServerGrants[I].Clean()) return Schedule();
				if (bWithCargo)
				{
					if (CargoSamples < 10) return Finish(TEXT("too few carried cargo samples"));
					// Only move the spawned test cart. Its normal update must unload the item.
					Step = EStep::Unload;
					const FQuat Inverted = Fixture->GetActorQuat() * FQuat(FVector::ForwardVector, UE_DOUBLE_PI);
					Fixture->SetActorLocationAndRotation(Fixture->GetActorLocation() + FVector(0., 0., 120.), Inverted,
						false, nullptr, ETeleportType::TeleportPhysics);
					Since = Now;
					return Schedule();
				}
				if (Beam->IsActorTickEnabled() || !Beam->Destroy()) return Finish(TEXT("idle world binding teardown failed"));
				Step = EStep::Cleanup;
			}
			Since = Now;
			Schedule();
		}

		void Advance()
		{
			UWorld* World = Server.Get();
			if (!Manual::IsLobby(World) || World->bIsTearingDown) return;
			const double Now = World->GetTimeSeconds();
			const double Age = Now - Since;
			const auto Next = [this, Now](EStep Value) { Step = Value; Since = Now; };
			APawn* Players[] = {Local[0].Get(), Local[1].Get()};
			for (APawn* Pawn : Players)
			{
				if (!IsValid(Pawn) || !Pawn->IsLocallyControlled() || !Pawn->GetController() || !Manual::IsLobby(Pawn->GetWorld()))
					return Finish(TEXT("lost local pawn"));
			}
			if (Mode != ELomItemTelekinesisMode::SharedPhysics) return AdvanceItemMode(Now, Age);
			for (int32 I = 0; I < 2; ++I)
			{
				if (OwnerGrants[I].LegacyActive() || ServerGrants[I].LegacyActive())
					return Finish(TEXT("legacy GA_J_Telekinetic active during pilot"));
			}
			if (bWorldTrial) return AdvanceWorld(Now, Age);
			if (Step == EStep::Cleanup)
			{
				for (int32 I = 0; I < 2; ++I)
				{
					if (!OwnerGrants[I].Clean() || !ServerGrants[I].Clean())
					{
						if (Age > 5.) return Finish(TEXT("pilot still present or original GMD grant missing, duplicated or active"));
						return Schedule();
					}
				}
				return Finish(nullptr);
			}
			ALomTelekinesisBody* Body = Beam.Get();
			if (!Body || Manual::Session.Beam != Beam) return Finish(TEXT("session changed"));
			const int32 Count = Body->GetGripCount();
			if (Age > 7.)
			{
				UE_LOG(LogTemp, Warning, TEXT("JellyTK server grips=%d forces=%d pos=%s"),
					Count, Body->GetLastForceCount(), *Body->GetActorLocation().ToString());
				return Finish(TEXT("timeout waiting for replication or input"));
			}
			bool bSynced = true;
			bool bOnTarget = true;
			const bool bLift = Step == EStep::Lift;
			double Rise = Body->GetActorLocation().Z - Rest.Z;
			for (int32 I = 0; I < 2; ++I)
			{
				APawn* Pawn = Players[I];
				auto* Pilot = Pawn->FindComponentByClass<ULomJellyTKPilot>();
				auto* Remote = Manual::Session.Pilots[I].Get();
				if (!Remote) return Finish(TEXT("server component removed"));
				auto* Copy = Pilot ? Pilot->GetPilotBody() : nullptr;
				if (!Copy || !Pilot->HasPilotAbility())
				{
					if (Step != EStep::Aim) return Finish(TEXT("lost grant or beam"));
					return Schedule();
				}
				const FVector Eye = Pawn->GetPawnViewLocation();
				const FVector Center = bLift ? Rest + FVector(0, 0, 130) : Copy->GetActorLocation();
				const FVector Axis = Copy->GetActorRightVector();
				const double Offset = FMath::Clamp(FVector::DotProduct(Eye - Center, Axis), -64., 64.);
				const FRotator Aim = (Center + Axis * Offset - Eye).Rotation();
				Pawn->GetController()->SetControlRotation(Aim);
				FHitResult Hit;
				auto* Authority = Cast<APawn>(Remote->GetOwner());
				bOnTarget &= Pilot->TraceBody(Hit) == Copy && Authority
					&& FVector::DotProduct(Authority->GetControlRotation().Vector(), Aim.Vector()) > 0.995;
				const bool bExpected = Step != EStep::Aim && Step != EStep::Release
					&& (I == 0 || (Step != EStep::Solo && Step != EStep::DropOne && Step != EStep::Interrupted));
				bSynced &= Copy->GetGripCount() == Count && Pilot->IsGripConfirmed() == bExpected
					&& (Pilot->GetLocalBody() == Copy) == bExpected && Remote->HasServerGrip() == bExpected
					&& Pilot->IsPilotAbilityActive() == bExpected && Remote->IsPilotAbilityActive() == bExpected;
				Rise = FMath::Min(Rise, Copy->GetActorLocation().Z - Rest.Z);
			}
			switch (Step)
			{
			case EStep::Aim:
				if (Age < 1. || !bSynced || !bOnTarget) break;
				Rest = Body->GetActorLocation();
				if (!Press(0)) return Finish(TEXT("first tagged GAS activation rejected or legacy active"));
				Next(EStep::Solo);
				break;
			case EStep::Solo:
				if (Count > 1 || Body->GetLastForceCount() || Rise > 8.) return Finish(TEXT("one player lifted beam"));
				if (Count != 1 || !bSynced || !bOnTarget || Age < .5) break;
				if (!Press(1)) return Finish(TEXT("second tagged GAS activation rejected or legacy active"));
				Next(EStep::Pair);
				break;
			case EStep::Pair:
				if (Count == 2 && bSynced && Body->GetLastForceCount() == 2) Next(EStep::Lift);
				break;
			case EStep::Lift:
				Peak = FMath::Max(Peak, Rise);
				if (Rise < 35. || !bSynced || Count != 2) break;
				Release(1);
				Next(EStep::DropOne);
				break;
			case EStep::DropOne:
				if (Age < 1.2 || !bSynced || Count != 1 || Body->GetLastForceCount() || !bOnTarget) break;
				if (!Press(1)) return Finish(TEXT("repeat tagged GAS activation rejected or legacy active"));
				Next(EStep::Repeat);
				break;
			case EStep::Repeat:
				if (Count != 2 || !bSynced || Body->GetLastForceCount() != 2) break;
				if (auto* Voter = Players[0]->FindComponentByClass<ULomJellyTKPilot>()) Voter->RequestThrow();
				else return Finish(TEXT("first pilot missing before throw vote"));
				Next(EStep::Vote);
				break;
			case EStep::Vote:
				if (Body->GetPendingThrowCount() != 1) break;
				if (!ServerGrants[1].ASC.IsValid()) return Finish(TEXT("lost ASC before cancel"));
				// The second player is still holding the key when authority interrupts the ability.
				ServerGrants[1].ASC->CancelAbilityHandle(ServerGrants[1].Handle);
				if (Body->GetPendingThrowCount() || Body->GetThrowCount()) return Finish(TEXT("vote survived cancellation"));
				Next(EStep::Interrupted);
				break;
			case EStep::Interrupted:
			{
				if (!bSynced || Count != 1 || Body->GetLastForceCount() || !bOnTarget) break;
				const auto* OwnerSpec = OwnerGrants[1].FindUnique();
				const auto* ServerSpec = ServerGrants[1].FindUnique();
				if (!OwnerSpec || !ServerSpec || OwnerSpec->InputPressed || ServerSpec->InputPressed)
					return Finish(TEXT("held input survived cancellation"));
				Release(1);
				if (!Press(1)) return Finish(TEXT("re-grab after cancellation rejected"));
				Next(EStep::Resume);
				break;
			}
			case EStep::Resume:
				if (Count != 2 || !bSynced || Body->GetLastForceCount() != 2) break;
				if (Body->GetPendingThrowCount() || Body->GetThrowCount()) return Finish(TEXT("vote carried into re-grab"));
				for (int32 I = 0; I < 2; ++I) Release(I);
				Next(EStep::Release);
				break;
			case EStep::Release:
				if (!bSynced || Count || Body->GetLastForceCount()) break;
				for (int32 I = 0; I < 2; ++I)
				{
					const auto* OwnerSpec = OwnerGrants[I].FindUnique();
					const auto* ServerSpec = ServerGrants[I].FindUnique();
					if (!OwnerSpec || !ServerSpec || OwnerSpec->Handle != OwnerGrants[I].Handle
						|| ServerSpec->Handle != ServerGrants[I].Handle || OwnerSpec->InputPressed || ServerSpec->InputPressed)
						return Finish(TEXT("pilot release left stale input or changed the original grant"));
				}
				StopPilot(World);
				Next(EStep::Cleanup);
				break;
			default: return Finish(TEXT("invalid stage"));
			}
			Schedule();
		}
	};

	enum class EFixture { Pilot, Box, Cart, LoadedCart, ReloadCart, Ability, AbilityHost, LegacyRotation };

	static void StartTrial(EFixture Fixture, ELomItemTelekinesisMode Mode, float TrialKg,
		FTrial::EThrowInput ThrowInput = FTrial::EThrowInput::None)
	{
		static TWeakPtr<FTrial> Active;
		TArray<APawn*> Pawns;
		UWorld* Server = Manual::ReadyServer(Pawns);
		if (!Server || Server->WorldType != EWorldType::PIE || Active.IsValid() || Manual::Session.Server.IsValid())
		{
			UE_LOG(LogTemp, Warning, TEXT("JellyTK trial needs two ready players in ExampleSceneUFO and no active pilot"));
			return;
		}
		auto Run = MakeShared<FTrial>();
		Run->bWorldTrial = Fixture != EFixture::Pilot;
		Run->bHostTrial = Fixture == EFixture::AbilityHost;
		Run->bAbilityTrial = Fixture == EFixture::Ability || Run->bHostTrial;
		Run->Mode = Mode;
		Run->bLegacyRotation = Fixture == EFixture::LegacyRotation;
		Run->bReload = Fixture == EFixture::ReloadCart;
		Run->bWithCargo = Fixture == EFixture::LoadedCart || Run->bReload;
		Run->bCart = Fixture == EFixture::Cart || Run->bWithCargo;
		Run->TrialKg = TrialKg;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!Manual::IsLobby(World)) continue;
			for (auto It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				if (!PC || !PC->IsLocalController()) continue;
				for (int32 I = 0; I < 2; ++I)
				{
					if (Pawns[I]->GetPlayerState()->GetPlayerId() != PC->GetPlayerState<APlayerState>()->GetPlayerId()) continue;
					Run->Local[I] = PC->GetPawn();
					Run->InitialView[I] = PC->GetControlRotation();
				}
			}
		}
		if (!Run->Local[0].IsValid() || !Run->Local[1].IsValid()) return Run->Finish(TEXT("missing local player"));
		if (ThrowInput != FTrial::EThrowInput::None || Run->bAbilityTrial)
		{
			Run->ThrowInput = ThrowInput;
			// On a dedicated server run both client slots. Listen PIE may assign the host either slot.
			const int32 Host = Run->Local[1]->HasAuthority() ? 1 : 0;
			Run->TestPlayer = ThrowInput == FTrial::EThrowInput::Host || Run->bHostTrial ? Host : 1 - Host;
		}
		for (int32 I = 0; I < 2; ++I)
		{
			auto& Owner = Run->OwnerGrants[I];
			auto& Authority = Run->ServerGrants[I];
			if (!Owner.Capture(Run->Local[I].Get()) || !Authority.Capture(Pawns[I])
				|| Owner.Handle != Authority.Handle || Owner.InputTag != Authority.InputTag
				|| Owner.LegacyActive() || Authority.LegacyActive())
				return Run->Finish(TEXT("expected one matching inactive GMD grant per player before pilot start"));
		}
		Run->Server = Server;
		if (Run->bAbilityTrial && !Run->PrepareAbility())
			return Run->Finish(TEXT("need -unattended -JellyTKItemModeTrial, GA_J_Telekinetic_New and a free input tag"));
		if (Run->bWorldTrial)
		{
			if (!ULomJellyTKPilot::IsWorldEnabled(Server) || !Run->SpawnFixture(Pawns[0], Pawns[1]))
				return Run->Finish(TEXT("world mode disabled or no clear fixture placement"));
			if (Run->bWithCargo && !Run->SpawnCargo()) return Run->Finish(TEXT("cargo spawn failed"));
		}
		else
		{
			Run->Beam = StartPilot(Server, Pawns[0], Pawns[1]);
			if (!Run->Beam.IsValid()) return Run->Finish(TEXT("installation failed"));
		}
		Run->Since = Server->GetTimeSeconds();
		Active = Run;
		Run->Schedule();
	}

	static void RunTrial(EFixture Fixture, ELomItemTelekinesisMode Mode)
	{
		StartTrial(Fixture, Mode, 0.f);
	}

	static void RunThrowTrial(FTrial::EThrowInput Input)
	{
		const auto Mode = Input == FTrial::EThrowInput::Legacy ? ELomItemTelekinesisMode::Legacy : ELomItemTelekinesisMode::SharedPhysics;
		StartTrial(EFixture::Box, Mode, 0.f, Input);
	}

	static void RunCartMassTrial(const TArray<FString>& Args)
	{
		const float Kg = Args.Num() == 1 && Args[0].IsNumeric() ? FCString::Atof(*Args[0]) : 0.f;
		if (!FMath::IsFinite(Kg) || Kg <= 0.f || !FApp::IsUnattended()
			|| !FParse::Param(FCommandLine::Get(), TEXT("JellyTKItemModeTrial")))
		{
			UE_LOG(LogTemp, Warning, TEXT("Lom.JellyTK.CartMassTrial <positive kg> requires -unattended -JellyTKItemModeTrial"));
			return;
		}
		StartTrial(EFixture::Cart, ELomItemTelekinesisMode::SharedPhysics, Kg);
	}

	static FAutoConsoleCommand TrialCommand(TEXT("Lom.JellyTK.Trial"),
		TEXT("Check GMD grants, input tags, shared lift, release, re-grab and cleanup in the Jelly lobby."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::Pilot, ELomItemTelekinesisMode::SharedPhysics));
	static FAutoConsoleCommand WorldTrialCommand(TEXT("Lom.JellyTK.WorldTrial"),
		TEXT("Verify automatic binding of a real pickup via GMD input on two Jelly players in lobby PIE."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::Box, ELomItemTelekinesisMode::SharedPhysics));
	static FAutoConsoleCommand AbilityTrialCommand(TEXT("Lom.JellyTK.AbilityTrial"),
		TEXT("Check a client remap, periodic mana, cancellation and re-grab in isolated unattended PIE with -JellyTKItemModeTrial."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::Ability, ELomItemTelekinesisMode::SharedPhysics));
	static FAutoConsoleCommand AbilityHostTrialCommand(TEXT("Lom.JellyTK.AbilityHostTrial"),
		TEXT("Run the ability test on the listen host or first dedicated client."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::AbilityHost, ELomItemTelekinesisMode::SharedPhysics));
	static FAutoConsoleCommand ThrowTrialCommand(TEXT("Lom.JellyTK.ThrowTrial"),
		TEXT("Throw a real metal box with RMB as a remote client in two-player lobby PIE."),
		FConsoleCommandDelegate::CreateStatic(&RunThrowTrial, FTrial::EThrowInput::Client));
	static FAutoConsoleCommand ThrowHostTrialCommand(TEXT("Lom.JellyTK.ThrowHostTrial"),
		TEXT("Throw a real metal box with RMB as the listen host or first dedicated client."),
		FConsoleCommandDelegate::CreateStatic(&RunThrowTrial, FTrial::EThrowInput::Host));
	static FAutoConsoleCommand ThrowQuickTrialCommand(TEXT("Lom.JellyTK.ThrowQuickTrial"),
		TEXT("Tap RMB for a short charged throw while holding Fire on a remote client."),
		FConsoleCommandDelegate::CreateStatic(&RunThrowTrial, FTrial::EThrowInput::Quick));
	static FAutoConsoleCommand ThrowCancelTrialCommand(TEXT("Lom.JellyTK.ThrowCancelTrial"),
		TEXT("Release Fire during a throw charge and verify no throw or mana cost."),
		FConsoleCommandDelegate::CreateStatic(&RunThrowTrial, FTrial::EThrowInput::Cancel));
	static FAutoConsoleCommand ThrowLegacyTrialCommand(TEXT("Lom.JellyTK.ThrowLegacyTrial"),
		TEXT("Verify the original Smooth Sync throw in isolated PIE with -unattended -JellyTKItemModeTrial."),
		FConsoleCommandDelegate::CreateStatic(&RunThrowTrial, FTrial::EThrowInput::Legacy));
	static FAutoConsoleCommand LegacyTrialCommand(TEXT("Lom.JellyTK.LegacyTrial"),
		TEXT("Verify legacy grab and Smooth Sync in isolated unattended PIE with -JellyTKItemModeTrial."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::Box, ELomItemTelekinesisMode::Legacy));
	static FAutoConsoleCommand LegacyRotationTrialCommand(TEXT("Lom.JellyTK.LegacyRotationTrial"),
		TEXT("Verify remote legacy rotation on the server and client in isolated PIE with -unattended -JellyTKItemModeTrial."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::LegacyRotation, ELomItemTelekinesisMode::Legacy));
	static FAutoConsoleCommand DisabledTrialCommand(TEXT("Lom.JellyTK.DisabledTrial"),
		TEXT("Verify blocked grab in isolated unattended PIE with -JellyTKItemModeTrial."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::Box, ELomItemTelekinesisMode::Disabled));
	static FAutoConsoleCommand CartWorldTrialCommand(TEXT("Lom.JellyTK.CartWorldTrial"),
		TEXT("Verify mass-dependent solo lift or drag, shared lift and restored physics on ID_A_Cart."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::Cart, ELomItemTelekinesisMode::SharedPhysics));
	static FAutoConsoleCommand CartMassTrialCommand(TEXT("Lom.JellyTK.CartMassTrial"),
		TEXT("Test ID_A_Cart at a temporary TKMass in kg. Requires -unattended -JellyTKItemModeTrial in lobby PIE."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunCartMassTrial));
	static FAutoConsoleCommand CartCargoTrialCommand(TEXT("Lom.JellyTK.CartCargoTrial"),
		TEXT("Measure lock stability on all peers, tip the cart and probe remote push ownership in lobby PIE."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::LoadedCart, ELomItemTelekinesisMode::SharedPhysics));
	static FAutoConsoleCommand CartReloadTrialCommand(TEXT("Lom.JellyTK.CartReloadTrial"),
		TEXT("Re-grip a seated lock and carry a second 25 kg pickup in lobby PIE."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::ReloadCart, ELomItemTelekinesisMode::SharedPhysics));
	static FAutoConsoleCommand CartLegacyTrialCommand(TEXT("Lom.JellyTK.CartLegacyTrial"),
		TEXT("Verify legacy cart grab and Smooth Sync in isolated unattended PIE with -JellyTKItemModeTrial."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::Cart, ELomItemTelekinesisMode::Legacy));
	static FAutoConsoleCommand CartDisabledTrialCommand(TEXT("Lom.JellyTK.CartDisabledTrial"),
		TEXT("Verify blocked cart grab in isolated unattended PIE with -JellyTKItemModeTrial."),
		FConsoleCommandDelegate::CreateStatic(&RunTrial, EFixture::Cart, ELomItemTelekinesisMode::Disabled));
}

#endif
