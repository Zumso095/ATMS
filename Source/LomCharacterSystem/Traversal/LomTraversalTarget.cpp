#include "Traversal/LomTraversalTarget.h"

#include "Components/BoxComponent.h"
#include "GameFramework/Character.h"
#include "TimerManager.h"
#include "Traversal/LomTraversalComponent.h"

ALomTraversalTarget::ALomTraversalTarget()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	NetDormancy = DORM_Initial;

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	InteractionBox = CreateDefaultSubobject<UBoxComponent>(TEXT("InteractionBox"));
	InteractionBox->SetupAttachment(RootComponent);
	InteractionBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	InteractionBox->SetCollisionObjectType(ECC_WorldDynamic);
	InteractionBox->SetCollisionResponseToAllChannels(ECR_Ignore);
	InteractionBox->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	InteractionBox->SetGenerateOverlapEvents(false);
	InteractionBox->SetCanEverAffectNavigation(false);
}

bool ALomTraversalTarget::StartTraversal(AActor* User)
{
	ULomTraversalComponent* Component = User ? User->FindComponentByClass<ULomTraversalComponent>() : nullptr;
	return Component && Component->TryStart(this);
}

bool ALomTraversalTarget::CanUse(const AActor* User) const
{
	const ACharacter* Character = Cast<ACharacter>(User);
	const ULomTraversalComponent* Component = User ? User->FindComponentByClass<ULomTraversalComponent>() : nullptr;
	return Character && Component && Component->CanStart() && IsUsable() && IsInReach(*Character) && HasPlaceFor(*Character);
}

void ALomTraversalTarget::SetViewer(AActor* NewViewer)
{
	Viewer = NewViewer;
	UpdateHint();
}

void ALomTraversalTarget::SetCatcher(AActor* NewCatcher)
{
	Catcher = NewCatcher;
	UpdateHint();
}

void ALomTraversalTarget::UpdateHint()
{
	AActor* User = Viewer.IsValid() ? Viewer.Get() : Catcher.Get();
	const bool bVisible = CanUse(User);
	if (bHintVisible && (!bVisible || HintUser.Get() != User))
	{
		bHintVisible = false;
		OnHintChanged(false, HintUser.Get());
	}
	if (bVisible && !bHintVisible)
	{
		bHintVisible = true;
		HintUser = User;
		OnHintChanged(true, User);
	}

	FTimerManager& Timers = GetWorldTimerManager();
	if (!User)
	{
		Timers.ClearTimer(HintTimer);
	}
	else if (!Timers.IsTimerActive(HintTimer))
	{
		Timers.SetTimer(HintTimer, this, &ThisClass::UpdateHint, 0.1f, true);
	}
}

void ALomTraversalTarget::GetOthersAlong(const ACharacter& Character, TArray<double>& Out) const
{
	Out.Reset();
	for (const TWeakObjectPtr<ULomTraversalComponent>& User : Users)
	{
		const ACharacter* Other = User.IsValid() ? Cast<ACharacter>(User->GetOwner()) : nullptr;
		if (Other && Other != &Character)
		{
			Out.Add(GetAlong(*Other));
		}
	}
}

bool ALomTraversalTarget::HasPlaceFor(const ACharacter& Character) const
{
	TArray<double> Others;
	GetOthersAlong(Character, Others);
	return LomTraversal::IsPlaceFree(GetAlong(Character), Others, GetMinGap(Character));
}

void ALomTraversalTarget::AddUser(ULomTraversalComponent* User)
{
	Users.RemoveAll([](const TWeakObjectPtr<ULomTraversalComponent>& Entry) { return !Entry.IsValid(); });
	Users.AddUnique(User);
}

void ALomTraversalTarget::RemoveUser(ULomTraversalComponent* User)
{
	Users.Remove(User);
}
