#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameFramework/GameplayMessageSubsystem.h"
#include "TaggedSpawnConfig.h"
#include "TaggedSpawnDirectorComponent.generated.h"

/** One server-owned director per level. The owner starts generation after request producers are ready. */
UCLASS(Blueprintable, ClassGroup=(TaggedSpawn), meta=(BlueprintSpawnableComponent))
class TAGGEDSPAWN_API UTaggedSpawnDirectorComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UTaggedSpawnDirectorComponent();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Spawn")
	TObjectPtr<UTaggedSpawnConfig> Config;

	/** Used when the item's optional pickup class is absent or not derived from this class. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Spawn")
	TSubclassOf<AActor> DefaultItemActorClass;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Spawn", meta=(ClampMin="0.1"))
	float InitializationTimeout = 10.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Spawn")
	FGameplayTag GenerationState;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Spawn")
	FTaggedSpawnCompleted LastResult;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Tagged Spawn")
	bool SubmitSpawnRequest(const FTaggedSpawnRequest& Request);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Tagged Spawn")
	bool SubmitSpawnModifier(const FTaggedSpawnModifier& Modifier);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Tagged Spawn")
	bool StartGeneration(int32 Seed);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Tagged Spawn")
	bool StartGenerationWithOptions(const FTaggedSpawnGenerate& Options);

	/** Uses the current level and catalog. Does not create actors or consume the queued requests. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Tagged Spawn")
	FTaggedSpawnSimulation Simulate(int32 Seed, int32 Iterations) const;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Tagged Spawn")
	FTaggedSpawnSimulation SimulateWithOptions(const FTaggedSpawnGenerate& Options, int32 Iterations) const;

#if !UE_BUILD_SHIPPING
	void DebugCommand(const TArray<FString>& Args);
	void SimulationCommand(const TArray<FString>& Args);
#endif

protected:
	/** Read only from the definition CDO. Return the unmodified price, or -1 on failure. */
	UFUNCTION(BlueprintNativeEvent, Category="Tagged Spawn")
	int32 ResolveItemDefinition(UObject* Definition, TSoftClassPtr<AActor>& PickupClass) const;

	/** Called on a deferred actor before construction and BeginPlay. */
	UFUNCTION(BlueprintNativeEvent, Category="Tagged Spawn")
	bool PrepareItem(AActor* Item, UObject* Definition);

	/** Return true only after the item has completed its server-side initialization. */
	UFUNCTION(BlueprintNativeEvent, Category="Tagged Spawn")
	bool IsItemReady(AActor* Item) const;

	virtual void InitializeComponent() override;
	virtual void UninitializeComponent() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	bool IsServer() const;
	void ReleaseListeners();
	void OnRequest(FGameplayTag Channel, const FTaggedSpawnRequest& Message);
	void OnModifier(FGameplayTag Channel, const FTaggedSpawnModifier& Message);
	void OnGenerate(FGameplayTag Channel, const FTaggedSpawnGenerate& Message);

	struct FResolved
	{
		FTaggedSpawnGenerationInput Input;
		TMap<FName, TSoftClassPtr<AActor>> Classes;
		TMap<FName, TSoftClassPtr<UObject>> Items;
	};
	bool Collect(const FTaggedSpawnGenerate& Options, FResolved& Out, TArray<FString>& Errors) const;
	void Execute(const FResolved& Data, const FTaggedSpawnPlan& Plan);
	void CheckReady();
	void Complete(bool bFailed);
	void Abort(const FString& Problem);

	TWeakObjectPtr<UGameplayMessageSubsystem> Router;
	TArray<FGameplayMessageListenerHandle> Listeners;
	TArray<FTaggedSpawnRequest> Requests;
	TArray<FTaggedSpawnModifier> Modifiers;
	TSet<FGuid> PendingItems;
	TSet<FGuid> BonusPoints;
	FTimerHandle ReadinessTimer;
	double Deadline = 0;

#if !UE_BUILD_SHIPPING
	struct FDebugPoint
	{
		FGuid PointID;
		FString Label;
		FVector Location;
		FName ZoneID;
		FGameplayTag Type;
		FTaggedSpawnPointTrace Trace;
	};
	void CaptureDebug(const FTaggedSpawnGenerationInput& Input, const FTaggedSpawnPlan& Plan);
	void FinishDebug();
	TArray<FDebugPoint> DebugPoints;
	TMap<FName, FTaggedSpawnZoneBudget> DebugBudgets;
	FTimerHandle DebugTimer;
	FTimerHandle SimulationTimer;
	double GenerationStartSeconds = 0;
#endif
};
