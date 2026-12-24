#include "Telekinesis/LomTKMotionProbe.h"

#if WITH_DEV_AUTOMATION_TESTS || (UE_BUILD_DEVELOPMENT && !WITH_EDITOR)

namespace LomTKMotion
{
	namespace
	{
		constexpr int32 IntervalMs = 5;
		constexpr int32 MaxLag = 500 / IntervalMs;

		// Use the same stretch of input for every delay. Normalization removes the
		// constant grip offset and keeps a smaller sweep from looking like a delay.
		void FindLag(const TArray<double>& Aim, const TArray<double>& Position, FTrack& Track)
		{
			const int32 Count = Aim.Num() - MaxLag;
			double Best = -2.;
			for (int32 Lag = 0; Lag <= MaxLag; ++Lag)
			{
				double X = 0., Y = 0., XX = 0., YY = 0., XY = 0.;
				for (int32 I = 0; I < Count; ++I)
				{
					const double A = Aim[I], B = Position[I + Lag];
					X += A;
					Y += B;
					XX += A * A;
					YY += B * B;
					XY += A * B;
				}
				const double VarX = XX - X * X / Count, VarY = YY - Y * Y / Count;
				if (VarX <= UE_SMALL_NUMBER || VarY <= UE_SMALL_NUMBER) continue;
				const double Corr = (XY - X * Y / Count) / FMath::Sqrt(VarX * VarY);
				if (Corr > Best)
				{
					Best = Corr;
					Track.LagMs = Lag * IntervalMs;
					Track.Correlation = FMath::Clamp(Corr, -1., 1.);
				}
			}
		}

		void Cross(double Level, double A, double B, double Start, double End, double& TimeMs)
		{
			if (TimeMs < 0. && A < Level && B >= Level)
				TimeMs = 1000. * FMath::Lerp(Start, End, (Level - A) / (B - A));
		}
	}

	void FProbe::Begin(EPhase InPhase, double Now, FVector LocalPoint, FVector Axis)
	{
		Frames.Reset();
		Phase = InPhase;
		Start = Now;
		Local = LocalPoint;
		bValid = FMath::IsFinite(Start) && !Local.ContainsNaN() && !Axis.ContainsNaN();
		Direction = bValid ? Axis.GetSafeNormal() : FVector::ZeroVector;
		bValid &= Phase == EPhase::Rest || !Direction.IsNearlyZero();
	}

	void FProbe::Sample(double Now, const FTransform& Physics, const FTransform& Visual, TOptional<FVector> AimWorld)
	{
		const double Time = Now - Start;
		if (!bValid || !FMath::IsFinite(Time) || Time < 0. || !Physics.IsValid() || !Visual.IsValid()
			|| (AimWorld.IsSet() ? AimWorld->ContainsNaN() : Phase != EPhase::Rest)
			|| (!Frames.IsEmpty() && (Time <= Frames.Last().Time || AimWorld.IsSet() != Frames.Last().Aim.IsSet())))
		{
			bValid = false;
			return;
		}
		Frames.Add(FFrame{Time, {Physics.TransformPosition(Local), Visual.TransformPosition(Local)},
			{Physics.GetRotation(), Visual.GetRotation()}, AimWorld});
	}

