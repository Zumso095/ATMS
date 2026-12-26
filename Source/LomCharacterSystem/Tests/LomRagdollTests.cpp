#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CoreDelegates.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "Telekinesis/LomRagdollPose.h"
#include "Telekinesis/LomRagdollSyncComponent.h"
#include "Telekinesis/LomRagdollTestNPC.h"
#include "Telekinesis/LomRagdollTKBody.h"
#include "Telekinesis/LomTKBeamComponent.h"
#include "Telekinesis/LomTK01Character.h"
#include "Telekinesis/LomTK01GameMode.h"
#include "Telekinesis/LomTelekinesisComponent.h"
#include "TimerManager.h"

namespace LomTKTests
{
	bool TryClaimArena(const TSharedRef<FString>& Command);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomRagdollPackingTest, "Lom.Ragdoll.Packing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomRagdollPackingTest::RunTest(const FString& Parameters)
{
	FRandomStream Random(41);
	double Worst = 0.;
	for (int32 I = 0; I < 5000; ++I)
	{
		const FQuat Q = FQuat(Random.FRandRange(-1.f, 1.f), Random.FRandRange(-1.f, 1.f),
			Random.FRandRange(-1.f, 1.f), Random.FRandRange(-1.f, 1.f)).GetNormalized();
		if (!Q.IsNormalized()) continue;
		Worst = FMath::Max(Worst, FMath::RadiansToDegrees(
			Q.AngularDistance(FLomRagdollSnapshot::UnpackRotation(FLomRagdollSnapshot::PackRotation(Q)))));
	}
	AddInfo(FString::Printf(TEXT("Worst rotation error %.3f deg"), Worst));
	TestTrue(TEXT("Rotation error below 0.3 deg"), Worst < 0.3);

	FLomRagdollSnapshot Sent;
	Sent.ServerMs = 123456;
	Sent.Epoch = 7;
	Sent.bResting = true;
	Sent.Root = FVector(-1234.5, 20000.3, 88.8);
	for (int32 I = 0; I < 20; ++I) Sent.Rotations.Add(Random.GetUnsignedInt());
	FBitWriter Writer(8192, true);
	bool bOk = false;
	Sent.NetSerialize(Writer, nullptr, bOk);
	TestTrue(TEXT("Written"), bOk && !Writer.IsError());
	AddInfo(FString::Printf(TEXT("20 bodies take %lld bytes"), Writer.GetNumBytes()));
	TestTrue(TEXT("20 bodies fit in 110 bytes"), Writer.GetNumBytes() <= 110);
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FLomRagdollSnapshot Received;
	Received.NetSerialize(Reader, nullptr, bOk);
	TestTrue(TEXT("Read"), bOk && !Reader.IsError());
	TestTrue(TEXT("Root within a millimetre"), Received.Root.Equals(Sent.Root, 0.1));
	Received.Root = Sent.Root;
	TestTrue(TEXT("Everything else is exact"), Received == Sent);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomRagdollTimelineTest, "Lom.Ragdoll.Timeline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomRagdollTimelineTest::RunTest(const FString& Parameters)
{
	auto Make = [](uint32 Ms, double X, bool bResting = false, uint8 Epoch = 1)
	{
		FLomRagdollSnapshot S;
		S.ServerMs = Ms;
		S.Epoch = Epoch;
		S.bResting = bResting;
		S.Root = FVector(X, 0, 0);
		S.Rotations.Add(FLomRagdollSnapshot::PackRotation(FQuat::Identity));
		return S;
	};
	FLomRagdollTimeline Line;
	FLomRagdollPose Pose;
	bool bSettled = false;
	TestFalse(TEXT("Nothing to show"), Line.Sample(0., .08, Pose, bSettled));
	// The local clock is 100 s ahead of the server, which must not matter.
	TestTrue(TEXT("First pose jumps"), Line.Push(Make(1000, 0), 101.));
	TestFalse(TEXT("Second pose blends"), Line.Push(Make(1050, 10), 101.05));
	TestFalse(TEXT("Repeated pose ignored"), Line.Push(Make(1050, 99), 101.06));
	TestFalse(TEXT("Older pose ignored"), Line.Push(Make(1020, 99), 101.06));
	TestEqual(TEXT("Two poses kept"), Line.Num(), 2);
	Line.Sample(101.025, 0., Pose, bSettled);
	TestTrue(TEXT("Halfway"), FMath::IsNearlyEqual(Pose.Root.X, 5., 0.05));
	Line.Push(Make(1100, 20, true), 101.1);
	Line.Sample(101.09, 0., Pose, bSettled);
	TestFalse(TEXT("Still moving to the resting pose"), bSettled);
	Line.Sample(101.2, 0., Pose, bSettled);
	TestTrue(TEXT("Settled exactly"), bSettled && Pose.Root.X == 20.);
	// A minute at rest, then a push. Start from the resting pose, not from an extrapolation.
	Line.Push(Make(61100, 26), 161.1);
	Line.Sample(161.05, 0., Pose, bSettled);
	TestTrue(TEXT("Starts at the resting pose"), FMath::IsNearlyEqual(Pose.Root.X, 20., 0.05) && !bSettled);
	TestTrue(TEXT("New epoch jumps"), Line.Push(Make(61150, 900, false, 2), 161.15));
	Line.Sample(161.15, .08, Pose, bSettled);
	TestEqual(TEXT("No blend across a teleport"), Pose.Root.X, 900.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLomRagdollStuckTest, "Lom.Ragdoll.Stuck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLomRagdollStuckTest::RunTest(const FString& Parameters)
{
	using EAction = FLomRagdollStuckFilter::EAction;
	auto Run = [](FLomRagdollStuckFilter& Filter, double Speed, int32& Calm, int32& Sleep)
	{
		Calm = Sleep = 0;
		for (int32 I = 0; I < 240; ++I)
		{
			const FVector Root(Speed * I / 60. + (I % 2 ? 2. : -2.), 0, 0);
			const EAction Action = Filter.Step(1. / 60., Root, 1.5, 5.);
			Calm += Action == EAction::Calm;
			Sleep += Action == EAction::Sleep;
		}
	};
	int32 Calm = 0, Sleep = 0;
	FLomRagdollStuckFilter Shaking;
	Run(Shaking, 0., Calm, Sleep);
	TestTrue(TEXT("Shaking in place is calmed, then put to sleep"), Calm == 1 && Sleep == 1);
	FLomRagdollStuckFilter Rolling;
	Run(Rolling, 30., Calm, Sleep);
	TestTrue(TEXT("A slowly rolling body is left alone"), Calm == 0 && Sleep == 0);
	return true;
}

namespace LomRagdollTests
{
	// In-process PIE with a dedicated server and two clients. The body needs both of them.
	struct FTrial : TSharedFromThis<FTrial>
	{
		TSharedRef<FString> Command = MakeShared<FString>(TEXT("Lom.TK01.RagdollTrial"));
		TWeakObjectPtr<ALomTK01GameMode> Mode;
		TArray<TWeakObjectPtr<APlayerController>> Clients;
		TWeakObjectPtr<ALomRagdollTestNPC> NPC;
		TStrongObjectPtr<UClass> Class;
		FDelegateHandle Frame;
		/** The frame delegate is weak, so a running trial owns itself until Stop. */
		TSharedPtr<FTrial> Self;
		FString Stage;
		TFunction<bool()> Until;
		TFunction<void()> Next;
		double StageStart = 0., StageLimit = 0.;
		int32 StageSent = 0;
		int64 StageBytes = 0;
		bool bWalk = false;
		double AloneZ = 0.;
		/** Height of the root body on the floor. A lying cow is thicker than a person. */
		double RestZ = 0.;
		bool bFailed = false;
		int32 SavedWake = 1;

		static IConsoleVariable* Wake() { return IConsoleManager::Get().FindConsoleVariable(TEXT("Lom.Ragdoll.TestWake")); }

		struct FServerFrame { double Time; TArray<FVector> Points; };
		TArray<FServerFrame> History;
		// Per client. Live errors include the latency, aligned ones compare the same moment.
		TArray<double> Live[2], Aligned[2], Steps[2];
		TArray<FVector> LastPoints[2];

		UWorld* World() const { return Mode.IsValid() ? Mode->GetWorld() : nullptr; }
		double Now() const { return World()->GetTimeSeconds(); }

		static ULomRagdollSyncComponent* Find(UWorld* InWorld)
		{
			for (TActorIterator<ALomRagdollTestNPC> It(InWorld); It; ++It)
				if (!It->IsActorBeingDestroyed()) return It->GetRagdoll();
			return nullptr;
		}

		static TArray<FVector> Points(const ULomRagdollSyncComponent* Ragdoll)
		{
			TArray<FVector> Result;
			for (int32 I = 0; Ragdoll && I < Ragdoll->GetBodyCount(); ++I)
				Result.Add(Ragdoll->GetBodyTransform(I).GetLocation());
			return Result;
		}

		static double Worst(const TArray<FVector>& A, const TArray<FVector>& B)
		{
			if (A.IsEmpty() || A.Num() != B.Num()) return -1.;
			double Result = 0.;
			for (int32 I = 0; I < A.Num(); ++I) Result = FMath::Max(Result, FVector::Dist(A[I], B[I]));
			return Result;
		}

		static double P95(TArray<double> Values)
		{
			Values.Sort();
			return Values.IsEmpty() ? -1. : Values[FMath::CeilToInt(0.95 * Values.Num()) - 1];
		}

		int64 Bytes() const
		{
			int64 Total = 0;
			const UNetDriver* Driver = World()->GetNetDriver();
			for (const UNetConnection* Connection : Driver->ClientConnections) Total += Connection->OutTotalBytes;
			return Total;
		}

		ULomTelekinesisComponent* Hand(int32 Index) const
		{
			const APawn* Pawn = Clients[Index].IsValid() ? Clients[Index]->GetPawn() : nullptr;
			return Pawn ? Pawn->FindComponentByClass<ULomTelekinesisComponent>() : nullptr;
		}

		bool BothConfirmed() const { return Hand(0)->IsGripConfirmed() && Hand(1)->IsGripConfirmed(); }
		bool NoneHolding() const { return !Hand(0)->IsGripConfirmed() && !Hand(1)->IsGripConfirmed(); }

		ALomRagdollTKBody* Handle() const
		{
			for (TActorIterator<ALomRagdollTKBody> It(World()); It; ++It)
				if (!It->IsActorBeingDestroyed() && It->GetExternalPickup() == NPC.Get()) return *It;
			return nullptr;
		}

		ALomTK01Character* ServerPawn(int32 Index) const
		{
			const APlayerState* State = Clients[Index]->PlayerState;
			for (FConstPlayerControllerIterator It = World()->GetPlayerControllerIterator(); It; ++It)
				if (State && It->Get()->PlayerState && It->Get()->PlayerState->GetPlayerId() == State->GetPlayerId())
					return Cast<ALomTK01Character>(It->Get()->GetPawn());
			return nullptr;
		}

		void Aim(int32 Index, const FVector& Target) const
		{
			Clients[Index]->SetControlRotation((Target - Clients[Index]->GetPawn()->GetPawnViewLocation()).Rotation());
		}

		/** One behind the other, so that both fit through the 140 cm opening. */
		bool PlacePlayers() const
		{
			for (int32 I = 0; I < 2; ++I)
			{
				ALomTK01Character* Player = ServerPawn(I);
				if (!Player) return false;
				Player->GetCharacterMovement()->StopMovementImmediately();
				Player->TeleportTo(FVector(I ? -400. : -260., 0, 100), FRotator::ZeroRotator, false, true);
				Player->GetController()->ClientSetRotation(FRotator::ZeroRotator, true);
			}
			return true;
		}

		/** Aim at the displayed body, exactly as a player would. */
		void AimAtBody() const
		{
			for (int32 I = 0; I < 2; ++I) Aim(I, Points(Find(Clients[I]->GetWorld()))[0]);
		}

		void Go(const TCHAR* Name, double Limit, TFunction<bool()> InUntil, TFunction<void()> InNext)
		{
			Stage = Name;
			StageStart = Now();
			StageLimit = Limit;
			StageBytes = Bytes();
			StageSent = NPC.IsValid() ? NPC->GetRagdoll()->GetSentCount() : 0;
			History.Reset();
			for (int32 I = 0; I < 2; ++I)
			{
				Live[I].Reset();
				Aligned[I].Reset();
				Steps[I].Reset();
				LastPoints[I].Reset();
			}
			Until = MoveTemp(InUntil);
			Next = MoveTemp(InNext);
		}

		void Check(const TCHAR* What, bool bOk)
		{
			UE_LOG(LogTemp, Display, TEXT("Ragdoll check %s: %s"), What, bOk ? TEXT("ok") : TEXT("FAILED"));
			bFailed |= !bOk;
		}

		void Report() const
		{
			const double Seconds = FMath::Max(0.001, Now() - StageStart);
			const int32 Sent = NPC.IsValid() ? NPC->GetRagdoll()->GetSentCount() - StageSent : 0;
			UE_LOG(LogTemp, Display, TEXT("Ragdoll stage=%s seconds=%.2f posesPerSec=%.1f bytesPerSecBothClients=%.0f root=%s"),
				*Stage, Seconds, Sent / Seconds, (Bytes() - StageBytes) / Seconds,
				NPC.IsValid() ? *NPC->GetRagdoll()->GetBodyTransform(0).GetLocation().ToCompactString() : TEXT("none"));
			for (int32 I = 0; I < 2; ++I)
			{
				UE_LOG(LogTemp, Display, TEXT("Ragdoll stage=%s client=%d n=%d liveP95Cm=%.2f alignedP95Cm=%.2f alignedMaxCm=%.2f frameStepP95Cm=%.2f"),
					*Stage, I, Live[I].Num(), P95(Live[I]), P95(Aligned[I]),
					Aligned[I].IsEmpty() ? -1. : FMath::Max(Aligned[I]), P95(Steps[I]));
			}
		}

		/** The caller may still run inside this object, so release it on the next frame. */
		void Stop()
		{
			FCoreDelegates::OnEndFrame.Remove(Frame);
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Keep = MoveTemp(Self)](float) { return false; }));
		}

		void Finish()
		{
			Stop();
			bWalk = false;
			for (int32 I = 0; I < 2; ++I)
				if (auto* Grip = Hand(I)) Grip->EndGrip();
			Wake()->Set(SavedWake, ECVF_SetByConsole);
			UE_LOG(LogTemp, Display, TEXT("Ragdoll trial %s"), bFailed ? TEXT("FAIL") : TEXT("PASS"));
		}

		void Sample()
		{
			ULomRagdollSyncComponent* Server = NPC.IsValid() ? NPC->GetRagdoll() : nullptr;
			if (!Server) return;
			FServerFrame& Now0 = History.AddDefaulted_GetRef();
			Now0.Time = Now();
			Now0.Points = Points(Server);
			if (History.Num() > 120) History.RemoveAt(0);
			for (int32 I = 0; I < 2; ++I)
			{
				if (!Clients[I].IsValid()) continue;
				const TArray<FVector> Shown = Points(Find(Clients[I]->GetWorld()));
				const double Error = Worst(History.Last().Points, Shown);
				if (Error < 0.) continue;
				Live[I].Add(Error);
				// The closest recent server frame removes latency and leaves the distortion of the pose.
				double Best = Error;
				for (const FServerFrame& Old : History)
				{
					const double Match = Worst(Old.Points, Shown);
					if (Match >= 0.) Best = FMath::Min(Best, Match);
				}
				if (Now() - StageStart > 0.6) Aligned[I].Add(Best);
				const double Step = Worst(LastPoints[I], Shown);
				if (Step >= 0.) Steps[I].Add(Step);
				LastPoints[I] = Shown;
			}
		}

		void Tick()
		{
			if (!Mode.IsValid() || !Clients[0].IsValid() || !Clients[0]->GetPawn() || !Clients[1].IsValid()
				|| !Clients[1]->GetPawn())
			{
				bFailed = true;
				Wake()->Set(SavedWake, ECVF_SetByConsole);
				UE_LOG(LogTemp, Display, TEXT("Ragdoll trial FAIL, a world closed"));
				Stop();
				return;
			}
			for (const auto& Client : Clients)
				if (bWalk) Client->GetPawn()->AddMovementInput(FVector::ForwardVector);
			Sample();
			const bool bDone = Until();
			if (!bDone && Now() - StageStart < StageLimit) return;
			Report();
			if (!bDone)
			{
				UE_LOG(LogTemp, Warning, TEXT("Ragdoll stage %s timed out"), *Stage);
				bFailed = true;
				return Finish();
			}
			// Next replaces Next. Keep the running function alive.
			const TFunction<void()> Continue = MoveTemp(Next);
			Continue();
		}

		bool AllResting() const
		{
			for (const auto& Client : Clients)
			{
				const auto* Ragdoll = Find(Client->GetWorld());
				if (!Ragdoll || !Ragdoll->IsResting() || Ragdoll->IsComponentTickEnabled()) return false;
			}
			return NPC->GetRagdoll()->IsResting();
		}

		void CheckRest(const TCHAR* What)
		{
			const TArray<FVector> Server = Points(NPC->GetRagdoll());
			for (int32 I = 0; I < 2; ++I)
			{
				const double Error = Worst(Server, Points(Find(Clients[I]->GetWorld())));
				UE_LOG(LogTemp, Display, TEXT("Ragdoll rest %s client=%d worstBodyErrorCm=%.2f"), What, I, Error);
				Check(TEXT("limbs match at rest within 4 cm"), Error >= 0. && Error < 4.);
			}
		}

		void Start()
		{
			// Waking has its own stage and must not interrupt the others.
			SavedWake = Wake()->GetInt();
			Wake()->Set(0, ECVF_SetByConsole);
			// The rigid test bodies would block the way to the opening. Keys 1 and 2 bring them back.
			for (TActorIterator<ALomTelekinesisBody> It(World()); It; ++It) It->Destroy();
			if (!PlacePlayers())
			{
				bFailed = true;
				return Finish();
			}
			NPC = Mode->SpawnRagdoll(FVector(-60, 0, 110), Class.Get());
			Self = AsShared();
			Frame = FCoreDelegates::OnEndFrame.AddSP(AsShared(), &FTrial::Tick);
			Go(TEXT("fall"), 10., [this] { return Now() - StageStart > 1. && AllResting(); }, [this]
			{
				CheckRest(TEXT("after fall"));
				RestZ = RootZ();
				Quiet();
			});
		}

		double RootZ() const { return NPC->GetRagdoll()->GetBodyTransform(0).GetLocation().Z; }

		void Quiet()
		{
			Go(TEXT("rest"), 4., [this] { return Now() - StageStart > 2.; }, [this]
			{
				Check(TEXT("nothing is sent at rest"), NPC->GetRagdoll()->GetSentCount() == StageSent);
				PullLimb();
			});
		}

		/** Every client draws this many beams, and the held body glows while there is any. */
		bool AllShow(int32 Expected) const
		{
			for (const auto& Client : Clients)
			{
				int32 Beams = 0;
				for (TActorIterator<ALomRagdollTKBody> It(Client->GetWorld()); It; ++It)
					if (It->GetBeams()) Beams += It->GetBeams()->GetVisibleBeamCount();
				const auto* Ragdoll = Find(Client->GetWorld());
				const auto* Skin = Ragdoll ? Ragdoll->GetMesh() : nullptr;
				const bool bGlow = Skin && Skin->GetOverlayMaterial() == ULomTKBeamComponent::GetGlowMaterial();
				if (!Skin || !ULomTKBeamComponent::GetGlowMaterial() || Beams != Expected || bGlow != (Expected > 0)) return false;
			}
			return true;
		}

		/** The part of the body outside the torso that is nearest to the first player. */
		FVector NearestLimb() const
		{
			const TArray<FVector> Shown = Points(Find(Clients[0]->GetWorld()));
			const FVector Eye = Clients[0]->GetPawn()->GetPawnViewLocation();
			FVector Best = Shown[0];
			double BestSq = MAX_dbl;
			for (const FVector& Point : Shown)
			{
				if (FVector::Dist(Point, Shown[0]) < 45. || FVector::DistSquared(Point, Eye) >= BestSq) continue;
				Best = Point;
				BestSq = FVector::DistSquared(Point, Eye);
			}
			return Best;
		}

		/** One player raises an arm, a leg or the head, while the body stays on the floor. */
		void PullLimb()
		{
			Aim(0, NearestLimb());
			Go(TEXT("aim limb"), 2., [this] { return Now() - StageStart > .4; }, [this]
			{
				const bool bBegan = Hand(0)->BeginGrip();
				Check(TEXT("first client can grab a limb"), bBegan);
				if (!bBegan) return Finish();
				Go(TEXT("confirm limb"), 2., [this] { return Hand(0)->IsGripConfirmed(); }, [this]
				{
					const FVector Limb = Handle()->GetGripLocation(0);
					AloneZ = Limb.Z;
					Aim(0, FVector(Limb.X, Limb.Y, 150));
					Go(TEXT("pull limb"), 3., [this] { return Now() - StageStart > 1.5; }, [this]
					{
						const double LimbZ = Handle()->GetGripLocation(0).Z;
						UE_LOG(LogTemp, Display, TEXT("Ragdoll limb before=%.1f after=%.1f rootZ=%.1f"), AloneZ, LimbZ, RootZ());
						Check(TEXT("one player raises a limb"), LimbZ > AloneZ + 15.);
						Check(TEXT("the body stays down"), RootZ() < RestZ + 30.);
						Check(TEXT("both clients see one beam and the glow"), AllShow(1));
						Hand(0)->EndGrip();
						Go(TEXT("drop limb"), 10., [this] { return Now() - StageStart > .5 && AllResting(); }, [this]
						{
							Check(TEXT("beam and glow end with the grip"), AllShow(0));
							AimAtBody();
							Go(TEXT("aim"), 2., [this] { return Now() - StageStart > .4; }, [this] { GrabAlone(); });
						});
					});
				});
			});
		}

		void CheckMass(const TCHAR* When)
		{
			const ULomRagdollSyncComponent* Ragdoll = NPC->GetRagdoll();
			UE_LOG(LogTemp, Display, TEXT("Ragdoll mass %s: bodies=%.2f setting=%.2f"), When, Ragdoll->GetMesh()->GetMass(), Ragdoll->GetCarryMass());
			Check(TEXT("the bodies weigh what the component says"), Ragdoll->GetCarryMass() > 0.f
				&& FMath::IsNearlyEqual(Ragdoll->GetMesh()->GetMass(), Ragdoll->GetCarryMass(), 0.1f));
		}

		void GrabAlone()
		{
			const ALomRagdollTKBody* Body = Handle();
			Check(TEXT("two players are required"), Body && Body->GetMinGrabbers() == 2);
			CheckMass(TEXT("after falling"));
			const bool bBegan = Hand(0)->BeginGrip();
			Check(TEXT("first client can grab the ragdoll"), bBegan);
			if (!Body || !bBegan) return Finish();
			Go(TEXT("confirm first"), 2., [this] { return Hand(0)->IsGripConfirmed(); }, [this]
			{
				AloneZ = Handle()->GetGripLocation(0).Z;
				Aim(0, FVector(-60, 0, 150));
				Go(TEXT("pull alone"), 3., [this] { return Now() - StageStart > 1.5; }, [this]
				{
					Check(TEXT("one player pulls at it"), Handle() && Handle()->GetLastStrainCount() == 1);
					UE_LOG(LogTemp, Display, TEXT("Ragdoll alone rootZ=%.1f gripZ=%.1f before=%.1f"),
						NPC->GetRagdoll()->GetBodyTransform(0).GetLocation().Z, Handle() ? Handle()->GetGripLocation(0).Z : 0., AloneZ);
					Check(TEXT("one player cannot lift it"), RootZ() < RestZ + 30.);
					Aim(1, Points(Find(Clients[1]->GetWorld()))[0]);
					Go(TEXT("aim second"), 2., [this] { return Now() - StageStart > .4; }, [this]
					{
						const bool bSecond = Hand(1)->BeginGrip();
						Check(TEXT("second client can grab the ragdoll"), bSecond);
						if (!bSecond) return Finish();
						Go(TEXT("confirm second"), 2., [this] { return BothConfirmed(); }, [this] { Carry(); });
					});
				});
			});
		}

		void Lift(TFunction<void()> Continue)
		{
			for (int32 I = 0; I < 2; ++I) Aim(I, FVector(-60, 0, 170));
			Go(TEXT("lift"), 3., [this] { return Now() - StageStart > 2.; }, [this, Continue = MoveTemp(Continue)]
			{
				Check(TEXT("lifted above 90 cm"), NPC->GetRagdoll()->GetBodyTransform(0).GetLocation().Z > 90.);
				Check(TEXT("both grips held"), BothConfirmed());
				Continue();
			});
		}

		void Carry()
		{
			Lift([this]
			{
				bWalk = true;
				for (const auto& Client : Clients) Client->SetControlRotation(FRotator::ZeroRotator);
				// The opening is made for a person. A longer body must be turned to fit, so carry it up to there.
				const double GoalX = Class ? 250. : 640.;
				Go(TEXT("carry through opening"), 8., [this, GoalX]
				{
					return NPC->GetRagdoll()->GetBodyTransform(0).GetLocation().X > GoalX;
				}, [this] { Drop(); });
			});
		}

		void Drop()
		{
			bWalk = false;
			Check(TEXT("both grips survived the opening"), BothConfirmed());
			for (int32 I = 0; I < 2; ++I) Hand(I)->EndGrip();
			Go(TEXT("drop"), 10., [this] { return Now() - StageStart > 1. && AllResting(); }, [this]
			{
				CheckRest(TEXT("after carry"));
				// No grip. The physics engine alone must restart the stream.
				NPC->GetRagdoll()->GetSimulatedBody(0)->AddImpulse(FVector(0, 250, 150), true);
				Go(TEXT("push"), 10., [this]
				{
					return NPC->GetRagdoll()->GetSentCount() > StageSent + 5 && AllResting();
				}, [this]
				{
					CheckRest(TEXT("after push"));
					Reset([this] { WakeInHands(); });
				});
			});
		}

		/** A fresh body between the players, held by both. */
		void Reset(TFunction<void()> Continue)
		{
			PlacePlayers();
			NPC = Mode->SpawnRagdoll(FVector(-60, 0, 110), Class.Get());
			Go(TEXT("new body"), 10., [this] { return Now() - StageStart > 1. && AllResting(); },
				[this, Continue = MoveTemp(Continue)] { GrabBoth(Continue); });
		}

		void GrabBoth(TFunction<void()> Continue)
		{
			AimAtBody();
			Go(TEXT("aim both"), 2., [this] { return Now() - StageStart > .4; }, [this, Continue = MoveTemp(Continue)]
			{
				const bool bFirst = Hand(0)->BeginGrip();
				const bool bSecond = Hand(1)->BeginGrip();
				Check(TEXT("both clients can grab"), bFirst && bSecond);
				if (!bFirst || !bSecond) return Finish();
				Go(TEXT("confirm both"), 2., [this] { return BothConfirmed(); }, [this, Continue] { Lift(Continue); });
			});
		}

		/** Upright on every machine: the same place, the head above the capsule centre, the capsule collides. */
		bool AllStanding() const
		{
			auto Stands = [](const ACharacter* Character)
			{
				return Character->GetMesh()->GetSocketLocation(TEXT("head")).Z > Character->GetActorLocation().Z + 40.
					&& Character->GetCapsuleComponent()->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics
					&& Character->GetMesh()->GetAttachParent() == Character->GetCapsuleComponent();
			};
			if (NPC->GetRagdoll()->IsRagdoll() || !NPC->GetCharacterMovement()->IsMovingOnGround() || !Stands(NPC.Get())) return false;
			for (const auto& Client : Clients)
			{
				const auto* Ragdoll = Find(Client->GetWorld());
				const auto* Shown = Ragdoll ? Cast<ACharacter>(Ragdoll->GetOwner()) : nullptr;
				if (!Shown || Ragdoll->IsRagdoll() || !Stands(Shown)
					|| FVector::Dist(Shown->GetActorLocation(), NPC->GetActorLocation()) > 5.) return false;
			}
			return true;
		}

		void WakeInHands()
		{
			// The timer has already run for longer than this while the body was carried.
			Wake()->Set(1, ECVF_SetByConsole);
			NPC->SetWakeTimes(1.f, 4.f);
			Go(TEXT("wake in hands"), 4., [this] { return AllStanding() && NoneHolding(); }, [this]
			{
				const ALomRagdollTKBody* Body = Handle();
				Check(TEXT("a standing NPC cannot be grabbed"), Body && !Body->GetGripCount() && !Body->IsAvailableForGrip());
				Wake()->Set(0, ECVF_SetByConsole);
				Go(TEXT("fall again"), 15., [this] { return NPC->GetRagdoll()->IsRagdoll() && AllResting(); }, [this]
				{
					CheckRest(TEXT("after waking"));
					// The scale must not add up when the same bodies start again.
					CheckMass(TEXT("after waking"));
					Go(TEXT("stay down"), 4., [this] { return Now() - StageStart > 3.; }, [this]
					{
						Check(TEXT("no waking while switched off"), NPC->GetRagdoll()->IsRagdoll());
						Reset([this] { Throw(); });
					});
				});
			});
		}

		void Throw()
		{
			Hand(0)->RequestThrow();
			Go(TEXT("one vote"), 2., [this] { return Now() - StageStart > .8; }, [this]
			{
				Check(TEXT("one vote does not throw"), !Handle()->GetThrowCount() && !Handle()->GetPendingThrowCount() && BothConfirmed());
				for (int32 I = 0; I < 2; ++I) Hand(I)->RequestThrow();
				Go(TEXT("throw"), 10., [this]
				{
					return Now() - StageStart > 1. && Handle()->GetThrowCount() == 1 && NoneHolding() && AllResting();
				}, [this]
				{
					const double X = NPC->GetRagdoll()->GetBodyTransform(0).GetLocation().X;
					UE_LOG(LogTemp, Display, TEXT("Ragdoll throw landed at x=%.0f"), X);
					Check(TEXT("thrown forward"), X > 100.);
					CheckRest(TEXT("after throw"));
					Finish();
				});
			});
		}
	};

	static void RunTrial(const TArray<FString>& Args)
	{
		TSharedRef<FTrial> Trial = MakeShared<FTrial>();
		if (!Args.IsEmpty())
		{
			Trial->Class = TStrongObjectPtr<UClass>(LoadClass<ALomRagdollTestNPC>(nullptr, *Args[0]));
			if (!Trial->Class)
			{
				UE_LOG(LogTemp, Warning, TEXT("Ragdoll trial needs a test NPC class, not %s"), *Args[0]);
				return;
			}
		}
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!IsValid(World) || World->WorldType != EWorldType::PIE
				|| UGameplayStatics::GetCurrentLevelName(World, true) != TEXT("L_TK01")) continue;
			if (World->GetNetMode() == NM_DedicatedServer) Trial->Mode = World->GetAuthGameMode<ALomTK01GameMode>();
			else if (World->GetNetMode() == NM_Client && World->GetFirstPlayerController()
				&& World->GetFirstPlayerController()->GetPawn() && World->GetFirstPlayerController()->PlayerState)
				Trial->Clients.Add(World->GetFirstPlayerController());
		}
		if (!Trial->Mode.IsValid() || Trial->Clients.Num() != 2)
		{
			UE_LOG(LogTemp, Warning, TEXT("Ragdoll trial needs a dedicated L_TK01 PIE server and two ready clients"));
			return;
		}
		if (LomTKTests::TryClaimArena(Trial->Command)) Trial->Start();
	}

	static FAutoConsoleCommand TrialCommand(TEXT("Lom.TK01.RagdollTrial"),
		TEXT("Carry a replicated ragdoll through the opening with two PIE clients, then push, wake and throw it. Optional: class path of another test NPC"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunTrial));
}

#endif
