#include "LevelAnchorGizmo.h"
#include "LevelAnchorColor.h"
#include "LevelAnchorOperations.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "ComponentVisualizerManager.h"
#include "EdMode.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorModeManager.h"
#include "EditorModeRegistry.h"
#include "Engine/World.h"
#include "LevelEditorViewport.h"
#include "SceneView.h"
#include "Selection.h"
#include "UnrealClient.h"
#include "UnrealEdGlobals.h"
#include "UnrealWidget.h"

namespace
{
    const FEditorModeID AnchorModeID(TEXT("EM_LevelAnchor"));
    constexpr double MarkerRadius = 7.0;
    TWeakObjectPtr<UWorld> SelectedWorld;
    TOptional<UE::Widget::EWidgetMode> PreviousWidgetMode;
    FDelegateHandle ModeChangeHandle;
    FDelegateHandle WidgetChangeHandle;
    FDelegateHandle SelectionChangeHandle;

    struct FAnchorTracking
    {
        FEditorViewportClient* Client;
        FVector Position;
        bool bCancelled = false;
    };
    TOptional<FAnchorTracking> AnchorTracking;

    void RedrawAnchor(bool bHitDirty)
    {
        if (GEditor)
        {
            GEditor->RedrawLevelEditingViewports(bHitDirty);
        }
    }

    bool ProjectAnchor(const FSceneView& View, const FVector& Position, FVector2D& Center)
    {
        const FVector4 Clip = View.WorldToScreen(Position);
        return Clip.W > 0 && Clip.Z >= 0 && Clip.Z <= Clip.W
            && FMath::Abs(Clip.X) <= Clip.W && FMath::Abs(Clip.Y) <= Clip.W && View.ScreenToPixel(Clip, Center);
    }

    class FLevelAnchorEdMode final : public FEdMode
    {
    public:
        virtual bool IsCompatibleWith(FEditorModeID) const override { return true; }
        virtual bool UsesToolkits() const override { return false; }
        virtual bool UsesTransformWidget() const override { return true; }
        virtual bool UsesTransformWidget(UE::Widget::EWidgetMode Mode) const override { return Mode == UE::Widget::WM_Translate; }
        virtual bool ShouldDrawWidget() const override { return true; }
        virtual EAxisList::Type GetWidgetAxisToDraw(UE::Widget::EWidgetMode) const override { return EAxisList::All; }
        virtual FVector GetWidgetLocation() const override { return LevelAnchor::GetAnchor(); }
        virtual bool GetCustomDrawingCoordinateSystem(FMatrix& Matrix, void*) override { Matrix = FMatrix::Identity; return true; }

        virtual bool StartTracking(FEditorViewportClient* Client, FViewport* Viewport) override
        {
            if (!LevelAnchor::IsPicked() || Client->GetWorld() != SelectedWorld.Get()
                || Client->GetCurrentWidgetAxis() == EAxisList::None || !Viewport->KeyState(EKeys::LeftMouseButton))
            {
                return false;
            }
            if (!AnchorTracking.IsSet())
            {
                AnchorTracking.Emplace(FAnchorTracking{Client, LevelAnchor::GetAnchor()});
            }
            return AnchorTracking->Client == Client;
        }

        virtual bool InputDelta(FEditorViewportClient* Client, FViewport*, FVector& Delta, FRotator&, FVector&) override
        {
            if (!AnchorTracking.IsSet() || AnchorTracking->Client != Client)
            {
                return false;
            }
            if (!AnchorTracking->bCancelled && !Delta.ContainsNaN() && !Delta.IsZero())
            {
                AnchorTracking->Position += Delta;
                RedrawAnchor(false);
            }

            Delta = FVector::ZeroVector;
            return true;
        }

        virtual bool EndTracking(FEditorViewportClient* Client, FViewport*) override
        {
            if (!AnchorTracking.IsSet() || AnchorTracking->Client != Client)
            {
                return false;
            }
            const FAnchorTracking Completed = *AnchorTracking;
            AnchorTracking.Reset();
            if (!Completed.bCancelled && LevelAnchor::IsPicked())
            {
                LevelAnchor::SetAnchor(Completed.Position);
            }
            RedrawAnchor(true);
            return true;
        }

        virtual bool LostFocus(FEditorViewportClient* Client, FViewport* Viewport) override
        {
            if (AnchorTracking.IsSet() && AnchorTracking->Client == Client)
            {
                LevelAnchor::EndGrab(true);
            }
            return FEdMode::LostFocus(Client, Viewport);
        }

        virtual bool HandleClick(FEditorViewportClient*, HHitProxy* Proxy, const FViewportClick&) override
        {
            return Proxy && Proxy->IsA(HWidgetAxis::StaticGetType());
        }
    };

