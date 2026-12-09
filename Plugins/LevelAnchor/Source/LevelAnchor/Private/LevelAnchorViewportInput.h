#pragma once

#include "Framework/Application/IInputProcessor.h"
#include "Framework/Commands/UICommandList.h"
#include "Input/Events.h"
#include "Layout/WidgetPath.h"

class SLevelViewport;

class FLevelAnchorViewportInput final : public IInputProcessor
{
public:
    FLevelAnchorViewportInput(TSharedRef<FUICommandList> InActions, TArray<TSharedPtr<FUICommandInfo>> InCommands);
    void PlaceAtCursor();
    virtual void Tick(float, FSlateApplication& App, TSharedRef<ICursor>) override;
    virtual bool HandleKeyDownEvent(FSlateApplication& App, const FKeyEvent& Event) override;
    virtual bool HandleMouseButtonDownEvent(FSlateApplication& App, const FPointerEvent& Event) override;
    virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& App, const FPointerEvent& Event) override;
    virtual bool HandleMouseButtonUpEvent(FSlateApplication& App, const FPointerEvent& Event) override;
    virtual bool HandleMouseMoveEvent(FSlateApplication& App, const FPointerEvent& Event) override;

private:
    using FUserIndex = decltype(DeclVal<const FPointerEvent&>().GetUserIndex());
    struct FScenePoint
    {
        TWeakPtr<SLevelViewport> Viewport;
        FIntPoint Pixel;
    };
    struct FPendingClick
    {
        FScenePoint Point;
        FWeakWidgetPath Path;
        FVector2D Start;
        FModifierKeysState Modifiers;
        FKey Button;
        FUserIndex User;
        uint32 Pointer;
        TSharedPtr<FUICommandInfo> Command;
    };
    struct FMarkerPress
    {
        TWeakPtr<SLevelViewport> Viewport;
        FUserIndex User;
        uint32 Pointer;
    };
    static TOptional<FScenePoint> HitView(const FWidgetPath& Path, FVector2D ScreenPosition);
    void StartDrag(FSlateApplication& App);
    bool OwnsMarkerPress(const FPointerEvent& Event) const;

    TSharedRef<FUICommandList> Actions;
    TArray<TSharedPtr<FUICommandInfo>> Commands;
    TOptional<FPendingClick> Pending;
    TOptional<FMarkerPress> MarkerPress;
    TOptional<FScenePoint> DispatchPoint;
};
