#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "LomRagdollTestNPC.generated.h"

class UAnimSequence;
class ULomRagdollSyncComponent;
class USkeletalMesh;

/** Test character for carrying with telekinesis. It can wake up periodically, also in the players' hands. */
UCLASS()
class LOMCHARACTERSYSTEM_API ALomRagdollTestNPC : public ACharacter
{
	GENERATED_BODY()

public:
	ALomRagdollTestNPC();
	ULomRagdollSyncComponent* GetRagdoll() const { return Ragdoll; }
	void SetWakeTimes(float Down, float Up) { WakeSeconds = Down; AwakeSeconds = Up; }

	/**
	 * Server commands for the Jelly cheat console: "npc" spawns PersonClass, "npc cow" spawns CowClass,
	 * "npcwake 0/1" toggles waking and "npcsolo 0/1" lets one player carry ragdolls.
	 * "tkpoint 0/1" makes the items of all players hang from the point where they are held.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Cheats")
	static bool RunCheat(APawn* Player, const FString& Name, const FString& Argument, bool bOn,
		TSoftClassPtr<ALomRagdollTestNPC> PersonClass, TSoftClassPtr<ALomRagdollTestNPC> CowClass, FString& Reply);
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;

	/** Soft, so that the arena class does not load a character into every game session. */
	UPROPERTY(EditDefaultsOnly, Category="TK01")
	TSoftObjectPtr<USkeletalMesh> TestMesh;

	UPROPERTY(EditDefaultsOnly, Category="TK01")
	TSoftObjectPtr<UAnimSequence> TestIdle;

	/** Time as a ragdoll before standing up, while Lom.Ragdoll.TestWake is on. */
	UPROPERTY(EditAnywhere, Category="TK01", meta=(ClampMin="1", Units="s"))
	float WakeSeconds = 30.f;

	/** Time on the feet before falling again. */
	UPROPERTY(EditAnywhere, Category="TK01", meta=(ClampMin="1", Units="s"))
	float AwakeSeconds = 5.f;

private:
	UPROPERTY(VisibleAnywhere, Category="TK01")
	TObjectPtr<ULomRagdollSyncComponent> Ragdoll;

	UPROPERTY(ReplicatedUsing=OnRep_BodyMesh)
	TObjectPtr<USkeletalMesh> BodyMesh;

	UPROPERTY(Replicated)
	TObjectPtr<UAnimSequence> Idle;

	FTimerHandle WakeTimer;
	float StateSeconds = 0.f;
	void UpdateWake();

	UFUNCTION()
	void OnRep_BodyMesh();
};
