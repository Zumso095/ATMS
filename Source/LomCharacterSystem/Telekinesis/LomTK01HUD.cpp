#include "Telekinesis/LomTK01HUD.h"

#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Telekinesis/LomRagdollTKBody.h"
#include "Telekinesis/LomTelekinesisBody.h"
#include "Telekinesis/LomTelekinesisComponent.h"

void ALomTK01HUD::DrawHUD()
{
	Super::DrawHUD();
	APlayerController* PC = GetOwningPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn || !Canvas || !GEngine || Canvas->SizeX < 64 || Canvas->SizeY < 64)
	{
		return;
	}

	const auto* TK = Pawn->FindComponentByClass<ULomTelekinesisComponent>();
	if (!TK)
	{
		return;
	}
	const FLinearColor Aqua(0.14f, 1.f, 0.83f);
	const FLinearColor Amber(1.f, 0.62f, 0.13f);
	const FLinearColor Panel(0.006f, 0.018f, 0.032f, 0.86f);
	const float X = Canvas->SizeX * 0.5f;
	const float Y = Canvas->SizeY * 0.5f;
	const float Scale = FMath::Clamp(FMath::Min(Canvas->SizeX / 1100.f, Canvas->SizeY / 800.f), 1.f, 2.f);
	UFont* Font = GEngine->GetMediumFont();
	// Measure with the drawing font so the panel follows the text at each resolution.
	auto DrawPanel = [&](const FString& Title, const FString& Detail, FLinearColor Color,
		float AnchorX, float AnchorY, const FString& Footer = FString())
	{
		const bool bLeftAligned = !Footer.IsEmpty();
		float TitleWidth = 0.f, TitleHeight = 0.f, DetailWidth = 0.f, DetailHeight = 0.f;
		float FooterWidth = 0.f, FooterHeight = 0.f;
		GetTextSize(Title, TitleWidth, TitleHeight, Font, 1.15f);
		if (!Detail.IsEmpty())
		{
			GetTextSize(Detail, DetailWidth, DetailHeight, Font, 1.f);
		}
		if (!Footer.IsEmpty())
		{
			GetTextSize(Footer, FooterWidth, FooterHeight, Font, 1.f);
		}
		const float Width = FMath::Max3(TitleWidth, DetailWidth, FooterWidth) + 28.f;
		const float Height = TitleHeight + DetailHeight + (Detail.IsEmpty() ? 10.f : 20.f)
			+ (Footer.IsEmpty() ? 0.f : FooterHeight + 4.f);
		const float Fit = FMath::Min3(Scale, (Canvas->SizeX - 16.f) / Width, (Canvas->SizeY - 16.f) / Height);
		const float W = Width * Fit;
		const float H = Height * Fit;
		const float Left = FMath::Clamp(bLeftAligned ? AnchorX : AnchorX - W * .5f, 8.f, Canvas->SizeX - W - 8.f);
		const float Top = FMath::Clamp(bLeftAligned ? AnchorY : AnchorY - H * .5f, 8.f, Canvas->SizeY - H - 8.f);
		DrawRect(Panel, Left, Top, W, H);
		if (bLeftAligned)
		{
			DrawRect(Color, Left, Top, 3.f * Fit, H);
		}
		const float TitleX = bLeftAligned ? 14.f : (Width - TitleWidth) * .5f;
		DrawText(Title, Color, Left + TitleX * Fit, Top + (Detail.IsEmpty() ? 5.f : 8.f) * Fit, Font, 1.15f * Fit);
		if (!Detail.IsEmpty())
		{
			const float DetailX = bLeftAligned ? 14.f : (Width - DetailWidth) * .5f;
			DrawText(Detail, FLinearColor::White, Left + DetailX * Fit, Top + (TitleHeight + 12.f) * Fit, Font, Fit);
		}
		if (!Footer.IsEmpty())
		{
			DrawText(Footer, FLinearColor::White, Left + 14.f * Fit, Top + (TitleHeight + DetailHeight + 16.f) * Fit, Font, Fit);
		}
	};
	FHitResult Hit;
	const ALomTelekinesisBody* Hover = TK->TraceBody(Hit);
	const ALomTelekinesisBody* Held = TK->GetLocalBody();
	const FLinearColor Reticle = Hover || Held ? Aqua : FLinearColor::White;
	DrawRect(Panel, X - 4, Y - 4, 8, 8);
	DrawRect(Reticle, X - 2, Y - 2, 4, 4);

	const TCHAR* Mode = TEXT("SYNCING");
	for (TActorIterator<ALomTelekinesisBody> It(GetWorld()); It; ++It)
	{
		const ALomTelekinesisBody* Body = *It;
		if (!Body->IsExternalPickup() && Body->GetMinGrabbers() > 1)
			Mode = Body->IsPredictive() ? TEXT("PREDICTIVE") : TEXT("DEFAULT");
		const int32 Count = Body->GetGripCount();
		const int32 Required = Body->GetMinGrabbers();
		const FLinearColor Color = Count >= Required ? Aqua : Amber;
		FVector2D Pos;
		if (PC->ProjectWorldLocationToScreen(Body->GetVisualTransform().GetLocation() + FVector(0, 0, 45), Pos, true)
			&& Pos.X >= 0 && Pos.X < Canvas->SizeX && Pos.Y > 0 && Pos.Y < Canvas->SizeY)
		{
			DrawPanel(FString::Printf(TEXT("%s   %d / %d"), Body->IsA<ALomRagdollTKBody>() ? TEXT("NPC") : Body->IsExternalPickup() ? TEXT("LOCK") : Required > 1 ? TEXT("BEAM") : TEXT("CUBE"),
				Count, Required), FString(), Color, Pos.X, Pos.Y);
		}
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (PC->ProjectWorldLocationToScreen(Body->GetVisualGripLocation(Index), Pos, true))
			{
				DrawRect(Panel, Pos.X - 6, Pos.Y - 6, 12, 12);
				DrawRect(Color, Pos.X - 4, Pos.Y - 4, 8, 8);
			}
		}
	}

	FString Header = FString::Printf(TEXT("TK 01    /    %s"), Mode);
	if (PC->PlayerState)
	{
		Header += FString::Printf(TEXT("    /    %.0f ms"), PC->PlayerState->GetPingInMilliseconds());
	}
	DrawPanel(Header, TEXT("WASD  Move     LMB  Hold     Wheel  Reach"), Aqua,
		16.f * Scale, 16.f * Scale, TEXT("Reset     1  Default     2  Predictive     3  Ragdoll"));

	const float StatusY = Canvas->SizeY - 64.f * Scale;
	if (Held)
	{
		const bool bConfirmed = TK->IsGripConfirmed();
		const int32 Count = Held->GetGripCount();
		const int32 Required = Held->GetMinGrabbers();
		const bool bReady = bConfirmed && Count >= Required;
		const FString Status = FString::Printf(TEXT("%s    /    %.0f cm"),
			bConfirmed ? TEXT("Grip confirmed") : TEXT("Confirming grip"), TK->GetHoldDistance());
		FString Hint;
		if (bReady)
		{
			Hint = TEXT("RMB  Throw");
			const int32 Votes = Held->GetPendingThrowCount();
			if (Votes > 0)
			{
				Hint += FString::Printf(TEXT("    /    Votes  %d"), Votes);
			}
		}
		else if (bConfirmed)
		{
			Hint = FString::Printf(TEXT("Waiting for players    %d / %d"), Count, Required);
		}
		DrawPanel(Status, Hint, bReady ? Aqua : Amber, X, StatusY);
	}
	else if (Hover)
	{
		DrawPanel(TEXT("Hold LMB to grab"), FString(), Aqua, X, StatusY);
	}
}
