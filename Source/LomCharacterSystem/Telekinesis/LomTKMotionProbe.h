#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS || (UE_BUILD_DEVELOPMENT && !WITH_EDITOR)

namespace LomTKMotion
{
	enum class EPhase : uint8 { Step, Rest, Sweep };

	struct FTrack
	{
		double MeanSpeedCmPerSec = 0.;
		double PeakSpeedCmPerSec = 0.;
		double MaxStepCm = 0.;
		// P95 of the magnitude of the difference of successive 3D frame velocities.
		double P95DeltaVCmPerSec = 0.;
		// Step crossings are measured from Begin. -1 means the level was never reached.
		double T50Ms = -1.;
		double T90Ms = -1.;
		double PeakPct = 0.;
		// Last entry into [95%,105%] that lasts to the end for at least 200 ms.
		double Settle5Ms = -1.;
		// 3D diameter at rest, projected peak-to-peak distance during a sweep.
		double SpanCm = 0.;
		double VerticalSpanCm = 0.;
		double AngleSpanDeg = 0.;
		double PeakSpinDegPerSec = 0.;
		// -1 means no measurable response for cross-correlation.
		double LagMs = -1.;
		double Correlation = 0.;
	};

	struct FResult
	{
		FTrack Physics;
		FTrack Visual;
		double StepCm = 0.;
		double AimSpanCm = -1.;
		double MaxGapCm = 0.;
		double MaxFrameMs = 0.;
	};

	/** One phase on the local driver's clock. Keep the same mesh-local point throughout. */
	class FProbe
	{
	public:
		void Begin(EPhase InPhase, double Now, FVector LocalPoint, FVector Axis);
		/** For a step, sample the old aim at Begin before moving the camera. Aim is optional only at rest. */
		void Sample(double Now, const FTransform& Physics, const FTransform& Visual, TOptional<FVector> AimWorld = {});
		bool Measure(FResult& Out) const;
		/** Manual play has no prescribed axis. Require a visible reversal before estimating lag. */
		bool MeasureManual(FResult& Out, bool& bReversed);
		void ReportManual(uint32 Id);
		bool Report(const TCHAR* Variant, const TCHAR* Role, FName Item, int32 ForegroundFrames) const;

	private:
		struct FFrame
		{
			double Time;
			FVector Position[2];
			FQuat Rotation[2];
			TOptional<FVector> Aim;
		};

		EPhase Phase = EPhase::Rest;
		double Start = 0.;
		FVector Local = FVector::ZeroVector;
		FVector Direction = FVector::ZeroVector;
		TArray<FFrame> Frames;
		bool bValid = false;
	};
}

#endif
