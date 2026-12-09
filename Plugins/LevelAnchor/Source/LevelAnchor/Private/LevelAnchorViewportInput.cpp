#include "LevelAnchorViewportInput.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandInfo.h"
#include "GenericPlatform/GenericApplication.h"
#include "HitProxies.h"
#include "ILevelEditor.h"
#include "LevelAnchorGizmo.h"
#include "LevelAnchorOperations.h"
#include "LevelAnchorPicking.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Modules/ModuleManager.h"
#include "SLevelViewport.h"
#include "UnrealClient.h"
#include "UnrealWidget.h"
#include "Widgets/SViewport.h"

namespace
{
FInputChord MouseChord(const FPointerEvent& Event)
{
    return FInputChord(Event.GetEffectingButton(), Event.IsShiftDown(), Event.IsControlDown(), Event.IsAltDown(), Event.IsCommandDown());
}

TOptional<FIntPoint> ScenePixel(const FGeometry& Geometry, FIntPoint Size, FVector2D ScreenPosition)
{
    const FVector2D Extent = Geometry.GetLocalSize();
    if (Extent.X <= 0 || Extent.Y <= 0 || Size.X <= 0 || Size.Y <= 0)
    {
        return {};
    }
    const FVector2D Local = Geometry.AbsoluteToLocal(ScreenPosition);
    return FIntPoint(FMath::FloorToInt(Local.X * Size.X / Extent.X), FMath::FloorToInt(Local.Y * Size.Y / Extent.Y));
}

void ReleaseIfIdle(FSlateApplication& App)
{
    if (App.GetPressedMouseButtons().IsEmpty() && !App.HasAnyMouseCaptor())
    {
        App.GetPlatformApplication()->SetCapture(nullptr);
    }
}
}

FLevelAnchorViewportInput::FLevelAnchorViewportInput(TSharedRef<FUICommandList> InActions, TArray<TSharedPtr<FUICommandInfo>> InCommands)
    : Actions(InActions), Commands(MoveTemp(InCommands))
{}

TOptional<FLevelAnchorViewportInput::FScenePoint> FLevelAnchorViewportInput::HitView(const FWidgetPath& Path, FVector2D ScreenPosition)
{
    if (!Path.IsValid() || !LevelAnchor::CanEdit())
    {
        return {};
    }
    const auto* Module = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
    const auto Editor = Module ? Module->GetFirstLevelEditor() : nullptr;
    if (Editor)
    {
        for (const auto& Viewport : Editor->GetViewports())
        {
            if (!Viewport || Viewport->GetViewportWidget().Pin() != Path.GetLastWidget() || Viewport->IsPlayInEditorViewportActive())
            {
                continue;
            }
            const FViewport* Scene = Viewport->GetLevelViewportClient().Viewport;
            if (!Scene)
            {
                continue;
            }
            const FIntPoint Size = Scene->GetSizeXY();
            const auto Pixel = ScenePixel(Path.Widgets.Last().Geometry, Size, ScreenPosition);
            if (Pixel.IsSet() && FIntRect(FIntPoint::ZeroValue, Size).Contains(*Pixel))
            {
                return FScenePoint{Viewport, *Pixel};
            }
        }
    }
    return {};
}

void FLevelAnchorViewportInput::PlaceAtCursor()
{
    auto Point = DispatchPoint;
    if (!Point.IsSet())
    {
        auto& App = FSlateApplication::Get();
        const FVector2D Position = App.GetCursorPos();
        Point = HitView(App.LocateWindowUnderMouse(Position, App.GetInteractiveTopLevelWindows()), Position);
    }
    if (Point.IsSet())
    {
        if (const auto Viewport = Point->Viewport.Pin())
        {
            LevelAnchor::PickAt(Viewport->GetLevelViewportClient(), Point->Pixel);
        }
    }
}

void FLevelAnchorViewportInput::Tick(float, FSlateApplication& App, TSharedRef<ICursor>)
{
    if (LevelAnchor::Dragging() && (!App.IsActive() || !LevelAnchor::CanEdit()))
    {
        LevelAnchor::EndGrab(true);
    }
    if (MarkerPress.IsSet())
    {
        const auto Viewport = MarkerPress->Viewport.Pin();
        if (!App.IsActive() || !Viewport || Viewport->IsPlayInEditorViewportActive() || !LevelAnchor::CanEdit()
            || !App.GetPressedMouseButtons().Contains(EKeys::LeftMouseButton))
        {
            MarkerPress.Reset();
            ReleaseIfIdle(App);
        }
    }
    if (Pending.IsSet() && (!App.IsActive() || !Pending->Point.Viewport.IsValid() || !App.GetPressedMouseButtons().Contains(Pending->Button)))
    {
        Pending.Reset();
    }
}

bool FLevelAnchorViewportInput::HandleKeyDownEvent(FSlateApplication& App, const FKeyEvent& Event)
{
    if (Event.GetKey() == EKeys::Escape && LevelAnchor::Dragging())
    {
        LevelAnchor::EndGrab(true);
        return true;
    }
    return false;
}

