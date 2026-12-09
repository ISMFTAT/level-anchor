#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "ILevelEditor.h"
#include "LevelAnchorColor.h"
#include "LevelAnchorGizmo.h"
#include "LevelAnchorOperations.h"
#include "LevelAnchorPicking.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"
#include "SceneView.h"
#include "Slate/SceneViewport.h"
#include "SLevelViewport.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "Widgets/SViewport.h"

namespace
{
struct FMarkerFrameRun
{
    FAutomationTestBase& Test;
    TSharedPtr<SLevelViewport> LevelViewport;
    TWeakObjectPtr<AStaticMeshActor> Model;
    int32 Index = 0, FailedFrames = 0, Captures = 0;
    uint64 PreviousFrame = MAX_uint64;
    double Deadline = 0, MaxError = 0;
    FVector2D LastProjection = FVector2D::ZeroVector;
    FString FirstFailure;
    FString Csv = TEXT("frame,phase,expected_x,expected_y,observed_x,observed_y,gold_pixels,pass\n");
    bool WasRealtime, WasGameView;
    ELevelViewportType OldType;
    FVector OldLocation;
    FRotator OldRotation;
    FLinearColor OldMarkerColor;

    FMarkerFrameRun(FAutomationTestBase& InTest, const TSharedPtr<SLevelViewport>& InViewport)
        : Test(InTest), LevelViewport(InViewport)
    {
        auto& Client = LevelViewport->GetLevelViewportClient();
        WasRealtime = Client.IsRealtime();
        WasGameView = Client.IsInGameView();
        OldType = Client.GetViewportType();
        OldLocation = Client.GetViewLocation();
        OldRotation = Client.GetViewRotation();
        OldMarkerColor = LevelAnchor::GetMarkerColor();
        LevelAnchor::ResetMarkerColor();
    }

    void Redraw()
    {
        LevelViewport->GetLevelViewportClient().Invalidate();
        LevelViewport->GetSceneViewport()->Draw();

        FSlateApplication::Get().GetRenderer()->FlushCommands();
    }

    void Sample(const TCHAR* Phase, bool bVisible, bool bUpdateProjection = true)
    {
        auto Widget = LevelViewport->GetViewportWidget().Pin();
        auto Scene = LevelViewport->GetSceneViewport();
        auto& Client = LevelViewport->GetLevelViewportClient();
        if (!Widget || !Scene) { Test.AddError(TEXT("Missing rendered viewport")); return; }
        if (bUpdateProjection)
        {
            const FIntPoint Size = Scene->GetSizeXY();
            FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Scene.Get(), Client.GetWorld()->Scene, Client.EngineShowFlags));
            FSceneView* View = Client.CalcSceneView(&Family);
            FVector2D Pixel;
            if (!View || !View->WorldToPixel(LevelAnchor::GetAnchor(), Pixel) || Size.X <= 0 || Size.Y <= 0)
            {
                Test.AddError(TEXT("Cannot project test anchor"));
                return;
            }
            const FVector2D DrawSize = Widget->GetCachedGeometry().GetDrawSize();
            LastProjection = FVector2D(Pixel.X * DrawSize.X / Size.X, Pixel.Y * DrawSize.Y / Size.Y);
        }

