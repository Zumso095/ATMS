#pragma once

#include "CoreMinimal.h"

class UStaticMeshComponent;

namespace LomTKCollision
{
	// Server spring target for a box-shaped TK01 body, in world space.
	FVector LimitTarget(UStaticMeshComponent* Mesh, const FVector& Anchor, const FVector& Desired);
}
