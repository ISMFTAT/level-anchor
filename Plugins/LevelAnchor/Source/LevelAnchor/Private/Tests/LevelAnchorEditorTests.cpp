#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Input/Events.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBox.h"
#include "GameFramework/Actor.h"
#include "LevelAnchorOperations.h"
#include "LevelEditor.h"
#include "LevelEditorContextMenu.h"
#include "ILevelEditor.h"
#include "LevelEditorViewport.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Tests/AutomationEditorCommon.h"
#include "SceneView.h"
#include "Selection.h"
#include "Slate/SceneViewport.h"
#include "SLevelViewport.h"
#include "ToolMenus.h"
#include "UObject/Package.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace
{
UStaticMeshComponent* AddTestModel(UWorld* World, UStaticMesh* Cube, const FVector& Location,
    const FVector& ComponentOffset, const FVector& Scale, double Yaw)
{
    AActor* Actor = World->SpawnActor<AActor>();
    USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"), RF_Transactional);
    Actor->AddInstanceComponent(Root);
    Actor->SetRootComponent(Root);
    Root->RegisterComponent();
    Actor->SetActorTransform(FTransform(FRotator(0, Yaw, 0), Location, Scale));
    Actor->SetPivotOffset(FVector(17, -23, 41));
    UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor, TEXT("Model"), RF_Transactional);
    Actor->AddInstanceComponent(Mesh);
    Mesh->SetupAttachment(Root);
    Mesh->SetRelativeLocation(ComponentOffset);
    Mesh->SetStaticMesh(Cube);
    Mesh->RegisterComponent();
    return Mesh;
}

void SelectModels(AActor* First, AActor* Second = nullptr)
{
    GEditor->SelectNone(false, true, false);
    GEditor->SelectActor(First, true, false);
    if (Second) { GEditor->SelectActor(Second, true, false); }
    GEditor->NoteSelectionChange();
}

