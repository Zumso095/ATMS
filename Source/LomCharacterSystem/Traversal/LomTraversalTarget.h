#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Traversal/LomTraversalRules.h"
#include "LomTraversalTarget.generated.h"

class ACharacter;
class UBoxComponent;
class ULomTraversalComponent;

/** Common part of ladders and ziplines: who may use it and who is on it now. */
UCLASS(Abstract)
class LOMCHARACTERSYSTEM_API ALomTraversalTarget : public AActor
{
	GENERATED_BODY()

public:
	ALomTraversalTarget();

	/** Server: call from the Blueprint Interact event. Returns false when the character can't start now. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Traversal")
	bool StartTraversal(AActor* User);

	/** Any machine: may this character attach from where it stands. For the hint and the outline. */
	UFUNCTION(BlueprintPure, Category = "Traversal")
	bool CanUse(const AActor* User) const;

	/**
	 * Local player: who looks at this target now, null when nobody. The interaction trace reports only a change
	 * of target, so while somebody looks the availability is checked again on a timer.
	 */
	UFUNCTION(BlueprintCallable, Category = "Traversal")
	void SetViewer(AActor* NewViewer);

	/** Local player: may catch this target in the air without looking at it. */
	void SetCatcher(AActor* NewCatcher);

	/** Show or hide the hint and the outline. */
	UFUNCTION(BlueprintImplementableEvent, Category = "Traversal")
	void OnHintChanged(bool bVisible, AActor* User);

	virtual ELomCustomMovement GetMovement() const { return ELomCustomMovement::None; }
	virtual bool IsUsable() const { return true; }
	/** Distance check on the server, from the character to the place where it may attach. */
	virtual bool IsInReach(const ACharacter& Character) const { return false; }
	virtual double GetAlong(const ACharacter& Character) const { return 0.; }
	/** Free distance between capsule centres of two users. */
	virtual double GetMinGap(const ACharacter& Character) const { return 0.; }
	virtual FRotator GetFacing() const { return GetActorRotation(); }

	bool HasPlaceFor(const ACharacter& Character) const;
	void GetOthersAlong(const ACharacter& Character, TArray<double>& Out) const;

	/** Kept by ULomTraversalComponent on every machine, so the client predicts blocking too. */
	void AddUser(ULomTraversalComponent* User);
	void RemoveUser(ULomTraversalComponent* User);

	/** Farthest distance from which a character may attach. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", Units = "cm"))
	float Reach = 300.f;

	/** How fast the character is pulled to the ladder or the rope. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "1", Units = "cm/s"))
	float AttachSpeed = 600.f;

	/** How far the camera may turn sideways from the direction the body faces. 0 = no limit. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal", meta = (ClampMin = "0", ClampMax = "180", Units = "deg"))
	float ViewYawLimit = 100.f;

	/** Put the gadget away when the character attaches. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Traversal")
	bool bPutGadgetAway = false;

protected:
	/** Hit by the interaction trace (Visibility), does not block movement. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Traversal")
	TObjectPtr<UBoxComponent> InteractionBox;

private:
	void UpdateHint();

	TWeakObjectPtr<AActor> Viewer;
	TWeakObjectPtr<AActor> Catcher;
	/** Who sees the hint now. */
	TWeakObjectPtr<AActor> HintUser;
	FTimerHandle HintTimer;
	bool bHintVisible = false;
	TArray<TWeakObjectPtr<ULomTraversalComponent>> Users;
};
