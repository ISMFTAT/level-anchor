#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "ILevelEditor.h"
#include "ImageUtils.h"
#include "LevelAnchorColor.h"
#include "LevelAnchorGizmo.h"
#include "LevelAnchorOperations.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SceneView.h"
#include "Rendering/SlateRenderer.h"
#include "Selection.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Slate/SceneViewport.h"
#include "SLevelViewport.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UnrealWidget.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
TSharedPtr<SWidget> FindWidget(TSharedRef<SWidget> Root, TFunctionRef<bool(const SWidget&)> Match)
{
    if (Match(*Root)) { return Root; }
    FChildren* Children = Root->GetChildren();
    for (int32 I = 0; Children && I < Children->Num(); ++I)
    {
        if (auto Result = FindWidget(Children->GetChildAt(I), Match)) { return Result; }
    }
    return {};
}

TSharedPtr<SButton> TaggedButton(TSharedRef<SWidget> Root, FName Tag)
{
    auto Widget = FindWidget(Root, [Tag](const SWidget& W) { return W.GetType() == FName("SButton") && W.GetTag() == Tag; });
    return StaticCastSharedPtr<SButton>(Widget);
}

TSharedPtr<SButton> PickerButton(TSharedRef<SColorPicker> Picker, const FText& Caption)
{
    auto Widget = FindWidget(Picker, [&Caption](const SWidget& W)
    {
        if (W.GetType() != FName("SButton")) { return false; }
        auto Button = StaticCastSharedRef<SButton>(const_cast<SWidget&>(W).AsShared());
        return FindWidget(Button->GetContent(), [&Caption](const SWidget& Child)
        {
            return Child.GetType() == FName("STextBlock") && static_cast<const STextBlock&>(Child).GetText().EqualTo(Caption);
        }).IsValid();
    });
    return StaticCastSharedPtr<SButton>(Widget);
}

bool PreviewPickerColor(TSharedRef<SColorPicker> Picker)
{
    auto& Slate = FSlateApplication::Get();
    Slate.Tick(ESlateTickType::Widgets);
    auto Control = FindWidget(Picker, [](const SWidget& Widget)
    {
        return (Widget.GetType() == FName("SColorWheel") || Widget.GetType() == FName("SColorSpectrum"))
            && Widget.GetVisibility().IsVisible() && Widget.GetCachedGeometry().GetLocalSize().X > 20;
    });
    if (!Control) { return false; }
    const FGeometry& Geo = Control->GetCachedGeometry();
    const FVector2D Extent = Geo.GetLocalSize();
    const FVector2D Pos = Geo.LocalToAbsolute(FVector2D(Extent.X * .32, Extent.Y * .63));
    const TSet<FKey> Down{EKeys::LeftMouseButton}, Up;
    const FReply Reply = Control->OnMouseButtonDown(Geo, FPointerEvent(0, Pos, Pos, Down, EKeys::LeftMouseButton, 0, FModifierKeysState()));
    Control->OnMouseButtonUp(Geo, FPointerEvent(0, Pos, Pos, Up, EKeys::LeftMouseButton, 0, FModifierKeysState()));
    return Reply.IsEventHandled();
}

struct FNativeHandle
{
    FIntPoint Pixel = FIntPoint::ZeroValue;
    double Reach = 0;
    double BestDistance = TNumericLimits<double>::Max();
};

