#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "LomAIVoiceComponent.generated.h"

class UFMODAudioComponent;
class UFMODEvent;

USTRUCT(BlueprintType)
struct LOMCHARACTERSYSTEM_API FLomAIVoiceCue
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice", meta=(Categories="Jelly.AI.Voice"))
	FGameplayTag Tag;

	/** Use a spatial FMOD one-shot. Variation and attenuation are authored in FMOD Studio. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice")
	TObjectPtr<UFMODEvent> Event = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice", meta=(ClampMin="0", ClampMax="4"))
	float Volume = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice", meta=(ClampMin="0", Units="s"))
	float FirstDelayMin = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice", meta=(ClampMin="0", Units="s"))
	float FirstDelayMax = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice")
	bool bRepeat = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice", meta=(ClampMin="0.1", Units="s", EditCondition="bRepeat"))
	float IntervalMin = 2.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice", meta=(ClampMin="0.1", Units="s", EditCondition="bRepeat"))
	float IntervalMax = 2.f;

	/** Server signal, independent of whether a local audio event is assigned. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Voice")
	bool bEmitGameplayNoise = false;

	float Delay(bool bFirst) const;
	float Cadence(float Concern) const;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FLomVoiceNoise);

/** One active voice per pawn. Server owns cadence, clients play attached FMOD events. */
UCLASS(ClassGroup=(AI), meta=(BlueprintSpawnableComponent))
class LOMCHARACTERSYSTEM_API ULomAIVoiceComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	ULomAIVoiceComponent();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="AI|Voice", meta=(TitleProperty="Tag"))
	TArray<FLomAIVoiceCue> Cues;

	/** Bind the pawn's noise publisher here. This delegate never runs on remote clients. */
	UPROPERTY(BlueprintAssignable, Category="AI|Voice")
	FLomVoiceNoise OnGameplayNoise;

	UFUNCTION(BlueprintPure, Category="AI|Voice")
	FGameplayTag GetActiveVoice() const { return ActiveTag; }

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Voice")
	int32 StartVoice(FGameplayTag Tag);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="AI|Voice")
	void StopVoice(int32 Token);

	/** Speeds up ambient calls only. Gameplay alarms keep their authored intervals. */
	void SetConcern(float Normalized);

	const FLomAIVoiceCue* FindCue(FGameplayTag Tag) const;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	friend class FLomVoiceTest;
	void Schedule(int32 Token, float Seconds);
	void Emit(int32 Token);
	void StopLocal();

	UFUNCTION(NetMulticast, Unreliable)
	void MulticastPlayVoice(FGameplayTag Tag);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastStopVoice();

	FTimerHandle Timer;
	float Concern = 0.f;
	FGameplayTag ActiveTag;
	int32 Generation = 0;
	bool bSentAudio = false;
	TWeakObjectPtr<UFMODAudioComponent> Playing;
};
