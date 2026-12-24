#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "LomTK01HUD.generated.h"

UCLASS()
class LOMCHARACTERSYSTEM_API ALomTK01HUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
};