	bool FProbe::Measure(FResult& Out) const
	{
		Out = FResult{};
		if (!bValid || Frames.Num() < 3) return false;
		const FFrame& First = Frames[0];
		const double Duration = Frames.Last().Time - First.Time;
		if (Phase == EPhase::Step)
		{
			// Estimate the new command from the settled aim, never from the body's final travel.
			if (First.Time > UE_SMALL_NUMBER) return false;
			int32 Count = 0;
			for (const FFrame& Frame : Frames)
			{
				if (Frame.Time < 0.75 * Duration) continue;
				Out.StepCm += FVector::DotProduct(Frame.Aim.GetValue() - First.Aim.GetValue(), Direction);
				++Count;
			}
			Out.StepCm /= Count;
			if (FMath::IsNearlyZero(Out.StepCm)) return false;
		}

		if (First.Aim.IsSet()) Out.AimSpanCm = 0.;
		FVector PreviousVelocity[2] = {};
		TArray<double> DeltaV[2];
		for (auto& Values : DeltaV) Values.Reserve(Frames.Num() - 2);
		for (int32 I = 0; I < Frames.Num(); ++I)
		{
			const FFrame& Frame = Frames[I];
			Out.MaxGapCm = FMath::Max(Out.MaxGapCm, FVector::Dist(Frame.Position[0], Frame.Position[1]));
			if (!I) continue;
			const FFrame& Prev = Frames[I - 1];
			const double Dt = Frame.Time - Prev.Time;
			Out.MaxFrameMs = FMath::Max(Out.MaxFrameMs, 1000. * Dt);
			for (int32 K = 0; K < 2; ++K)
			{
				FTrack& Track = K ? Out.Visual : Out.Physics;
				const FVector Step = Frame.Position[K] - Prev.Position[K];
				const double Distance = Step.Size();
				const FVector Velocity = Step / Dt;
				if (I > 1) DeltaV[K].Add((Velocity - PreviousVelocity[K]).Size());
				PreviousVelocity[K] = Velocity;
				Track.MaxStepCm = FMath::Max(Track.MaxStepCm, Distance);
				Track.MeanSpeedCmPerSec += Distance / Duration;
				Track.PeakSpeedCmPerSec = FMath::Max(Track.PeakSpeedCmPerSec, Distance / Dt);
				if (Phase == EPhase::Step)
				{
					const double A = FVector::DotProduct(Prev.Position[K] - First.Position[K], Direction) / Out.StepCm;
					const double B = FVector::DotProduct(Frame.Position[K] - First.Position[K], Direction) / Out.StepCm;
					Cross(0.5, A, B, Prev.Time, Frame.Time, Track.T50Ms);
					Cross(0.9, A, B, Prev.Time, Frame.Time, Track.T90Ms);
					Track.PeakPct = FMath::Max(Track.PeakPct, B * 100.);
					// A fast pass through the band is not settling. A rebound can
					// re-enter from above, in which case interpolate the upper edge.
					if (B < 0.95 || B > 1.05) Track.Settle5Ms = -1.;
					else if (A < 0.95 || A > 1.05)
					{
						const double Edge = A < 0.95 ? 0.95 : 1.05;
						Track.Settle5Ms = 1000. * (Prev.Time + Dt * (Edge - A) / (B - A));
					}
				}
				else if (Phase == EPhase::Rest)
				{
					const double Angle = Frame.Rotation[K].AngularDistance(Prev.Rotation[K]);
					Track.PeakSpinDegPerSec = FMath::Max(Track.PeakSpinDegPerSec, FMath::RadiansToDegrees(Angle) / Dt);
					// Actual 3D diameter of this short rest window, including excursions on either side of frame zero.
					for (int32 J = 0; J < I; ++J)
					{
						const FFrame& Other = Frames[J];
						Track.SpanCm = FMath::Max(Track.SpanCm, FVector::Dist(Frame.Position[K], Other.Position[K]));
						Track.VerticalSpanCm = FMath::Max(Track.VerticalSpanCm, FMath::Abs(Frame.Position[K].Z - Other.Position[K].Z));
						const double Arc = Frame.Rotation[K].AngularDistance(Other.Rotation[K]);
						Track.AngleSpanDeg = FMath::Max(Track.AngleSpanDeg, FMath::RadiansToDegrees(Arc));
						if (!K && Frame.Aim.IsSet())
							Out.AimSpanCm = FMath::Max(Out.AimSpanCm, FVector::Dist(Frame.Aim.GetValue(), Other.Aim.GetValue()));
					}
				}
			}
		}
		for (int32 K = 0; K < 2; ++K)
		{
			FTrack& Track = K ? Out.Visual : Out.Physics;
			DeltaV[K].Sort();
			Track.P95DeltaVCmPerSec = DeltaV[K][FMath::CeilToInt(0.95 * DeltaV[K].Num()) - 1];
			if (1000. * Frames.Last().Time - Track.Settle5Ms < 200. - UE_SMALL_NUMBER) Track.Settle5Ms = -1.;
		}
		if (Phase != EPhase::Sweep) return true;

		// Resample the three tracks on one clock before correlating. A frame offset
		// would mean different delays on a 12 Hz host and a 60 Hz client.
		if (Duration < 1.) return false;
		TArray<double> Signals[3];
		double Min[3] = {}, Max[3] = {};
		int32 Next = 1;
		for (int32 I = 0; I <= FMath::FloorToInt(Duration * 1000. / IntervalMs); ++I)
		{
			const double Time = First.Time + I * (IntervalMs / 1000.);
			while (Next + 1 < Frames.Num() && Frames[Next].Time < Time) ++Next;
			const FFrame& A = Frames[Next - 1];
			const FFrame& B = Frames[Next];
			const double Alpha = (Time - A.Time) / (B.Time - A.Time);
			for (int32 K = 0; K < 3; ++K)
			{
				const auto Point = [K](const FFrame& Frame) { return K == 2 ? Frame.Aim.GetValue() : Frame.Position[K]; };
				const double Value = FVector::DotProduct(FMath::Lerp(Point(A), Point(B), Alpha) - Point(First), Direction);
				Signals[K].Add(Value);
				Min[K] = FMath::Min(Min[K], Value);
				Max[K] = FMath::Max(Max[K], Value);
			}
		}
		Out.AimSpanCm = Max[2] - Min[2];
		if (FMath::IsNearlyZero(Out.AimSpanCm)) return false;
		Out.Physics.SpanCm = Max[0] - Min[0];
		Out.Visual.SpanCm = Max[1] - Min[1];
		FindLag(Signals[2], Signals[0], Out.Physics);
		FindLag(Signals[2], Signals[1], Out.Visual);
		return true;
	}