TOptional<FUIAction> ClickAction(ELevelEditorMenuContext ContextType, const FVector& Point)
{
    FToolMenuContext Context;
    auto& LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
    const FName MenuName = FLevelEditorContextMenu::InitMenuContext(Context, LevelEditor.GetLevelEditorInstance(), ContextType);
    Context.FindContext<ULevelEditorContextMenuContext>()->CursorWorldLocation = Point;
    auto Widget = UToolMenus::Get()->GenerateWidget(MenuName, Context);
    if (Widget->GetType() == FName("SMultiBoxWidget"))
    {
        for (const auto& Block : StaticCastSharedRef<SMultiBoxWidget>(Widget)->GetMultiBox()->GetBlocks())
        {
            if (Block->GetExtensionHook() == FName("LevelAnchor.SetAtClick")) { return Block->GetDirectActions(); }
        }
    }
    return {};
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAnchorEditorTest, "LevelAnchor.Editor.CommandsAndGeometry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelAnchorEditorTest::RunTest(const FString&)
{
    UWorld* Current = GEditor->GetEditorWorldContext().World();
    if (Current && Current->GetOutermost()->IsDirty())
    {
        AddError(TEXT("The current map has unsaved edits. Run this test in a fresh editor process."));
        return false;
    }
    UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Transient test world"), World) || !TestNotNull(TEXT("Test mesh"), Cube))
    {
        return false;
    }
    auto& Bindings = FInputBindingManager::Get();
    const auto Move = Bindings.FindCommandInContext("LevelAnchor", FName("MoveModelsToAnchor"));
    const auto Capture = Bindings.FindCommandInContext("LevelAnchor", FName("MoveAnchorToModelCenter"));
    auto Commands = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").GetGlobalLevelEditorActions();
    const auto Panel = FGlobalTabmanager::Get()->TryInvokeTab(FTabId("LevelAnchor"));
    if (!TestTrue(TEXT("Dockable panel opens"), Panel.IsValid())
        || !TestTrue(TEXT("Move is registered in keyboard shortcuts"), Move.IsValid())
        || !TestTrue(TEXT("Capture is registered in keyboard shortcuts"), Capture.IsValid()))
    {
        return false;
    }
    const auto CheckVector = [this](const TCHAR* Label, const FVector& Actual, const FVector& Expected)
    {
        return TestTrue(FString::Printf(TEXT("%s (actual %s, expected %s)"), Label, *Actual.ToString(),
            *Expected.ToString()), Actual.Equals(Expected, 0.001));
    };
    CheckVector(TEXT("New map anchor"), LevelAnchor::GetAnchor(), FVector::ZeroVector);
    TestFalse(TEXT("Move disabled with empty selection"), Commands->CanExecuteAction(Move.ToSharedRef()));
    TestFalse(TEXT("Capture disabled with empty selection"), Commands->CanExecuteAction(Capture.ToSharedRef()));

    auto* FirstMesh = AddTestModel(World, Cube, FVector(120, -80, 45), FVector(30, 18, -12), FVector(2, 3, 1), 90);
    auto* SecondMesh = AddTestModel(World, Cube, FVector(530, 190, -70), FVector(-25, 40, 10), FVector(1, 2, 3), -30);
    AActor* First = FirstMesh->GetOwner();
    AActor* Second = SecondMesh->GetOwner();
    const FVector FirstStart = First->GetActorLocation();
    const FVector SecondStart = Second->GetActorLocation();
    const FTransform InitialShape = First->GetActorTransform();
    const FVector FirstCenter = FirstMesh->Bounds.Origin;
    TestFalse(TEXT("Fixture has off-center geometry"), FirstStart.Equals(FirstCenter));
    SelectModels(First);
    const FVector ClickPoint(84, 52, -13);
    const auto Click = ClickAction(ELevelEditorMenuContext::Viewport, ClickPoint);
    TestTrue(TEXT("Viewport context action sets anchor"), Click.IsSet() && Click->Execute());
    CheckVector(TEXT("Viewport context action preserves picked world point"), LevelAnchor::GetAnchor(), ClickPoint);
    TestFalse(TEXT("Outliner does not expose viewport click action"),
        ClickAction(ELevelEditorMenuContext::SceneOutliner, ClickPoint).IsSet());
    First->SetLockLocation(true);
    TestFalse(TEXT("Locked model cannot be moved"), Commands->CanExecuteAction(Move.ToSharedRef()));
    TestTrue(TEXT("Locked model can supply center"), Commands->CanExecuteAction(Capture.ToSharedRef()));
    First->SetLockLocation(false);

    const auto PressShortcut = [&Commands](const TSharedPtr<FUICommandInfo>& Command)
    {
        const FInputChord& Chord = Command->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
        if (!Chord.IsValidChord())
        {
            return Commands->TryExecuteAction(Command.ToSharedRef());
        }
        const FModifierKeysState Modifiers(Chord.bShift, false, Chord.bCtrl, false, Chord.bAlt, false,
                                          Chord.bCmd, false, false);
        return Commands->ProcessCommandBindings(Chord.Key, Modifiers, false);
    };
    TestTrue(TEXT("Capture selected mesh using its shortcut"), PressShortcut(Capture));
    CheckVector(TEXT("Single mesh center ignores actor origin and pivot"), LevelAnchor::GetAnchor(), FirstCenter);
    CheckVector(TEXT("Capture leaves the mesh in place"), First->GetActorLocation(), FirstStart);
    const FVector Target(-260, 315, 88);
    LevelAnchor::SetAnchor(Target);
    TestTrue(TEXT("Undo anchor coordinate edit"), GEditor->UndoTransaction());
    CheckVector(TEXT("Undo restores anchor"), LevelAnchor::GetAnchor(), FirstCenter);
    TestTrue(TEXT("Redo anchor coordinate edit"), GEditor->RedoTransaction());
    CheckVector(TEXT("Redo restores target"), LevelAnchor::GetAnchor(), Target);
    TestTrue(TEXT("Move single mesh using its shortcut"), PressShortcut(Move));
    CheckVector(TEXT("Single mesh center aligned"), FirstMesh->Bounds.Origin, Target);
    CheckVector(TEXT("Other model unchanged"), Second->GetActorLocation(), SecondStart);
    CheckVector(TEXT("Single mesh scale preserved"), First->GetActorScale3D(), InitialShape.GetScale3D());
    TestTrue(TEXT("Single mesh rotation preserved"), First->GetActorQuat().Equals(InitialShape.GetRotation()));
    TestTrue(TEXT("Undo single model move"), GEditor->UndoTransaction());
    CheckVector(TEXT("Undo restores actor location"), First->GetActorLocation(), FirstStart);
    TestTrue(TEXT("Redo single model move"), GEditor->RedoTransaction());
    CheckVector(TEXT("Redo restores aligned mesh"), FirstMesh->Bounds.Origin, Target);

    const auto PairCenter = [FirstMesh, SecondMesh]()
    {
        return (FirstMesh->Bounds.GetBox() + SecondMesh->Bounds.GetBox()).GetCenter();
    };
    SelectModels(First, Second);
    const FVector Combined = PairCenter();
    TestFalse(TEXT("Union center differs from mean of model centers"),
        Combined.Equals((FirstMesh->Bounds.Origin + SecondMesh->Bounds.Origin) * 0.5));
    TestTrue(TEXT("Capture two unequal and rotated meshes"), Commands->TryExecuteAction(Capture.ToSharedRef()));
    CheckVector(TEXT("Multiple selection uses total world bounds"), LevelAnchor::GetAnchor(), Combined);
    const FVector Separation = Second->GetActorLocation() - First->GetActorLocation();
    LevelAnchor::ResetAnchor();
    CheckVector(TEXT("Reset restores origin"), LevelAnchor::GetAnchor(), FVector::ZeroVector);
    TestTrue(TEXT("Move selection to origin"), Commands->TryExecuteAction(Move.ToSharedRef()));
    CheckVector(TEXT("Entire selection centered"), PairCenter(), FVector::ZeroVector);
    CheckVector(TEXT("Relative spacing preserved"), Second->GetActorLocation() - First->GetActorLocation(), Separation);
    TestTrue(TEXT("Group move is one undo"), GEditor->UndoTransaction());
    CheckVector(TEXT("One undo restores both meshes"), PairCenter(), Combined);

    TestTrue(TEXT("Attach second model to first"), Second->AttachToActor(First, FAttachmentTransformRules::KeepWorldTransform));
    const FVector BeforeParent = First->GetActorLocation();
    const FVector BeforeChild = Second->GetActorLocation();
    const FVector RequiredDelta = Target - PairCenter();
    SelectModels(First, Second);
    LevelAnchor::SetAnchor(Target);
    TestTrue(TEXT("Move attached parent and child"), Commands->TryExecuteAction(Move.ToSharedRef()));
    CheckVector(TEXT("Parent receives one translation"), First->GetActorLocation(), BeforeParent + RequiredDelta);
    CheckVector(TEXT("Child receives one translation"), Second->GetActorLocation(), BeforeChild + RequiredDelta);
    TestTrue(TEXT("Attachment retained"), Second->GetAttachParentActor() == First);
    CheckVector(TEXT("Attached group aligned to target"), PairCenter(), Target);

    FAutomationEditorCommonUtils::CreateNewMap();
    CheckVector(TEXT("Switch to another map resets the anchor"), LevelAnchor::GetAnchor(), FVector::ZeroVector);
    TestFalse(TEXT("Selection from previous world cleared"), Commands->CanExecuteAction(Move.ToSharedRef()));
    Panel->RequestCloseTab();
    return true;
}

namespace
{
class FAnchorInputProbe final : public IInputProcessor
{
public:
    int32 Down = 0, Up = 0;
    void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}
    bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent&) override { ++Down; return true; }
    bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent&) override { ++Up; return true; }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAnchorViewportTest, "LevelAnchor.Editor.ViewportMouseRouting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelAnchorViewportTest::RunTest(const FString&)
{
    UWorld* Current = GEditor->GetEditorWorldContext().World();
    if (Current && Current->GetOutermost()->IsDirty())
    {
        AddError(TEXT("Run this test in a fresh editor without unsaved map edits."));
        return false;
    }
    UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
    auto& Module = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
    auto Editor = Module.GetFirstLevelEditor();
    auto LevelViewport = Editor ? Editor->GetActiveViewportInterface() : nullptr;
    if (!TestTrue(TEXT("Visible level viewport available"), LevelViewport.IsValid())) { return false; }
    auto Scene = LevelViewport->GetSceneViewport();
    auto Widget = LevelViewport->GetViewportWidget().Pin();
    if (!TestTrue(TEXT("Level viewport has a painted Slate widget"), Widget.IsValid())) { return false; }
    FSlateApplication& Slate = FSlateApplication::Get();
    auto Window = Slate.FindWidgetWindow(Widget.ToSharedRef());
    if (!TestTrue(TEXT("Scene viewport in a Slate window"), Scene.IsValid() && Window.IsValid())) { return false; }
    auto& Client = LevelViewport->GetLevelViewportClient();
    const auto OriginalType = Client.GetViewportType();
    const FVector OriginalLocation = Client.GetViewLocation();
    const FRotator OriginalRotation = Client.GetViewRotation();
    const float OriginalZoom = Client.GetOrthoZoom();
    const auto Probe = MakeShared<FAnchorInputProbe>();
    Slate.RegisterInputPreProcessor(Probe);
    ON_SCOPE_EXIT
    {
        Slate.UnregisterInputPreProcessor(Probe);
        Client.SetViewportType(OriginalType);
        Client.SetViewLocation(OriginalLocation);
        Client.SetViewRotation(OriginalRotation);
        Client.SetOrthoZoom(OriginalZoom);
        FAutomationEditorCommonUtils::CreateNewMap();
    };

    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Model fixture"), Cube)) { return false; }
    auto* Front = AddTestModel(World, Cube, FVector::ZeroVector, FVector::ZeroVector, FVector(1, 2, 2), 0);
    Front->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    auto* Back = AddTestModel(World, Cube, FVector(200, 0, 0), FVector::ZeroVector, FVector(1, 2, 2), 0);
    Back->SetCollisionProfileName(TEXT("BlockAll"));
    auto* Active = AddTestModel(World, Cube, FVector(100, 450, -30), FVector::ZeroVector, FVector::OneVector, 0);
    AActor* Selected = Active->GetOwner();
    SelectModels(Selected);
    Client.SetViewportType(LVT_Perspective);
    Client.SetViewLocation(FVector(-1000, 0, 0));
    Client.SetViewRotation(FRotator::ZeroRotator);
    const auto Paint = [&]()
    {
        Client.Invalidate();
        Scene->InvalidateHitProxy();
        Scene->Draw();
        Slate.Tick(ESlateTickType::Widgets);
    };
    Paint();
    const FIntPoint Size = Scene->GetSizeXY();
    if (!TestTrue(TEXT("Actual rendered viewport size"), Size.X > 100 && Size.Y > 100)) { return false; }
    const FIntPoint Center(Size.X / 2, Size.Y / 2);
    const FIntPoint Empty(Size.X * 3 / 4, Size.Y * 3 / 4);
    const auto Click = [&](FIntPoint Pixel, FKey Button, bool bCtrl, bool bAlt, bool bExpectIntercept)
    {
        const FGeometry& Geometry = Widget->GetCachedGeometry();
        const FVector2D LocalSize = Geometry.GetLocalSize();
        const FVector2D Pos = Geometry.LocalToAbsolute(FVector2D(
            (Pixel.X + .5) * LocalSize.X / Size.X, (Pixel.Y + .5) * LocalSize.Y / Size.Y));
        const FModifierKeysState Modifiers(false, false, bCtrl, false, bAlt, false, false, false, false);
        const TSet<FKey> Pressed{Button};
        const TSet<FKey> Released;
        const int32 DownBefore = Probe->Down, UpBefore = Probe->Up;
        const FWidgetPath Path = Slate.LocateWindowUnderMouse(Pos, Slate.GetInteractiveTopLevelWindows());
        const FString Leaf = Path.IsValid() ? Path.GetLastWidget()->GetTypeAsString() : TEXT("<no widget>");
        Slate.ProcessMouseButtonDownEvent(Window->GetNativeWindow(), FPointerEvent(0, Pos, Pos, Pressed, Button, 0, Modifiers));
        Slate.ProcessMouseButtonUpEvent(FPointerEvent(0, Pos, Pos, Released, Button, 0, Modifiers));
        const FString Gesture = FString::Printf(TEXT("Ctrl=%d Alt=%d %s at %d,%d over %s"),
            bCtrl, bAlt, *Button.ToString(), Pixel.X, Pixel.Y, *Leaf);
        TestEqual(*FString::Printf(TEXT("Down reached next preprocessor [%s]"), *Gesture), Probe->Down - DownBefore, bExpectIntercept ? 0 : 1);
        TestEqual(*FString::Printf(TEXT("Up reached next preprocessor [%s]"), *Gesture), Probe->Up - UpBefore, bExpectIntercept ? 0 : 1);
    };
    const auto CheckProjection = [&](FIntPoint Pixel)
    {
        FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Scene.Get(), World->Scene, Client.EngineShowFlags));
        FSceneView* View = Client.CalcSceneView(&Family);
        FVector2D Screen = FVector2D::ZeroVector;
        const bool bProjected = View && View->WorldToPixel(LevelAnchor::GetAnchor(), Screen);
        TestTrue(FString::Printf(TEXT("Anchor projects to clicked pixel %s, got %s"), *Pixel.ToString(), *Screen.ToString()),
            bProjected && FVector2D::Distance(Screen, FVector2D(Pixel)) < 3);
    };
    const auto CheckSelection = [&]()
    {
        TestTrue(TEXT("Original model remains the sole selection"),
            GEditor->GetSelectedActorCount() == 1 && Selected->IsSelected());
    };

    LevelAnchor::SetAnchor(FVector(700, 90, -120));
    Click(Center, EKeys::LeftMouseButton, true, false, true);
    TestTrue(FString::Printf(TEXT("Visible front face wins over collidable rear mesh: %s"), *LevelAnchor::GetAnchor().ToString()),
        FMath::IsNearlyEqual(LevelAnchor::GetAnchor().X, -50., .1));
    CheckProjection(Center);
    CheckSelection();
    const FVector AnchorBeforeBlank(145, 80, 75);
    LevelAnchor::SetAnchor(AnchorBeforeBlank);
    Click(Empty, EKeys::LeftMouseButton, true, false, true);
    TestTrue(TEXT("Perspective empty pixel retains view depth"), FMath::IsNearlyEqual(LevelAnchor::GetAnchor().X, AnchorBeforeBlank.X, .01));
    CheckProjection(Empty);

    const FVector OriginalAnchor(100, 450, 150);
    LevelAnchor::SetAnchor(OriginalAnchor);
    Click(Center, EKeys::LeftMouseButton, true, true, true);
    TestTrue(TEXT("Ctrl Alt left uses the existing anchor and original selection"), Active->Bounds.Origin.Equals(OriginalAnchor, .01));
    TestTrue(TEXT("Clicked foreground mesh stays in place"), Front->Bounds.Origin.Equals(FVector::ZeroVector));
    CheckSelection();
    LevelAnchor::SetAnchor(FVector(300, -600, 150));
    Click(Center, EKeys::RightMouseButton, true, true, true);
    TestTrue(TEXT("Ctrl Alt right captures original selection center"), LevelAnchor::GetAnchor().Equals(Active->Bounds.Origin, .01));
    TestFalse(TEXT("Anchor right-click does not open native context menu"), Slate.AnyMenusVisible());
    CheckSelection();
    Click(Center, EKeys::LeftMouseButton, false, false, false);

    Client.SetViewportType(LVT_OrthoXY);
    Client.SetViewLocation(FVector::ZeroVector);
    Client.SetOrthoZoom(18000);
    Paint();
    Click(Center, EKeys::LeftMouseButton, true, false, true);
    TestTrue(TEXT("Orthographic click hits visible top face"), FMath::IsNearlyEqual(LevelAnchor::GetAnchor().Z, 100., .1));
    CheckProjection(Center);
    LevelAnchor::SetAnchor(AnchorBeforeBlank);
    Click(Empty, EKeys::LeftMouseButton, true, false, true);
    TestTrue(TEXT("Orthographic empty click preserves Z"), FMath::IsNearlyEqual(LevelAnchor::GetAnchor().Z, AnchorBeforeBlank.Z, .01));
    CheckProjection(Empty);

    auto Preview = SNew(SViewport);
    LevelViewport->AddOverlayWidget(Preview);
    Slate.Tick(ESlateTickType::Widgets);
    const FVector BeforePreview = LevelAnchor::GetAnchor();
    Click(Center, EKeys::LeftMouseButton, true, false, false);
    TestTrue(TEXT("Unrelated embedded preview viewport leaves anchor unchanged"), BeforePreview.Equals(LevelAnchor::GetAnchor()));
    LevelViewport->RemoveOverlayWidget(Preview);
    return true;
}
#endif