bool FLevelAnchorViewportInput::HandleMouseButtonDownEvent(FSlateApplication& App, const FPointerEvent& Event)
{
    if (MarkerPress.IsSet())
    {
        return OwnsMarkerPress(Event) && Event.GetEffectingButton() == EKeys::LeftMouseButton;
    }
    if (Pending.IsSet())
    {
        if (Event.GetEffectingButton() != Pending->Button)
        {
            StartDrag(App);
            return false;
        }
        Pending.Reset();
    }
    if (Event.IsTouchEvent() || Event.GetPressedButtons().Num() > 1 || App.HasAnyMouseCaptor() || App.IsDragDropping())
    {
        return false;
    }

    const FInputChord Chord = MouseChord(Event);
    const auto* Command = Commands.FindByPredicate([&Chord](const auto& Candidate) { return Candidate->HasActiveChord(Chord); });
    const bool bPlainLeft = Chord == FInputChord(EKeys::LeftMouseButton);
    if (!Command && !bPlainLeft)
    {
        return false;
    }
    const FVector2D Position = Event.GetScreenSpacePosition();
    const FWidgetPath Path = App.LocateWindowUnderMouse(Position, App.GetInteractiveTopLevelWindows(), false, Event.GetUserIndex());
    const auto Point = HitView(Path, Position);
    if (!Point.IsSet())
    {
        return false;
    }
    auto& Client = Point->Viewport.Pin()->GetLevelViewportClient();
    if (!Command)
    {
        if (LevelAnchor::IsPicked())
        {
            HHitProxy* Handle = Client.Viewport->GetHitProxy(Point->Pixel.X, Point->Pixel.Y);
            if (Handle && Handle->IsA(HWidgetAxis::StaticGetType()))
            {
                return false;
            }
        }
        if (!LevelAnchor::GrabGizmo(Client, Point->Pixel))
        {
            return false;
        }
        MarkerPress.Emplace(FMarkerPress{Point->Viewport, Event.GetUserIndex(), Event.GetPointerIndex()});
        return true;
    }
    HHitProxy* Proxy = Client.Viewport->GetHitProxy(Point->Pixel.X, Point->Pixel.Y);
    if (Proxy && (Proxy->IsA(HWidgetAxis::StaticGetType()) || Proxy->Priority == HPP_UI || (Client.IsOrtho() && Proxy->OrthoPriority == HPP_UI)))
    {
        return false;
    }

    Pending.Emplace(FPendingClick{Point.GetValue(), FWeakWidgetPath(Path), Position, Event.GetModifierKeys(), Event.GetEffectingButton(),
        Event.GetUserIndex(), Event.GetPointerIndex(), *Command});
    return true;
}

bool FLevelAnchorViewportInput::HandleMouseButtonDoubleClickEvent(FSlateApplication& App, const FPointerEvent& Event)
{
    return HandleMouseButtonDownEvent(App, Event);
}

void FLevelAnchorViewportInput::StartDrag(FSlateApplication& App)
{
    const FPendingClick Click = MoveTemp(Pending.GetValue());
    Pending.Reset();
    const TSet<FKey> Buttons{Click.Button};
    const FPointerEvent Down(Click.User, Click.Pointer, Click.Start, Click.Start, Buttons, Click.Button, 0.f, Click.Modifiers);
    const FWidgetPath Path = Click.Path.ToWidgetPath(FWeakWidgetPath::EInterruptedPathHandling::ReturnInvalid, &Down);
    if (Path.IsValid() && LevelAnchor::CanEdit())
    {
        App.RoutePointerDownEvent(Path, Down);
    }
}

bool FLevelAnchorViewportInput::HandleMouseMoveEvent(FSlateApplication& App, const FPointerEvent& Event)
{
    if (OwnsMarkerPress(Event))
    {
        return true;
    }
    if (Pending.IsSet() && Event.GetUserIndex() == Pending->User && Event.GetPointerIndex() == Pending->Pointer
        && FVector2D::DistSquared(Pending->Start, Event.GetScreenSpacePosition()) >= App.GetDragTriggerDistanceSquared())
    {
        StartDrag(App);
    }
    return false;
}

bool FLevelAnchorViewportInput::OwnsMarkerPress(const FPointerEvent& Event) const
{
    return MarkerPress.IsSet() && MarkerPress->User == Event.GetUserIndex() && MarkerPress->Pointer == Event.GetPointerIndex();
}

bool FLevelAnchorViewportInput::HandleMouseButtonUpEvent(FSlateApplication& App, const FPointerEvent& Event)
{
    if (OwnsMarkerPress(Event) && Event.GetEffectingButton() == EKeys::LeftMouseButton)
    {
        MarkerPress.Reset();
        ReleaseIfIdle(App);
        return true;
    }
    if (!Pending.IsSet() || Event.GetEffectingButton() != Pending->Button || Event.GetUserIndex() != Pending->User || Event.GetPointerIndex() != Pending->Pointer)
    {
        return false;
    }
    const FPendingClick Click = MoveTemp(Pending.GetValue());
    Pending.Reset();
    ReleaseIfIdle(App);
    const FVector2D Position = Event.GetScreenSpacePosition();
    if (FVector2D::DistSquared(Click.Start, Position) < App.GetDragTriggerDistanceSquared() && Click.Command->HasActiveChord(MouseChord(Event)))
    {
        const auto UnderPointer = HitView(App.LocateWindowUnderMouse(Position, App.GetInteractiveTopLevelWindows(), false, Event.GetUserIndex()), Position);
        if (UnderPointer.IsSet() && UnderPointer->Viewport == Click.Point.Viewport)
        {
            DispatchPoint = Click.Point;
            Actions->TryExecuteAction(Click.Command.ToSharedRef());
            DispatchPoint.Reset();
        }
    }
    return true;
}