	bool FProbe::MeasureManual(FResult& Out, bool& bReversed)
	{
		bReversed = false;
		if (!bValid || Phase != EPhase::Sweep || Frames.Num() < 3 || !Frames[0].Aim.IsSet()) return false;
		FBox Bounds(ForceInit);
		for (const FFrame& Frame : Frames) Bounds += Frame.Aim.GetValue();
		const FVector Size = Bounds.GetSize();
		const int32 Axis = Size.X >= Size.Y && Size.X >= Size.Z ? 0 : (Size.Y >= Size.Z ? 1 : 2);
		Direction = FVector::ZeroVector;
		Direction[Axis] = 1.;
		const double Span = Size[Axis];
		// A straight uniform pan has perfect correlation at many delays.
		const double Travel = FMath::Abs(Frames.Last().Aim.GetValue()[Axis] - Frames[0].Aim.GetValue()[Axis]);
		bReversed = Span >= 15. && Travel < 0.8 * Span;
		return Measure(Out);
	}

	void FProbe::ReportManual(uint32 Id)
	{
		FResult Result;
		bool bReversed = false;
		if (!MeasureManual(Result, bReversed)) return;
		for (int32 K = 0; K < 2; ++K)
		{
			const FTrack& Track = K ? Result.Visual : Result.Physics;
			const bool bHasLag = bReversed && Track.Correlation >= 0.85 && Track.LagMs < 500.;
			UE_LOG(LogTemp, Display, TEXT("TK11 manual id=%u track=%s seconds=%.2f frames=%d aimSpanCm=%.2f ")
				TEXT("lagMs=%.0f corr=%.3f maxStepCm=%.3f p95DeltaVCmPerSec=%.3f maxGapCm=%.3f maxFrameMs=%.2f"),
				Id, K ? TEXT("visual") : TEXT("physics"), Frames.Last().Time, Frames.Num(), Result.AimSpanCm,
				bHasLag ? Track.LagMs : -1., Track.Correlation, Track.MaxStepCm, Track.P95DeltaVCmPerSec,
				Result.MaxGapCm, Result.MaxFrameMs);
		}
	}

	bool FProbe::Report(const TCHAR* Variant, const TCHAR* Role, FName Item, int32 ForegroundFrames) const
	{
		const TCHAR* Label = Phase == EPhase::Step ? TEXT("Step") : Phase == EPhase::Rest ? TEXT("Rest") : TEXT("Sweep");
		FResult Result;
		if (!Measure(Result))
		{
			UE_LOG(LogTemp, Warning, TEXT("TK10 %s variant=%s role=%s item=%s invalid samples=%d"),
				Label, Variant, Role, *Item.ToString(), Frames.Num());
			return false;
		}
		const double Seconds = Frames.Last().Time - Frames[0].Time;
		for (int32 K = 0; K < 2; ++K)
		{
			const FTrack& Track = K ? Result.Visual : Result.Physics;
			FString Detail;
			if (Phase == EPhase::Step)
				Detail = FString::Printf(TEXT("stepCm=%.2f t50Ms=%.1f t90Ms=%.1f peakPct=%.2f settle5Ms=%.1f"),
					Result.StepCm, Track.T50Ms, Track.T90Ms, Track.PeakPct, Track.Settle5Ms);
			else if (Phase == EPhase::Rest)
				Detail = FString::Printf(TEXT("aimSpanCm=%.4f spanCm=%.4f verticalCm=%.4f angleSpanDeg=%.4f peakSpinDegPerSec=%.3f"),
					Result.AimSpanCm, Track.SpanCm, Track.VerticalSpanCm, Track.AngleSpanDeg, Track.PeakSpinDegPerSec);
			else
				Detail = FString::Printf(TEXT("aimSpanCm=%.2f spanCm=%.2f lagMs=%.0f corr=%.4f"),
					Result.AimSpanCm, Track.SpanCm, Track.LagMs, Track.Correlation);
			UE_LOG(LogTemp, Display, TEXT("TK10 %s variant=%s role=%s item=%s track=%s frames=%d seconds=%.3f fps=%.1f ")
				TEXT("maxFrameMs=%.2f maxGapCm=%.3f meanSpeedCmPerSec=%.3f peakSpeedCmPerSec=%.3f %s ")
				TEXT("maxStepCm=%.3f p95DeltaVCmPerSec=%.3f foregroundFrames=%d"),
				Label, Variant, Role, *Item.ToString(), K ? TEXT("visual") : TEXT("physics"), Frames.Num(), Seconds,
				(Frames.Num() - 1) / Seconds, Result.MaxFrameMs, Result.MaxGapCm, Track.MeanSpeedCmPerSec,
				Track.PeakSpeedCmPerSec, *Detail, Track.MaxStepCm, Track.P95DeltaVCmPerSec, ForegroundFrames);
		}
		return true;
	}
}

#endif
