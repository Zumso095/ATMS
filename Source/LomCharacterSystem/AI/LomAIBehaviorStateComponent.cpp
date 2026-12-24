#include "AI/LomAIBehaviorStateComponent.h"

#include "GameFramework/Actor.h"
#include "Net/UnrealNetwork.h"

ULomAIBehaviorStateComponent::ULomAIBehaviorStateComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void ULomAIBehaviorStateComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ULomAIBehaviorStateComponent, BehaviorState);
}

uint32 ULomAIBehaviorStateComponent::EnterBehavior(FGameplayTag State)
{
	static const FGameplayTag Root = FGameplayTag::RequestGameplayTag(TEXT("Jelly.AI.State"));
	if (!GetOwner() || !GetOwner()->HasAuthority() || State == Root || !State.MatchesTag(Root)) return 0;
	if (++Generation == 0) ++Generation;
	if (BehaviorState != State)
	{
		GetOwner()->FlushNetDormancy();
		BehaviorState = State;
		GetOwner()->ForceNetUpdate();
	}
	return Generation;
}

void ULomAIBehaviorStateComponent::ExitBehavior(uint32 Token)
{
	if (!Token || Token != Generation || !BehaviorState.IsValid() || !GetOwner() || !GetOwner()->HasAuthority()) return;
	GetOwner()->FlushNetDormancy();
	BehaviorState = FGameplayTag();
	GetOwner()->ForceNetUpdate();
}