TMap<EAxisList::Type, FNativeHandle> ReadNativeHandles(FViewport& Viewport, FVector2D Center, double Scale)
{
    const FIntPoint C(FMath::RoundToInt(Center.X), FMath::RoundToInt(Center.Y));
    const int32 Radius = FMath::CeilToInt(100 * Scale);
    FIntRect Region(C - FIntPoint(Radius, Radius), C + FIntPoint(Radius, Radius));
    Region.Clip(FIntRect(FIntPoint::ZeroValue, Viewport.GetSizeXY()));
    TArray<HHitProxy*> Proxies;
    Viewport.GetHitProxyMap(Region, Proxies);
    TMap<EAxisList::Type, FNativeHandle> Handles;
    for (int32 I = 0; I < Proxies.Num(); ++I)
    {
        HHitProxy* Proxy = Proxies[I];
        if (!Proxy || !Proxy->IsA(HWidgetAxis::StaticGetType())) { continue; }
        const auto Axis = static_cast<HWidgetAxis*>(Proxy)->Axis;
        const FIntPoint Pixel = Region.Min + FIntPoint(I % Region.Width(), I / Region.Width());
        FNativeHandle& Handle = Handles.FindOrAdd(Axis);
        const double Distance = FVector2D::Distance(FVector2D(Pixel), Center);
        Handle.Reach = FMath::Max(Handle.Reach, Distance);
        const bool bSingle = Axis == EAxisList::X || Axis == EAxisList::Y || Axis == EAxisList::Z;
        const double DistanceToTarget = FMath::Abs(Distance - (bSingle ? 36.0 : 19.0) * Scale);
        if (DistanceToTarget < Handle.BestDistance)
        {
            Handle.Pixel = Pixel;
            Handle.BestDistance = DistanceToTarget;
        }
    }
    return Handles;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAnchorColorControlTest, "LevelAnchor.Editor.MarkerColor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelAnchorColorControlTest::RunTest(const FString&)
{
    const auto Tab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId("LevelAnchor"));
    if (!TestTrue(TEXT("Anchor panel opened"), Tab.IsValid())) { return false; }
    const FLinearColor Original = LevelAnchor::GetMarkerColor();
    ON_SCOPE_EXIT { DestroyColorPicker(); LevelAnchor::SetMarkerColor(Original); Tab->RequestCloseTab(); };
    const auto Swatch = TaggedButton(Tab->GetContent(), "LevelAnchor.MarkerColor");
    const auto Reset = TaggedButton(Tab->GetContent(), "LevelAnchor.ResetMarkerColor");
    if (!TestTrue(TEXT("Color swatch and reset controls present"), Swatch && Reset)) { return false; }
    LevelAnchor::SetMarkerColor(FLinearColor(.15f, .42f, .83f));
    const FLinearColor Seed = LevelAnchor::GetMarkerColor();
    for (bool bCancel : {true, false})
    {
        Swatch->SimulateClick();
        auto Picker = GetColorPicker();
        if (!TestTrue(TEXT("Swatch opens the engine color picker"), Picker.IsValid())) { return false; }
        if (!TestTrue(TEXT("Interacted with the native picker color surface"), PreviewPickerColor(Picker.ToSharedRef()))) { return false; }
        const FLinearColor Preview = LevelAnchor::GetMarkerColor();
        TestFalse(TEXT("Picker updates live color before close"), Preview.Equals(Seed, .005f));
        auto Action = PickerButton(Picker.ToSharedRef(), bCancel
            ? NSLOCTEXT("ColorPicker", "CancelButton", "Cancel")
            : NSLOCTEXT("ColorPicker", "OKButton", "OK"));
        if (!TestTrue(TEXT("Native picker close control"), Action.IsValid())) { return false; }
        Action->SimulateClick();
        FSlateApplication::Get().Tick(ESlateTickType::Widgets);
        TestTrue(bCancel ? TEXT("Cancel restores saved color") : TEXT("OK keeps edited color"),
            LevelAnchor::GetMarkerColor().Equals(bCancel ? Seed : Preview, .005f));
        FConfigFile OnDisk;
        OnDisk.Read(GEditorPerProjectIni);
        FString Stored;
        FLinearColor StoredColor;
        const bool Found = OnDisk.GetString(TEXT("/Script/LevelAnchor.LevelAnchorUserSettings"), TEXT("MarkerColor"), Stored);
        TestTrue(bCancel ? TEXT("Cancel preserves the original value on disk") : TEXT("OK persists the new color on disk"),
            Found && StoredColor.InitFromString(Stored) && StoredColor.Equals(bCancel ? Seed : Preview, .005f));
    }
    Reset->SimulateClick();
    TestTrue(TEXT("Reset button restores original gold"), LevelAnchor::GetMarkerColor().Equals(FLinearColor(1.f, .62f, .05f), .005f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAnchorAxisTest, "LevelAnchor.Editor.AxisDrag",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelAnchorAxisTest::RunTest(const FString&)
{
    auto* Current = GEditor->GetEditorWorldContext().World();
    if (Current && Current->GetOutermost()->IsDirty()) { AddError(TEXT("Use a fresh editor with no unsaved edits")); return false; }
    UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
    auto Editor = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor").GetFirstLevelEditor();
    auto LevelViewport = Editor ? Editor->GetActiveViewportInterface() : nullptr;
    if (!TestTrue(TEXT("Active level viewport"), LevelViewport.IsValid())) { return false; }
    auto Scene = LevelViewport->GetSceneViewport();
    auto Widget = LevelViewport->GetViewportWidget().Pin();
    auto& Slate = FSlateApplication::Get();
    auto Window = Slate.FindWidgetWindow(Widget.ToSharedRef());
    auto& Client = LevelViewport->GetLevelViewportClient();
    const FVector OldLocation = Client.GetViewLocation();
    const FRotator OldRotation = Client.GetViewRotation();
    const auto OldType = Client.GetViewportType();
    const float SavedScale = Slate.GetApplicationScale();
    const auto OldMode = Client.GetWidgetMode();
    const auto OldCoords = Client.GetWidgetCoordSystemSpace();
    auto* ViewportSettings = GetMutableDefault<ULevelEditorViewportSettings>();
    const bool bWasGridEnabled = ViewportSettings->GridEnabled;
    const FVector2D OldPointer = Slate.GetCursorPos();
    const FLinearColor PreviousColor = LevelAnchor::GetMarkerColor();
    ON_SCOPE_EXIT
    {
        LevelAnchor::EndGrab(true);
        LevelAnchor::DeselectAnchor();
        LevelAnchor::SetMarkerColor(PreviousColor);
        Client.SetWidgetMode(OldMode);
        Client.SetWidgetCoordSystemSpace(OldCoords);
        ViewportSettings->GridEnabled = bWasGridEnabled;
        Slate.SetCursorPos(OldPointer);
        Slate.SetApplicationScale(SavedScale);
        Client.SetViewportType(OldType);
        Client.SetViewLocation(OldLocation);
        Client.SetViewRotation(OldRotation);
        FAutomationEditorCommonUtils::CreateNewMap();
    };
    Client.SetViewportType(LVT_Perspective);
    Client.SetWidgetMode(UE::Widget::WM_Translate);
    Client.SetWidgetCoordSystemSpace(COORD_World);
    ViewportSettings->GridEnabled = false;
    AStaticMeshActor* Selected = World->SpawnActor<AStaticMeshActor>();
    auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    Selected->GetStaticMeshComponent()->SetStaticMesh(Cube);
    const FVector OriginalActor(0, 1600, -80);
    Selected->SetActorLocation(OriginalActor);
    GEditor->SelectNone(false, true, false);
    GEditor->SelectActor(Selected, true, true);
    const FVector Origin(20, -32, 70);
    LevelAnchor::SetAnchor(Origin);
    LevelAnchor::SetMarkerColor(FLinearColor(1.f, .012f, .8f));
    const auto Paint = [&]()
    {
        Slate.Tick(ESlateTickType::Widgets);
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
        Client.GetModeTools()->Tick(&Client, 1.f / 60.f);
#endif
        Client.Invalidate();

        Scene->InvalidateHitProxy();
        Scene->Draw();
        Slate.GetRenderer()->FlushCommands();
    };
    const auto ScreenAt = [&](FVector2D Pixel)
    {
        const FIntPoint Size = Scene->GetSizeXY();
        const FGeometry& G = Widget->GetCachedGeometry();
        const FVector2D Extent = G.GetLocalSize();
        return FVector2D(G.LocalToAbsolute(FVector2D(Pixel.X * Extent.X / Size.X, Pixel.Y * Extent.Y / Size.Y)));
    };
    const TSet<FKey> Pressed{EKeys::LeftMouseButton}, Released;
    const auto Down = [&](FVector2D Pixel) { const auto P = ScreenAt(Pixel); Slate.ProcessMouseButtonDownEvent(Window->GetNativeWindow(), FPointerEvent(0, P, P, Pressed, EKeys::LeftMouseButton, 0, FModifierKeysState())); };
    const auto Up = [&](FVector2D Pixel) { const auto P = ScreenAt(Pixel); Slate.ProcessMouseButtonUpEvent(FPointerEvent(0, P, P, Released, EKeys::LeftMouseButton, 0, FModifierKeysState())); };
    const auto Project = [&](const FVector& Position)
    {
        FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Scene.Get(), World->Scene, Client.EngineShowFlags));
        FSceneView* View = Client.CalcSceneView(&Family);
        FVector2D Pixel = FVector2D::ZeroVector;
        TestTrue(TEXT("Fixture is visible in this view"), View && View->WorldToPixel(Position, Pixel));
        return Pixel;
    };
    const auto FaceTarget = [&](const FVector& Target, const FVector& Offset)
    {
        Client.SetViewLocation(Target + Offset);
        Client.SetViewRotation((-Offset).Rotation());
        Paint();
    };

    const FVector EndOn(-1400, 0, 0);
    const auto Stock = [&]
    {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
        FEditorModeTools& Tools = *Client.GetModeTools();
        const bool bViewportITF = Tools.SupportsViewportITF();
        ON_SCOPE_EXIT { Tools.SetSupportsViewportITF(bViewportITF); };
        Tools.SetSupportsViewportITF(false);
#endif
        FaceTarget(OriginalActor, EndOn);
        return ReadNativeHandles(*Scene, Project(OriginalActor), Client.GetDPIScale());
    }();
    if (!TestTrue(TEXT("Stock actor widget exposes Y and Z when viewed along X"),
        Stock.Contains(EAxisList::Y) && Stock.Contains(EAxisList::Z))) { return false; }
    FaceTarget(Origin, EndOn);
    const FVector2D EndOnCenter = Project(Origin);
    Down(EndOnCenter); Up(EndOnCenter);
    if (!TestTrue(TEXT("Clicking the diamond selects the anchor"), LevelAnchor::IsPicked())) { return false; }
    Paint();
    const auto EndOnAnchor = ReadNativeHandles(*Scene, EndOnCenter, Client.GetDPIScale());
    for (auto Axis : { EAxisList::X, EAxisList::Y, EAxisList::Z })
    {
        const auto* ActorHandle = Stock.Find(Axis);
        const auto* AnchorHandle = EndOnAnchor.Find(Axis);
        const double ActorReach = ActorHandle ? ActorHandle->Reach : 0;
        const double AnchorReach = AnchorHandle ? AnchorHandle->Reach : 0;
        TestTrue(*FString::Printf(TEXT("End-on axis %d projects like the stock widget (actor %.1f px, anchor %.1f px)"),
            int32(Axis), ActorReach, AnchorReach), FMath::Abs(ActorReach - AnchorReach) < 4);
    }

    const auto Hover = [&](FVector2D Pixel)
    {
        const FVector2D Position = ScreenAt(Pixel);
        const FVector2D Previous = Slate.GetCursorPos();
        Slate.SetCursorPos(Position);
        Slate.ProcessMouseMoveEvent(FPointerEvent(0, Position, Previous, Released, EKeys::Invalid, 0, FModifierKeysState()));
        const FIntPoint P(FMath::FloorToInt(Pixel.X), FMath::FloorToInt(Pixel.Y));
        Client.GetCursor(Scene.Get(), P.X, P.Y);
        Client.CheckHoveredHitProxy(Scene->GetHitProxy(P.X, P.Y));
    };
    const auto DragMove = [&](FVector2D From, FVector2D To)
    {
        Slate.ProcessMouseMoveEvent(FPointerEvent(0, ScreenAt(To), ScreenAt(From), Pressed, EKeys::Invalid, 0, FModifierKeysState()));
        Scene->OnFinishedPointerInput();
        Client.UpdateMouseDelta();
    };

    const EAxisList::Type Axes[] = { EAxisList::X, EAxisList::Y, EAxisList::Z, EAxisList::XY, EAxisList::XZ, EAxisList::YZ };
    for (int32 Case = 0; Case < UE_ARRAY_COUNT(Axes); ++Case)
    {
        const auto Axis = Axes[Case];

        Slate.SetApplicationScale(Case == 2 ? SavedScale * 1.25f : SavedScale);
        const FVector CameraOffset = Case % 2 == 0 ? FVector(-950, -800, 620) : FVector(800, -1050, 760);
        const FVector Pos = LevelAnchor::GetAnchor();
        FaceTarget(Pos, CameraOffset);
        const FVector2D Center = Project(Pos);
        const double Scale = Client.GetDPIScale();
        TestTrue(*FString::Printf(TEXT("Widget %s follows anchor %s during gesture %d (selected %d)"),
            *Client.GetWidgetLocation().ToString(), *Pos.ToString(), Case, LevelAnchor::IsPicked()), Client.GetWidgetLocation().Equals(Pos, .01));
        const auto Handles = ReadNativeHandles(*Scene, Center, Scale);
        const auto* Handle = Handles.Find(Axis);
        if (!Handle)
        {
            FString Available;
            for (const auto& Pair : Handles) { Available += FString::Printf(TEXT(" %d:%.0fpx"), int32(Pair.Key), Pair.Value.Reach); }
            AddError(FString::Printf(TEXT("Native handle %d missing at %s after orbit; visible axes:%s"), int32(Axis), *Center.ToString(), *Available));
            continue;
        }
        FString ReportDir;
        if (Case == 0 && FParse::Value(FCommandLine::Get(), TEXT("ReportOutputPath="), ReportDir))
        {
            const FIntPoint C(FMath::RoundToInt(Center.X), FMath::RoundToInt(Center.Y));
            const FIntRect Crop(C - FIntPoint(180, 130), C + FIntPoint(180, 130));
            FIntVector Size;
            TArray<FColor> Colors;
            if (Slate.TakeScreenshot(Widget.ToSharedRef(), Crop, Colors, Size))
            {
                int32 Magenta = 0;
                for (int32 Y = Size.Y / 2 - 12; Y <= Size.Y / 2 + 12; ++Y)
                {
                    for (int32 X = Size.X / 2 - 12; X <= Size.X / 2 + 12; ++X)
                    {
                        const FColor C0 = Colors[Y * Size.X + X];
                        if (C0.R > 160 && C0.G < 90 && C0.B > 130) { ++Magenta; }
                    }
                }
                TestTrue(TEXT("Custom marker color rendered in the center of the gizmo"), Magenta >= 6);
                for (FColor& Color : Colors) { Color.A = 255; }
                TArray64<uint8> Compressed;
                FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Colors, Compressed);
                TestTrue(TEXT("Saved rendered XYZ controls"), FFileHelper::SaveArrayToFile(Compressed,
                    *(FPaths::GetPath(ReportDir) / TEXT("AxisHandles.png"))));
            }
        }
        const FVector2D Start = FVector2D(Handle->Pixel) + FVector2D(.5, .5);
        const FVector Direction((Axis & EAxisList::X) ? 1.0 : 0.0, (Axis & EAxisList::Y) ? 1.0 : 0.0, (Axis & EAxisList::Z) ? 1.0 : 0.0);
        const FVector2D ScreenDirection = (Project(Pos + Direction * 100) - Center).GetSafeNormal();
        const FVector2D End = Start + ScreenDirection * 45 * Scale;
        Hover(Start);
        TestEqual(TEXT("Native mouse hover identifies the requested handle"), int32(Client.GetCurrentWidgetAxis()), int32(Axis));
        Down(Start);
        DragMove(Start, Start + (End - Start) * .35);
        DragMove(Start + (End - Start) * .35, End);
        const FVector Preview = LevelAnchor::GetAnchor();
        TestTrue(TEXT("Native tracking previews the drag"), LevelAnchor::Dragging() && !Preview.Equals(Pos, .01));
        Up(End);
        const FVector Delta = LevelAnchor::GetAnchor() - Pos;
        bool bConstrained = true;
        for (int32 Component = 0; Component < 3; ++Component)
        {
            bConstrained &= Direction[Component] ? FMath::Abs(Delta[Component]) > .01 : FMath::Abs(Delta[Component]) < .001;
        }
        TestTrue(*FString::Printf(TEXT("Handle %d moves the expected components: %s"), int32(Axis), *Delta.ToString()), bConstrained);
        if (Delta.IsNearlyZero(.001)) { continue; }
        TestTrue(TEXT("Undo entire drag in one transaction"), GEditor->UndoTransaction());
        TestTrue(TEXT("Undo restores drag origin"), LevelAnchor::GetAnchor().Equals(Pos, .001));
        Paint();
        Hover(Start);
        Down(Start);
        DragMove(Start, Start + (End - Start) * .35);
        DragMove(Start + (End - Start) * .35, End);
        Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
        Up(End);
        TestFalse(TEXT("Escape ends active gizmo drag"), LevelAnchor::Dragging());
        TestTrue(TEXT("Escape rolls back provisional axis movement"), LevelAnchor::GetAnchor().Equals(Pos, .001));
        TestTrue(TEXT("Scene selection and model location stay intact"),
            GEditor->GetSelectedActorCount() == 1 && Selected->IsSelected() && Selected->GetActorLocation().Equals(OriginalActor));
    }
    Paint();
    const FIntPoint Size = Scene->GetSizeXY();
    const FVector2D Blank(Size.X * .28, Size.Y * .65);
    Down(Blank); Up(Blank);
    TestFalse(TEXT("Ordinary blank click deselects the anchor"), LevelAnchor::IsPicked());
    TestEqual(TEXT("Ordinary viewport click reaches UE selection"), GEditor->GetSelectedActorCount(), 0);
    Client.SetWidgetMode(UE::Widget::WM_Rotate);
    const FVector2D WithoutActor = Project(LevelAnchor::GetAnchor());
    Down(WithoutActor); Up(WithoutActor);
    Paint();
    const auto EmptySelectionHandles = ReadNativeHandles(*Scene, WithoutActor, Client.GetDPIScale());
    TestTrue(TEXT("Anchor supplies the native translation widget without an actor selection"),
        LevelAnchor::IsPicked() && Client.GetWidgetMode() == UE::Widget::WM_Translate &&
        EmptySelectionHandles.Contains(EAxisList::X) && EmptySelectionHandles.Contains(EAxisList::Y) &&
        EmptySelectionHandles.Contains(EAxisList::Z) && GEditor->GetSelectedActorCount() == 0);
    Down(Blank); Up(Blank);
    TestTrue(TEXT("Deselecting the anchor restores the previous rotation mode"),
        !LevelAnchor::IsPicked() && Client.GetWidgetMode() == UE::Widget::WM_Rotate);
    return true;
}
#endif
