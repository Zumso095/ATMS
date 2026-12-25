#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "LomBiteEffects.generated.h"

UCLASS()
class LOMCHARACTERSYSTEM_API ULomBiteDamageEffect : public UGameplayEffect
{
	GENERATED_BODY()
public:
	ULomBiteDamageEffect();
};

UCLASS()
class LOMCHARACTERSYSTEM_API ULomBiteCooldownEffect : public UGameplayEffect
{
	GENERATED_BODY()
public:
	ULomBiteCooldownEffect();
};

/** Effect context identifies the attacker. Only the owning ability removes this hold. */
UCLASS()
class LOMCHARACTERSYSTEM_API ULomBiteHoldEffect : public UGameplayEffect
{
	GENERATED_BODY()
public:
	ULomBiteHoldEffect();
};
