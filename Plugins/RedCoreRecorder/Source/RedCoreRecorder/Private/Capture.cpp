#include "Recorder.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemInterface.h"
#include "AttributeSet.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameplayEffect.h"
#include "HAL/PlatformMemory.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"
#include "UnrealClient.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "AIController.h"
#include "BrainComponent.h"
#include "Blueprint/UserWidget.h"
#include "Navigation/PathFollowingComponent.h"

namespace RedCore
{
static UAbilitySystemComponent* SourceOf(AActor* Actor)
{
    if (!Actor) return nullptr;
    if (const auto* Interface = Cast<IAbilitySystemInterface>(Actor))
        if (UAbilitySystemComponent* C = Interface->GetAbilitySystemComponent()) return C;
    return Actor->FindComponentByClass<UAbilitySystemComponent>();
}

static bool Vital(const FGameplayAttribute& A)
{
    const FName Key(*A.GetName());
    return Key == TEXT("Health") || Key == TEXT("HealthMax") || Key == TEXT("Mana") || Key == TEXT("ManaMax");
}

void FSubject::Unbind()
{
    if (UAbilitySystemComponent* C = ASC.Get())
    {
        C->AbilityActivatedCallbacks.RemoveAll(this);
        C->OnAbilityEnded.RemoveAll(this);
        C->AbilityFailedCallbacks.RemoveAll(this);
        C->OnGameplayEffectAppliedDelegateToSelf.RemoveAll(this);
        C->OnAnyGameplayEffectRemovedDelegate().RemoveAll(this);
        C->RegisterGenericGameplayTagEvent().RemoveAll(this);
        TArray<FGameplayAttribute> Attr;
        C->GetAllAttributes(Attr);
        for (const FGameplayAttribute& A : Attr)
            if (Vital(A)) C->GetGameplayAttributeValueChangeDelegate(A).RemoveAll(this);
    }
    for (const auto& Item : Attempts)
        Session->Record(TEXT("ability"), Item.Name, TEXT("source_detached"), this, false, Item.Seq);
    Attempts.Reset(); ASC.Reset(); SampledVitals = false;
}

void FSubject::Bind(UAbilitySystemComponent* C)
{
    if (!C || !Session->Opt->Abilities) return;
    ASC = C;
    C->AbilityActivatedCallbacks.AddSP(AsShared(), &FSubject::Activated);
    C->OnAbilityEnded.AddSP(AsShared(), &FSubject::Ended);
    C->AbilityFailedCallbacks.AddSP(AsShared(), &FSubject::Failed);
    C->OnGameplayEffectAppliedDelegateToSelf.AddSP(AsShared(), &FSubject::Effect);
    C->OnAnyGameplayEffectRemovedDelegate().AddSP(AsShared(), &FSubject::Removed);
    C->RegisterGenericGameplayTagEvent().AddSP(AsShared(), &FSubject::Tag);
    TArray<FGameplayAttribute> Attr;
    C->GetAllAttributes(Attr);
    for (const FGameplayAttribute& A : Attr)
        if (Vital(A)) C->GetGameplayAttributeValueChangeDelegate(A).AddSP(AsShared(), &FSubject::Changed);
    Session->Record(TEXT("gas"), C->GetClass()->GetFName(), TEXT("observed"), this);
}

#define RCR_TIMED const double T0 = FPlatformTime::Seconds(); ON_SCOPE_EXIT { Charge(T0); }
void FSubject::Activated(UGameplayAbility* A)
{
    RCR_TIMED;
    if (!A) return;
    const FName N = A->GetClass()->GetFName();
    // A close input is a timing hint, never a proven request identifier.
    const uint32 Hint = Local && Session->Now - Session->IntentAt <= .25 ? Session->RecentIntent : 0;
    const uint32 Seq = Session->Record(TEXT("ability"), N, Hint ? TEXT("start_near_input") : TEXT("start"), this, false, Hint);
    if (Attempts.Num() < 32 && Seq) Attempts.Add(FAttempt{A, N, Seq}); else ++Session->Lost;
}
void FSubject::Ended(const FAbilityEndedData& End)
{
    RCR_TIMED;
    const UGameplayAbility* A = End.AbilityThatEnded;
    if (!A) return;
    const int32 At = Attempts.IndexOfByPredicate([A](const FAttempt& X){return X.Ability.Get() == A;});
    const uint32 Seq = At == INDEX_NONE ? 0 : Attempts[At].Seq;
    Session->Record(TEXT("ability"), A->GetClass()->GetFName(), End.bWasCancelled ? TEXT("cancelled") : TEXT("ended"), this, false, Seq);
    if (At != INDEX_NONE) Attempts.RemoveAt(At, 1, EAllowShrinking::No);
}
void FSubject::Failed(const UGameplayAbility* A, const FGameplayTagContainer& Reasons)
{
    RCR_TIMED;
    if (!A) return;
    const uint32 N = Session->Record(TEXT("ability"), A->GetClass()->GetFName(), TEXT("rejected"), this);
    for (const auto& R : Reasons) Session->Record(TEXT("reason"), R.GetTagName(), TEXT("reported"), this, false, N);
    // Explicit rejections, including cooldown and cost failures, are valid outcomes.
}
void FSubject::Changed(const FOnAttributeChangeData& Change)
{
    RCR_TIMED;
    if (Change.OldValue == Change.NewValue) return;
    const FName N(*Change.Attribute.GetName());
    Session->Record(TEXT("attribute"), N, TEXT("changed"), this, N == TEXT("Health") && Change.NewValue <= 0.f,
                    0, Change.OldValue, Change.NewValue, true);
    Fields.Add(N, Change.NewValue);
}
void FSubject::Tag(FGameplayTag Name, int32 Count)
{
    RCR_TIMED;
    Session->Record(TEXT("tag"), Name.GetTagName(), Count > 0 ? TEXT("present") : TEXT("gone"), this,
        false, 0, 0, Count, false);
}
void FSubject::Effect(UAbilitySystemComponent*, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle)
{
    RCR_TIMED;
    if (Spec.Def) Session->Record(TEXT("effect"), Spec.Def->GetClass()->GetFName(), TEXT("applied"), this);
}
void FSubject::Removed(const FActiveGameplayEffect& E)
{
    RCR_TIMED;
    if (E.Spec.Def) Session->Record(TEXT("effect"), E.Spec.Def->GetClass()->GetFName(), TEXT("removed"), this);
}
#undef RCR_TIMED

void FSubject::Field(FName Key, double Value, bool Full, bool Important)
{
    if (!FMath::IsFinite(Value)) return;
    const double* Old = Fields.Find(Key);
    if (Old && *Old == Value && !Full) return;
    Session->Record(TEXT("state"), Key, !Old ? TEXT("initial") : *Old == Value ? TEXT("current") : TEXT("changed"),
            this, Important && !Full, 0, Old ? *Old : Value, Value, true);
    Fields.Add(Key, Value);
}
void FSubject::Named(FName Key, FName Value, bool Full)
{
    const FName* Old = Names.Find(Key);
    if (Old && *Old == Value && !Full) return;
    if (Old && *Old != Value) Session->Record(Key, *Old, TEXT("left"), this);
    Session->Record(Key, Value, Value.IsNone() ? TEXT("absent") : TEXT("current"), this);
    Names.Add(Key, Value);
}

// Only a fixed schema is inspected. No object paths, arbitrary text, player names or struct dumps.
static void Observe(FSubject& S, UObject* Source, FName Key, bool Full, bool Important = false)
{
    if (!Source) return;
    FProperty* Field = Source->GetClass()->FindPropertyByName(Key);
    if (!Field) return;
    const void* Data = Field->ContainerPtrToValuePtr<void>(Source);
    if (const auto* B = CastField<FBoolProperty>(Field)) S.Field(Key, B->GetPropertyValue(Data), Full, Important);
    else if (const auto* A = CastField<FArrayProperty>(Field)) S.Field(Key, FScriptArrayHelper(A, Data).Num(), Full, Important);
    else if (const auto* E = CastField<FEnumProperty>(Field))
    {
        const int64 Index = E->GetUnderlyingProperty()->GetSignedIntPropertyValue(Data);
        S.Named(Key, E->GetEnum()->GetNameByValue(Index), Full);
    }
    else if (const auto* N = CastField<FNumericProperty>(Field))
        S.Field(Key, N->IsFloatingPoint() ? N->GetFloatingPointPropertyValue(Data) : double(N->GetSignedIntPropertyValue(Data)), Full, Important);
    else if (const auto* O = CastField<FObjectPropertyBase>(Field))
    {
        UObject* Ref = O->GetObjectPropertyValue(Data);
        S.Named(Key, IsValid(Ref) ? Ref->GetClass()->GetFName() : NAME_None, Full);
    }
}

static void QuickBar(FSubject& S, UObject* Bar, bool Full)
{
    Observe(S,Bar,TEXT("currentSlotIndex"),Full,true);
    const auto* Array = FindFProperty<FArrayProperty>(Bar->GetClass(),TEXT("Slots"));
    const auto* Inner = Array ? CastField<FObjectPropertyBase>(Array->Inner) : nullptr;
    if (!Inner) return;
    FScriptArrayHelper Slots(Array,Array->ContainerPtrToValuePtr<void>(Bar));
    S.Field(TEXT("Slots"),Slots.Num(),Full);
    static const FName Keys[] = { TEXT("Slot0"), TEXT("Slot1"), TEXT("Slot2"), TEXT("Slot3"),
                                  TEXT("Slot4"), TEXT("Slot5"), TEXT("Slot6"), TEXT("Slot7") };
    if (Slots.Num()>8) ++S.Session->ScopeOmitted;
    for (int32 I=0; I<Slots.Num() && I<8; ++I)
    {
        UObject* Item = Inner->GetObjectPropertyValue(Slots.GetRawPtr(I));
        FName Kind;
        if (IsValid(Item))
        {
            Kind = Item->GetClass()->GetFName();
            if (const auto* Def = FindFProperty<FClassProperty>(Item->GetClass(),TEXT("itemDefinition")))
                if (const auto* C = Cast<UClass>(Def->GetObjectPropertyValue_InContainer(Item))) Kind = C->GetFName();
        }
        S.Named(Keys[I],Kind,Full);
    }
}

static void Components(FSubject& S, AActor* A, bool Full)
{
    if (!A) return;
    static const FName LomTraversalComponentName(TEXT("LomTraversalComponent"));
    static const FName LomJellyTKPilotName(TEXT("LomJellyTKPilot"));
    static const FName LomHunterCombatComponentName(TEXT("LomHunterCombatComponent"));
    static const FName BPC_J_Revive_CName(TEXT("BPC_J_Revive_C"));
    static const FName LomQuickBarComponentName(TEXT("LomQuickBarComponent"));
    static const FName LomInventoryManagerComponentName(TEXT("LomInventoryManagerComponent"));
    static const FName LomEquipmentManagerComponentName(TEXT("LomEquipmentManagerComponent"));
    static const FName B_J_MissionComponent_CName(TEXT("B_J_MissionComponent_C"));
    static const FName LomGameModeManagerComponentName(TEXT("LomGameModeManagerComponent"));
    int32 Budget = 40;
    for (UActorComponent* C : A->GetComponents())
    {
        if (--Budget < 0) { ++S.Session->ScopeOmitted; break; }
        if (!IsValid(C)) continue;
        const FName Type = C->GetClass()->GetFName();
        if (Type == LomTraversalComponentName)
        {
            Observe(S,C,TEXT("Target"),Full); Observe(S,C,TEXT("bKnockedOff"),Full);
        }
        else if (Type == LomJellyTKPilotName)
        {
            Observe(S,C,TEXT("PilotBody"),Full); Observe(S,C,TEXT("bWorldInput"),Full);
        }
        else if (Type == LomHunterCombatComponentName)
        {
            Observe(S,C,TEXT("bCover"),Full); Observe(S,C,TEXT("bRaging"),Full); Observe(S,C,TEXT("Intensity"),Full);
        }
        else if (Type == BPC_J_Revive_CName)
        {
            Observe(S,C,TEXT("bIsReviving"),Full,true); Observe(S,C,TEXT("ReviveDuration"),Full);
        }
        else if (Type == LomQuickBarComponentName) QuickBar(S,C,Full);
        else if (Type == LomInventoryManagerComponentName) Observe(S,C,TEXT("ItemsList"),Full);
        else if (Type == LomEquipmentManagerComponentName) Observe(S,C,TEXT("EquippedItems"),Full);
        else if (Type == B_J_MissionComponent_CName) Observe(S,C,TEXT("QuestStates"),Full,true);
        else if (Type == LomGameModeManagerComponentName)
        {
            Observe(S,C,TEXT("ServerOutcome"),Full,true);
            Observe(S,C,TEXT("CurrentGameModeDefinition"),Full);
        }
    }
}

void FSubject::Sample(bool Full)
{
    APawn* Body = Pawn.Get();
    if (Session->Opt->WorldState && Player.IsValid())
    {
        Observe(*this, Player.Get(), TEXT("bIsReadyToStart"), Full, true);
        Observe(*this, Player.Get(), TEXT("PlayerRunDeaths"), Full, true);
        Observe(*this, Player.Get(), TEXT("PlayerRunRevives"), Full, true);
        Components(*this, Player.Get(), Full);
    }
    if (!Body)
    {
        const auto* PC = Session->Controller.Get();
        if (!Full && Local && Session->IsEligibleForAlarm() && PC && PC->IsInState(NAME_Playing)
            && PC->GetPlayerState<APlayerState>() && !PC->GetPlayerState<APlayerState>()->IsOnlyASpectator())
        {
            if (UnpossessedAt < 0)
            {
                UnpossessedAt = Session->ActiveTime;
                MissingSeq = Session->Record(TEXT("control"),TEXT("PlayingWithoutPawn"),TEXT("observed"),this);
            }
            else if (MissingSeq && Session->ActiveTime - UnpossessedAt >= 15. + FMath::Clamp(Session->Ping*.003,0.,5.))
            {
                Session->Request(TEXT("PlayingWithoutPawn"),MissingSeq);
                MissingSeq = 0;
            }
        }
        else if (!Full) UnpossessedAt = -1;
        if (Full) Session->Record(TEXT("pawn"),NAME_None,TEXT("absent"),this);
        return;
    }
    if (UnpossessedAt >= 0)
    {
        Session->Record(TEXT("control"),TEXT("PlayingWithoutPawn"),TEXT("recovered"),this,false,MissingSeq);
        UnpossessedAt = -1; MissingSeq = 0;
    }
    Field(TEXT("LocalControl"), Body->IsLocallyControlled(), Full);
    Field(TEXT("Role"), int32(Body->GetLocalRole()), Full);
    if (Full) Session->Record(TEXT("pawn"), Type, TEXT("current"), this);
    if (Session->Opt->WorldState)
    {
        Components(*this,Body,Full);
        if (ACharacter* Ch = Cast<ACharacter>(Body))
        {
            if (const auto* Move = Ch->GetCharacterMovement())
                Field(TEXT("MovementMode"), int32(Move->MovementMode.GetValue()), Full);
            if (Ch->GetMesh())
                if (UAnimInstance* Anim = Ch->GetMesh()->GetAnimInstance())
                {
                    const auto* M = Anim->GetCurrentActiveMontage();
                    Named(TEXT("montage"), M && M->IsAsset() ? M->GetFName() : NAME_None, Full);
                }
        }
        if (NPC)
        {
            Observe(*this,Body,TEXT("BehaviorState"),Full);
            if (AAIController* AI = Cast<AAIController>(Body->GetController()))
            {
                if (AI->GetBrainComponent()) Field(TEXT("BrainRunning"), AI->GetBrainComponent()->IsRunning(), Full);
                Field(TEXT("PathFollowing"), int32(AI->GetMoveStatus()), Full);
                const AActor* Focus = AI->GetFocusActor();
                Named(TEXT("AIFocusClass"), Focus ? Focus->GetClass()->GetFName() : NAME_None, Full);
            }
        }
        if (Full)
        {
            const FVector Location = Body->GetActorLocation();
            Field(TEXT("Xcm"), FMath::RoundToDouble(Location.X), true);
            Field(TEXT("Ycm"), FMath::RoundToDouble(Location.Y), true);
            Field(TEXT("Zcm"), FMath::RoundToDouble(Location.Z), true);
            Field(TEXT("SpeedCmPerSecond"), Body->GetVelocity().Size(), true);
        }
    }
    if (!Session->Opt->Abilities) return;
    UAbilitySystemComponent* C = ASC.Get();
    if (!C)
    {
        if (Full) Session->Record(TEXT("gas"),NAME_None,TEXT("unavailable"),this);
        return;
    }
    if (Full || !SampledVitals)
    {
        SampledVitals = true;
        TArray<FGameplayAttribute> Attr;
        C->GetAllAttributes(Attr);
        for (const FGameplayAttribute& A : Attr)
            if (Vital(A)) Field(FName(*A.GetName()), C->GetNumericAttribute(A), Full);
    }
    if (!Full) return;
    FGameplayTagContainer Tags;
    C->GetOwnedGameplayTags(Tags);
    int32 Budget = 64;
    for (const auto& T : Tags)
    {
        if (--Budget < 0) { ++Session->Lost; break; }
        const int32 N = C->GetTagCount(T);
        Session->Record(TEXT("tag"),T.GetTagName(),TEXT("active"),this,false,0,N,N,true);
    }
    int32 Active = 0;
    for (const auto& Spec : C->GetActivatableAbilities())
        if (Spec.Ability && Spec.IsActive())
        {
            ++Active;
            if (Active <= 32) Session->Record(TEXT("ability"),Spec.Ability->GetClass()->GetFName(),TEXT("active"),this);
            else ++Session->Lost;
        }
    const auto Effects = C->GetActiveEffects(FGameplayEffectQuery());
    for (int32 I=0; I<Effects.Num() && I<32; ++I)
    {
        const FActiveGameplayEffect* E = C->GetActiveGameplayEffect(Effects[I]);
        if (E && E->Spec.Def) Session->Record(TEXT("effect"), E->Spec.Def->GetClass()->GetFName(),
            E->bIsInhibited ? TEXT("inhibited") : TEXT("active"), this);
    }
    Session->Lost += FMath::Max(0, Effects.Num()-32);
    Field(TEXT("ActiveAbilities"),Active,true);
    Field(TEXT("VisibleEffects"),Effects.Num(),true);
    Field(TEXT("OwnedTags"),Tags.Num(),true);
}

void FSession::ScanPlayers()
{
    UWorld* W = World.Get();
    if (!W) return;
    ScopeOmitted = 0;
    for (auto& S : Subjects) S->Seen = false;
    auto See = [this](APlayerState* P, APawn* Body, bool Local, bool NPC)
    {
        FSubject* S = nullptr;
        for (auto& Entry : Subjects)
        {
            if (Entry->NPC != NPC) continue;
            if ((NPC && Body && Entry->Pawn.Get() == Body) || (!NPC && ((Local && Entry->Local) ||
                (P && Entry->Player.Get() == P)))) { S = Entry.Get(); break; }
        }
        if (!S)
        {
            if (Subjects.Num() >= MaxActors) { ++ScopeOmitted; return; }
            S = Subjects.Add_GetRef(MakeShared<FSubject>()).Get();
            S->Session = this; S->NPC = NPC;
            S->Local = Local; S->Player = P;
            S->Slot = P && P->GetPlayerId() >= 0 && P->GetPlayerId() < 65536 ? P->GetPlayerId() : -1;
            Record(TEXT("participant"), NAME_None, NPC ? TEXT("npc_observed") : TEXT("joined"), S, !NPC);
        }
        S->Seen = true;
        if (!NPC && (S->Player.Get() != P || (P && P->GetPlayerId() >= 0 && P->GetPlayerId() < 65536 && S->Slot != P->GetPlayerId())))
        {
            S->Player = P;
            S->Slot = P && P->GetPlayerId() >= 0 && P->GetPlayerId() < 65536 ? P->GetPlayerId() : -1;
            Record(TEXT("participant"), NAME_None, TEXT("player_state_changed"), S, true);
        }
        if (S->Pawn.Get() != Body || (S->Id && !Body))
        {
            if (S->Id) Record(TEXT("pawn"), S->Type, TEXT("released"), S, !NPC);
            S->Unbind();
            S->Pawn = Body; S->Fields.Reset(); S->Names.Reset();
            S->Id = Body ? ++NextObject : 0;
            S->Type = Body ? Body->GetClass()->GetFName() : NAME_None;
            const uint32 N = Record(TEXT("pawn"), S->Type, Body ? TEXT("observed") : TEXT("absent"), S, !NPC);
            if (!NPC && IsEligibleForAlarm() && S->Possessions.Repeat(ActiveTime, N, 6, 4.))
                Request(TEXT("PawnOscillation"), S->Possessions.First);
        }
        if (Opt->Abilities)
        {
            UAbilitySystemComponent* Source = SourceOf(Body);
            if (Source != S->ASC.Get()) { S->Unbind(); S->Bind(Source); }
        }
    };
    APlayerController* PC = Controller.Get();
    APlayerState* LocalState = PC ? PC->GetPlayerState<APlayerState>() : nullptr;
    if (PC) See(LocalState, PC->GetPawn(), true, false);
    if (const AGameStateBase* GS = W->GetGameState())
    {
        int32 Left = MaxActors;
        for (APlayerState* P : GS->PlayerArray)
        {
            if (!IsValid(P) || P == LocalState || P->IsABot()) continue;
            if (--Left < 0) { ++ScopeOmitted; break; }
            See(P,P->GetPawn(),false,false);
        }
    }
    // A small server-side sample of pawns, not a scan of all world actors.
    if (Opt->WorldState && Role != NM_Client)
    {
        int32 Seen = 0, Taken = 0;
        for (auto It=W->GetControllerIterator(); It; ++It)
        {
            if (++Seen > 32 || Taken >= 3) { ++ScopeOmitted; break; }
            AAIController* AI = Cast<AAIController>(It->Get());
            APawn* B = AI ? AI->GetPawn() : nullptr;
            if (IsValid(B) && (!PC || PC->GetPawn() != B))
            {
                See(nullptr,B,false,true);
                ++Taken;
            }
        }
    }
    for (int32 I=Subjects.Num()-1; I>=0; --I)
    {
        auto& S = Subjects[I];
        if (!S->Seen)
        {
            Record(TEXT("participant"), S->Type, TEXT("no_longer_observed"), S.Get(), !S->NPC);
            S->Unbind();
            Subjects.RemoveAtSwap(I);
        }
    }
}

void FSession::Action(FName Name, bool Down)
{
    bool* Previous = Actions.Find(Name);
    if (Previous && *Previous == Down) return;
    if (!Previous && Actions.Num() >= 64) { ++Lost; return; }
    Actions.Add(Name,Down);
    if (!Previous && !Down) return;
    const uint32 N = Record(TEXT("input"),Name,Down ? TEXT("pressed") : TEXT("released"),&Global);
    if (Down) { RecentIntent = N; IntentAt = Now; }
}

void FSession::InspectInput()
{
    if (Now < PollInputAt) return;
    PollInputAt = Now + .033;
    const APlayerController* PC = Controller.Get();
    if (!PC) return;
    auto* EI = Cast<UEnhancedPlayerInput>(PC->PlayerInput);
    if (!EI) return;
    // Resolve only game actions already in memory. Never load an asset to observe it.
    if (Now >= ResolveAt)
    {
        ResolveAt = Now + 5.;
        static const TCHAR* const Allow[] = {
            TEXT("/Game/Jelly/Character/Input/IA_AbilityRight.IA_AbilityRight"),
            TEXT("/Game/Jelly/Character/Input/IA_Jump.IA_Jump"),
            TEXT("/Game/Jelly/Character/Input/IA_Movement.IA_Movement"),
            TEXT("/Game/Input/IA_Jump.IA_Jump"),
            TEXT("/Game/Input/IA_Move.IA_Move"),
            TEXT("/Game/Input/Actions/IA_Jump.IA_Jump"),
            TEXT("/Game/Input/Actions/IA_Move.IA_Move"),
            TEXT("/Game/Jelly/Input/IA_ChangeObjectDistance.IA_ChangeObjectDistance"),
            TEXT("/Game/Jelly/Input/IA_Crouch.IA_Crouch"),
            TEXT("/Game/Jelly/Input/IA_DropItem.IA_DropItem"),
            TEXT("/Game/Jelly/Input/IA_EmoteWheel.IA_EmoteWheel"),
            TEXT("/Game/Jelly/Input/IA_ExtendedHUD.IA_ExtendedHUD"),
            TEXT("/Game/Jelly/Input/IA_Interact.IA_Interact"),
            TEXT("/Game/Jelly/Input/IA_Invisible.IA_Invisible"),
            TEXT("/Game/Jelly/Input/IA_PauseMenu.IA_PauseMenu"),
            TEXT("/Game/Jelly/Input/IA_RotateObject.IA_RotateObject"),
            TEXT("/Game/Jelly/Input/IA_ScrollDNA.IA_ScrollDNA"),
            TEXT("/Game/Jelly/Input/IA_StuckRecover.IA_StuckRecover"),
            TEXT("/Game/Jelly/Input/IA_TakeItemInHand.IA_TakeItemInHand"),
            TEXT("/Game/Jelly/Input/IA_Throw.IA_Throw")
        };
        Observed.SetNum(UE_ARRAY_COUNT(Allow));
        for (int32 I=0; I<Observed.Num(); ++I)
            if (!Observed[I].IsValid()) Observed[I] = FindObject<UInputAction>(nullptr,Allow[I]);
    }
    TArray<FName,TInlineAllocator<24>> Down;
    for (const auto& Weak : Observed)
        if (const UInputAction* A = Weak.Get())
            if (const auto* Instance = EI->FindActionInstanceData(A))
                if (Instance->GetValue().IsNonZero()) Down.AddUnique(A->GetFName());
    for (const FName Key : Down) Action(Key,true);
    for (auto& State : Actions)
        if (State.Value && !Down.Contains(State.Key))
        {
            State.Value = false;
            Record(TEXT("input"),State.Key,TEXT("released"),&Global);
        }
}

void FSession::InspectWorld(bool Full)
{
    UWorld* W = World.Get();
    APlayerController* PC = Controller.Get();
    AGameStateBase* GS = W->GetGameState();
    Global.Slot = -1;
    if (PC && PC->PlayerState && PC->PlayerState->GetPlayerId() >= 0 && PC->PlayerState->GetPlayerId() < 65536)
        Global.Slot = PC->PlayerState->GetPlayerId();
    Global.Field(TEXT("Paused"),Paused,Full,true);
    Global.Field(TEXT("BegunPlay"),W->HasBegunPlay(),Full,true);
    Global.Field(TEXT("LocalController"),PC != nullptr,Full,true);
    Global.Named(TEXT("mode"),Mode,Full);
    if (Opt->Network)
    {
        UNetDriver* Driver = W->GetNetDriver();
        Global.Named(TEXT("net_driver"), Driver ? Driver->GetClass()->GetFName() : NAME_None, Full);
        if (GS) Global.Field(TEXT("Participants"),GS->PlayerArray.Num(),Full,true);
        if (Role == NM_Client) Global.Field(TEXT("ServerConnection"), Driver && Driver->ServerConnection != nullptr,Full,true);
        if (PC && PC->PlayerState)
        {
            Ping = PC->PlayerState->GetPingInMilliseconds();
            Global.Field(TEXT("Ping10ms"),FMath::RoundToInt(Ping/10.),Full);
        }
        if (Full && !Driver) Record(TEXT("network"),TEXT("NetDriver"),TEXT("absent"));
    }
    if (Opt->Interface && PC)
    {
        Global.Field(TEXT("Cursor"),PC->bShowMouseCursor,Full);
        if (const auto* Menu = FindFProperty<FObjectPropertyBase>(PC->GetClass(),TEXT("PauseMenu")))
        {
            const auto* Widget = Cast<UUserWidget>(Menu->GetObjectPropertyValue_InContainer(PC));
            Global.Named(TEXT("pause_menu"),IsValid(Widget) ? Widget->GetClass()->GetFName() : NAME_None,Full);
            Global.Field(TEXT("PauseMenuInViewport"),IsValid(Widget) && Widget->IsInViewport(),Full);
        }
        else if (Full) Record(TEXT("ui"),TEXT("PauseMenu"),TEXT("unavailable"));
        Global.Field(TEXT("MoveIgnored"),PC->IsMoveInputIgnored(),Full);
        Global.Field(TEXT("LookIgnored"),PC->IsLookInputIgnored(),Full);
        Global.Named(TEXT("hud"), PC->GetHUD() ? PC->GetHUD()->GetClass()->GetFName() : NAME_None, Full);
        UGameViewportClient* View = GI->GetGameViewportClient();
        if (View && View->Viewport) Global.Field(TEXT("ViewportFocus"),View->Viewport->HasFocus(),Full);
        else if (Full) Record(TEXT("ui"), TEXT("ViewportFocus"), TEXT("unavailable"));
        if (Full) Record(TEXT("ui"),TEXT("OverlayAndInputMode"),TEXT("unavailable"));
    }
    if (Opt->WorldState)
    {
        Components(Global,GS,Full);
        Components(Global,PC,Full);
        Observe(Global,GI.Get(),TEXT("TutorialState"),Full,true);
    }
    if (Full)
    {
        if (Opt->Input) for (const auto& A : Actions) if (A.Value) Record(TEXT("input"),A.Key,TEXT("held"),&Global);
        Global.Field(TEXT("ScopeOmitted"),ScopeOmitted,true);
        Global.Field(TEXT("Subjects"),Subjects.Num(),true);
    }
    if (Opt->Stability && (Full || Now-LastMem >= 3.))
    {
        LastMem = Now;
        const auto Memory = FPlatformMemory::GetStats();
        const double MiB = double(Memory.UsedPhysical) / 1048576.;
        Global.Field(TEXT("ProcessMiB"),FMath::RoundToInt(MiB),Full);
        const bool Low = Memory.AvailablePhysical < 64ull*1024*1024;
        if (Low != LowMemory)
        {
            LowMemory = Low;
            Record(TEXT("memory"),TEXT("LowAvailable"),Low ? TEXT("degraded") : TEXT("recovered"),nullptr,true);
            if (Low) ++Lost;
        }
    }
}

void FSession::Sample(bool Full)
{
    if (!GI.IsValid() || !World.IsValid()) return;
    ScanPlayers();
    InspectWorld(Full);
    for (auto& S : Subjects) S->Sample(Full);
}
}