        const FIntPoint Center(FMath::RoundToInt(LastProjection.X), FMath::RoundToInt(LastProjection.Y));
        const FIntRect Area(Center - FIntPoint(26, 26), Center + FIntPoint(27, 27));
        FIntVector Size(0, 0, 0);
        TArray<FColor> Pixels;
        const bool bCaptured = FSlateApplication::Get().TakeScreenshot(Widget.ToSharedRef(), Area, Pixels, Size);
        int32 Gold = 0;
        FIntPoint Min(Area.Max), Max(Area.Min);
        if (bCaptured)
        {
            for (int32 Y = 0; Y < Size.Y; ++Y)
            {
                for (int32 X = 0; X < Size.X; ++X)
                {
                    const FColor P = Pixels[Y * Size.X + X];
                    if (P.R >= 160 && P.G >= 75 && int32(P.R) > P.G + 8 && int32(P.G) > P.B + 40)
                    {
                        const FIntPoint Position(Area.Min.X + X, Area.Min.Y + Y);
                        Min = Min.ComponentMin(Position);
                        Max = Max.ComponentMax(Position);
                        ++Gold;
                    }
                }
            }
        }
        const FVector2D Observed = Gold ? (FVector2D(Min) + FVector2D(Max)) * .5 : FVector2D(-1, -1);
        const double Error = FVector2D::Distance(Observed, LastProjection);
        if (bVisible && Gold >= 8) { MaxError = FMath::Max(MaxError, Error); }
        const bool bPass = bCaptured && (bVisible ? Gold >= 8 && Error <= 2.5 : Gold == 0);
        if (!bPass)
        {
            ++FailedFrames;
            if (FirstFailure.IsEmpty())
            {
                FirstFailure = FString::Printf(TEXT("%s frame %llu expected %s observed %s, %d gold pixels, capture=%d"),
                    Phase, GFrameCounter, *LastProjection.ToString(), *Observed.ToString(), Gold, bCaptured);
            }
        }
        Csv += FString::Printf(TEXT("%llu,%s,%.2f,%.2f,%.2f,%.2f,%d,%d\n"), GFrameCounter, Phase,
            LastProjection.X, LastProjection.Y, Observed.X, Observed.Y, Gold, bPass);
        ++Captures;
    }

    bool NextFrame()
    {
        if (PreviousFrame == GFrameCounter) { return false; }
        PreviousFrame = GFrameCounter;
        return true;
    }

    bool EditorSequence()
    {
        if (!NextFrame()) { return false; }
        auto& Client = LevelViewport->GetLevelViewportClient();
        const TCHAR* Phase = TEXT("static");
        if (Index == 0) { Redraw(); }
        if (Index >= 12 && Index < 24)
        {
            Phase = TEXT("camera");
            Client.SetViewLocation(FVector(-1100, (Index - 11) * 8, 0));
            Client.SetViewRotation(FRotator(0, (Index - 11) * .2, 0));
            Redraw();
        }
        if (Index >= 24 && Index < 36)
        {
            Phase = TEXT("model-drag");
            if (Index % 3 != 2 && Model.IsValid())
            {
                const FVector Delta(0, 8, 2);
                GEditor->ApplyDeltaToActor(Model.Get(), true, &Delta, nullptr, nullptr);
                Redraw();
            }
            if (Index == 35 && Model.IsValid()) { Model->PostEditMove(true); }
        }
        if (Index >= 36 && Index < 48)
        {
            Phase = TEXT("picked");
            if (Index == 36)
            {
                const FIntPoint Size = Client.Viewport->GetSizeXY();
                Test.TestTrue(TEXT("Pick changes anchor in rendered viewport"),
                    LevelAnchor::PickAt(Client, FIntPoint(Size.X * 37 / 100, Size.Y * 58 / 100)));
                Redraw();
            }
        }
        if (Index >= 48 && Index < 52)
        {
            Phase = TEXT("game-view");
            if (Index == 48) { Client.SetGameView(true); Redraw(); }
        }
        if (Index >= 52)
        {
            Phase = TEXT("editor-restored");
            if (Index == 52) { Client.SetGameView(false); Redraw(); }
        }
        Sample(Phase, Index < 48 || Index >= 52);
        ++Index;
        return Index == 56;
    }

    void Finish()
    {
        FString ReportDir;
        if (FParse::Value(FCommandLine::Get(), TEXT("ReportOutputPath="), ReportDir))
        {
            const FString Result = FPaths::GetPath(ReportDir) / TEXT("MarkerFrames.csv");
            Test.TestTrue(TEXT("Saved per-frame marker measurements"), FFileHelper::SaveStringToFile(Csv, *Result));
        }
        Test.TestEqual(TEXT("All requested frame captures completed"), Captures, 64);
        Test.TestEqual(*FString::Printf(TEXT("Missing, displaced or unexpected marker frames (%s)"), *FirstFailure), FailedFrames, 0);
        Test.AddInfo(FString::Printf(TEXT("Captured %d rendered frames; maximum measured marker center error %.2f physical pixels"), Captures, MaxError));
        auto& Client = LevelViewport->GetLevelViewportClient();
        Client.SetRealtime(WasRealtime);
        Client.SetGameView(WasGameView);
        Client.SetViewportType(OldType);
        Client.SetViewLocation(OldLocation);
        Client.SetViewRotation(OldRotation);
        LevelAnchor::SetMarkerColor(OldMarkerColor);
        FAutomationEditorCommonUtils::CreateNewMap();
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAnchorMarkerTest, "LevelAnchor.Editor.MarkerFrames",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelAnchorMarkerTest::RunTest(const FString&)
{
    UWorld* Current = GEditor->GetEditorWorldContext().World();
    if (Current && Current->GetOutermost()->IsDirty()) { AddError(TEXT("Test needs a fresh editor with no unsaved map edits")); return false; }
    UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
    auto Editor = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor").GetFirstLevelEditor();
    auto Viewport = Editor ? Editor->GetActiveViewportInterface() : nullptr;
    if (!TestTrue(TEXT("Active level viewport is available"), Viewport.IsValid())) { return false; }
    auto State = MakeShared<FMarkerFrameRun>(*this, Viewport);
    auto& Client = Viewport->GetLevelViewportClient();
    Client.SetRealtime(false);
    Client.SetGameView(false);
    Client.SetViewportType(LVT_Perspective);
    Client.SetViewLocation(FVector(-1100, 0, 0));
    Client.SetViewRotation(FRotator::ZeroRotator);
    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
    Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Actor->SetActorLocation(FVector(100, 250, -130));
    State->Model = Actor;
    GEditor->SelectNone(false, true, false);
    GEditor->SelectActor(Actor, true, true);
    LevelAnchor::SetAnchor(FVector(200, -132, 78));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([State]() { return State->EditorSequence(); }));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([State]()
    {
        if (!State->Deadline) { State->Deadline = FPlatformTime::Seconds() + 25; }
        if (!GEditor->PlayWorld)
        {
            if (FPlatformTime::Seconds() < State->Deadline) { return false; }
            State->Test.AddError(TEXT("PIE did not start")); return true;
        }
        if (!State->NextFrame()) { return false; }
        if (State->Index == 60)
        {
            auto& Client = State->LevelViewport->GetLevelViewportClient();
            const FIntPoint P(FMath::RoundToInt(State->LastProjection.X), FMath::RoundToInt(State->LastProjection.Y));
            State->Test.TestFalse(TEXT("PIE cannot begin an anchor gizmo interaction"), LevelAnchor::GrabGizmo(Client, P));
            State->Test.TestFalse(TEXT("No editor gizmo drag in PIE"), LevelAnchor::Dragging());
        }

        if (++State->Index > 60) { State->Sample(TEXT("PIE"), false, false); }
        return State->Index == 64;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([State]()
    {
        if (GEditor->PlayWorld || !State->NextFrame()) { return false; }
        if (State->Index <= 64) { State->Redraw(); State->Index = 65; }
        State->Sample(TEXT("after-PIE"), true);
        if (++State->Index < 69) { return false; }
        State->Finish();
        return true;
    }));
    return true;
}
#endif
