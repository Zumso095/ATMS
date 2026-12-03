// Fill out your copyright notice in the Description page of Project Settings.


#include "Input/LomInputConfig.h"

TMap<UInputAction*, FText> ULomInputConfig::GetActionForInputTag(FGameplayTag InputTag)
{
    TMap<UInputAction*, FText> ResultAction;

    for (const FLomInputAction& Action : InputActions)
    {
        if (Action.InputTag.MatchesTagExact(InputTag))
        {
            ResultAction.Add(Action.InputAction, Action.DisplayText);
            break;
        }
    }

    return ResultAction;
}
