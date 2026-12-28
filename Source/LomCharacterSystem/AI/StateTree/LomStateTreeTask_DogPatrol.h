#pragma once

#include "CoreMinimal.h"
#include "AI/LomDogAIController.h"
#include "AI/StateTree/LomStateTreeTask_Wander.h"
#include "LomStateTreeTask_DogPatrol.generated.h"

USTRUCT()
struct LOMCHARACTERSYSTEM_API FLomDogBranchData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Context")
	TObjectPtr<AAIController> AIController = nullptr;

	float UntilUpdate = 0.f;
	double Deadline = 0.;
	double NextMove = 0.;
	FLomAnimalMoveRequest Move;
	EStateTreeRunStatus MoveResult = EStateTreeRunStatus::Failed;
	FVector Destination = FVector::ZeroVector;
	FLomPatrolProgress Progress;
	int32 RouteIndex = 0;
	bool bOnSpline = false;
	bool bApproaching = false;
	bool bCheckingCover = false;
	bool bTurningToContact = false;
	bool bUseControllerRotation = false;
	bool bOrientToMovement = false;
	bool bTriedAlternate = false;
	bool Reached(const FVector& Feet, double Radius) const
	{
		return MoveResult == EStateTreeRunStatus::Succeeded &&
			FVector::DistSquared2D(Feet, Destination) <= FMath::Square(Radius) &&
			FMath::Abs(Feet.Z - Destination.Z) <= 120.;
	}
	void StartSearch(ALomDogAIController& AI, double Now, bool bTrack);
	void BuildSearchPoints(const ALomDogAIController& AI, bool bTrack);
	void NextSearchPoint(ALomDogAIController& AI, double Now);
	uint32 SearchRevision = 0;
	TArray<FVector> SearchPoints;

	bool MoveNear(FVector Point, float Radius, bool bPartial = false);
	void RandomStep(FVector Center, float Radius);
};

USTRUCT(meta=(Hidden))
struct LOMCHARACTERSYSTEM_API FLomDogBranch : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FLomDogBranchData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	explicit FLomDogBranch(ELomDogMode InMode = ELomDogMode::Calm);
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
protected:
	static bool RefreshAssignment(ALomDogAIController& AI, double Now);
	static void UpdateSearch(ALomDogAIController& AI, FLomDogBranchData& Data, double Now);
	static void FinishAttack(ALomDogAIController& AI);
	static bool CheckAttackTarget(ALomDogAIController& AI);
	virtual void Start(ALomDogAIController&, FLomDogBranchData&, double) const {}
	virtual void Update(ALomDogAIController&, FLomDogBranchData&, double) const {}
private:
	ELomDogMode Mode;
};

USTRUCT(meta=(DisplayName="Dog Calm", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogCalm : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogCalm() : FLomDogBranch(ELomDogMode::Calm) {}
};

USTRUCT(meta=(DisplayName="Dog Patrol", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogPatrol : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogPatrol() : FLomDogBranch(ELomDogMode::Patrol) {}
	static bool PostQuiet(double Now, bool bAlone, float Seconds, double& Deadline);
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};

USTRUCT(meta=(DisplayName="Dog Observe", Category="AI|Dog"))
struct LOMCHARACTERSYSTEM_API FLomStateTreeTask_DogObserve : public FLomDogBranch
{
	GENERATED_BODY()
	FLomStateTreeTask_DogObserve() : FLomDogBranch(ELomDogMode::Observe) {}
	virtual void Start(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
	virtual void Update(ALomDogAIController& AI, FLomDogBranchData&, double Now) const override;
};