    void SelectAnchor(FLevelEditorViewportClient& Client)
    {
        if (LevelAnchor::IsPicked())
        {
            return;
        }

        if (GUnrealEd && GUnrealEd->ComponentVisManager.IsActive())
        {
            GUnrealEd->ComponentVisManager.ClearActiveComponentVis();
        }

        FEditorModeTools& Tools = GLevelEditorModeTools();
        SelectedWorld = Client.GetWorld();
        PreviousWidgetMode = Tools.GetWidgetMode();
        Tools.ActivateMode(AnchorModeID);
        Tools.SetWidgetMode(UE::Widget::WM_Translate);

        ModeChangeHandle = Tools.OnEditorModeIDChanged().AddLambda([](const FEditorModeID& ID, bool bEntering)
        {
            if ((ID == AnchorModeID && !bEntering) || (ID != AnchorModeID && bEntering))
            {
                LevelAnchor::DeselectAnchor();
            }
        });
        WidgetChangeHandle = Tools.OnWidgetModeChanged().AddLambda([](UE::Widget::EWidgetMode Mode)
        {
            if (Mode != UE::Widget::WM_Translate)
            {
                PreviousWidgetMode = Mode;
                LevelAnchor::DeselectAnchor();
            }
        });
        TArray<TWeakObjectPtr<UObject>> ModelSelection;
        GEditor->GetSelectedActors()->GetSelectedObjects(ModelSelection);
        SelectionChangeHandle = USelection::SelectionChangedEvent.AddLambda([ModelSelection = MoveTemp(ModelSelection)](UObject* Selection)
        {
            if (GEditor && Selection == GEditor->GetSelectedActors())
            {
                USelection* CurrentModels = GEditor->GetSelectedActors();
                if (ModelSelection.Num() != CurrentModels->Num() || ModelSelection.ContainsByPredicate([CurrentModels](const auto& Model)
                    { return !Model.IsValid() || !CurrentModels->IsSelected(Model.Get()); }))
                {
                    LevelAnchor::DeselectAnchor();
                }
            }
        });
        RedrawAnchor(true);
    }
}

namespace LevelAnchor
{
    void RegisterGizmoMode()
    {
        FEditorModeRegistry::Get().RegisterMode<FLevelAnchorEdMode>(AnchorModeID, NSLOCTEXT("LevelAnchor", "PanelTitle", "Level Anchor"));
    }

    void UnregisterGizmoMode()
    {
        DeselectAnchor();
        FEditorModeRegistry::Get().UnregisterMode(AnchorModeID);
    }

    void DrawGizmo(FCanvas& Canvas, const FSceneView& View, const FVector& Position, float DisplayScale)
    {
        FVector2D Pixel;
        if (!ProjectAnchor(View, Position, Pixel))
        {
            return;
        }
        const FVector2D Center(FMath::RoundToDouble(Pixel.X), FMath::RoundToDouble(Pixel.Y));
        const double CanvasScale = Canvas.GetDPIScale();
        const FLinearColor Marker = GetMarkerColor();
        const auto Line = [&Canvas, Center, CanvasScale, Marker](const FVector2D& A, const FVector2D& B)
        {
            FCanvasLineItem Item((Center + A) / CanvasScale, (Center + B) / CanvasScale);
            Item.SetColor(Marker);
            Item.LineThickness = 2;
            Canvas.DrawItem(Item);
        };
        const FVector2D X(MarkerRadius * DisplayScale, 0), Y(0, MarkerRadius * DisplayScale);
        Line(-X, -Y);
        Line(-Y, X);
        Line(X, Y);
        Line(Y, -X);
        Line(FVector2D(-2 * DisplayScale, 0), FVector2D(2 * DisplayScale, 0));
    }

    bool IsPicked()
    {
        return SelectedWorld.IsValid() && CanEdit() && GEditor->GetEditorWorldContext().World() == SelectedWorld.Get();
    }

    bool Dragging()
    {
        return AnchorTracking.IsSet() && !AnchorTracking->bCancelled;
    }

    void EndGrab(bool bCancel)
    {
        if (bCancel && Dragging())
        {
            AnchorTracking->bCancelled = true;
            RedrawAnchor(true);
        }
    }

    void DeselectAnchor()
    {
        if (!PreviousWidgetMode.IsSet())
        {
            return;
        }
        FEditorModeTools& Tools = GLevelEditorModeTools();
        Tools.OnEditorModeIDChanged().Remove(ModeChangeHandle);
        Tools.OnWidgetModeChanged().Remove(WidgetChangeHandle);
        USelection::SelectionChangedEvent.Remove(SelectionChangeHandle);
        Tools.SetWidgetMode(*PreviousWidgetMode);
        PreviousWidgetMode.Reset();
        SelectedWorld.Reset();
        AnchorTracking.Reset();
        Tools.DeactivateMode(AnchorModeID);
        RedrawAnchor(true);
    }

    bool GrabGizmo(FLevelEditorViewportClient& Client, FIntPoint Pixel)
    {
        if (!CanEdit() || !Client.Viewport || Client.IsInGameView() || Client.GetWorld() != GEditor->GetEditorWorldContext().World())
        {
            return false;
        }
        FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Client.Viewport, Client.GetScene(), Client.EngineShowFlags));
        const FSceneView* View = Client.CalcSceneView(&Family);
        FVector2D Center;
        if (View && View->UnscaledViewRect.Contains(Pixel) && ProjectAnchor(*View, GetAnchor(), Center)
            && FVector2D::Distance(FVector2D(Pixel), Center) <= (MarkerRadius + 2) * Client.GetDPIScale())
        {
            SelectAnchor(Client);
            return true;
        }
        DeselectAnchor();
        return false;
    }

    FVector PreviewPos(const UWorld* World, const FVector& SavedPos)
    {
        return World && Dragging() && SelectedWorld.Get() == World ? AnchorTracking->Position : SavedPos;
    }

    void DropWorld(const UWorld* World)
    {
        if (SelectedWorld.Get() == World)
        {
            DeselectAnchor();
        }
    }
}
