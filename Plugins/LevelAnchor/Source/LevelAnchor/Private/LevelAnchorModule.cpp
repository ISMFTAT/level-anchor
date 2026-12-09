#include "Modules/ModuleManager.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/Commands.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/Docking/TabManager.h"
#include "LevelAnchorOperations.h"
#include "LevelAnchorColor.h"
#include "LevelAnchorViewportInput.h"
#include "LevelEditor.h"
#include "LevelEditorMenuContext.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "LevelAnchor"

namespace
{
const FName PanelTabId(TEXT("LevelAnchor"));

class FLevelAnchorCommands : public TCommands<FLevelAnchorCommands>
{
public:
    FLevelAnchorCommands()
        : TCommands(TEXT("LevelAnchor"), LOCTEXT("CommandCategory", "Level Anchor"), NAME_None, FAppStyle::GetAppStyleSetName())
    {}

    TSharedPtr<FUICommandInfo> PlaceAnchorAtCursor;
    TSharedPtr<FUICommandInfo> MoveModelsToAnchor;
    TSharedPtr<FUICommandInfo> MoveAnchorToModelCenter;

    virtual void RegisterCommands() override
    {
        UI_COMMAND(PlaceAnchorAtCursor, "Pick in Viewport", "Place the anchor at the point under the cursor in the level viewport.", EUserInterfaceActionType::Button, FInputChord(EKeys::LeftMouseButton, false, true, false, false));
        UI_COMMAND(MoveModelsToAnchor, "Move Models to Anchor", "Move the center of the selected models to the anchor and keep their relative positions.", EUserInterfaceActionType::Button, FInputChord(EKeys::LeftMouseButton, false, true, true, false));
        UI_COMMAND(MoveAnchorToModelCenter, "Move Anchor to Model Center", "Place the anchor at the center of the selected models.", EUserInterfaceActionType::Button, FInputChord(EKeys::RightMouseButton, false, true, true, false));
    }
};

TSharedRef<SWidget> MakeAxisField(int32 Axis, const TCHAR* Label, FName Tag, const FLinearColor& Color)
{
    using FCoordField = SNumericEntryBox<double>;
    return SNew(FCoordField)
        .Tag(Tag)
        .Label()[FCoordField::BuildLabel(FText::FromString(Label), FLinearColor::White, Color)]
        .MinValue(TOptional<double>())
        .MaxValue(TOptional<double>())
        .MinDesiredValueWidth(80.f)
        .MaxFractionalDigits(12)
        .AllowSpin(false)
        .IsEnabled_Static(&LevelAnchor::CanEdit)
        .Value_Lambda([Axis]() -> TOptional<double> { return LevelAnchor::GetAnchor()[Axis]; })
        .OnValueCommitted_Lambda([Axis](double Value, ETextCommit::Type Commit)
        {
            if (Commit != ETextCommit::OnCleared && LevelAnchor::CanEdit())
            {
                FVector Position = LevelAnchor::GetAnchor();
                Position[Axis] = Value;
                LevelAnchor::SetAnchor(Position);
            }
        });
}

TSharedRef<SWidget> CmdButton(const TSharedRef<FUICommandList>& Actions,
    const TSharedRef<FUICommandInfo>& Command, FName Tag)
{
    return SNew(SButton)
        .Tag(Tag)
        .HAlign(HAlign_Center)
        .Text(Command->GetLabel())
        .ToolTipText_Lambda([Command]()
        {
            const FText Shortcut = Command->GetInputText();
            return Shortcut.IsEmpty() ? Command->GetDescription()
                : FText::Format(LOCTEXT("CommandTooltip", "{0}\n{1}"), Command->GetDescription(), Shortcut);
        })
        .IsEnabled_Lambda([Actions, Command]() { return Actions->CanExecuteAction(Command); })
        .OnClicked_Lambda([Actions, Command]() { Actions->TryExecuteAction(Command); return FReply::Handled(); });
}

void AddViewportAnchorAction(UToolMenu* Menu)
{
    const auto* Context = Menu->Context.FindContext<ULevelEditorContextMenuContext>();
    if (!Context || Context->ContextType != ELevelEditorMenuContext::Viewport || !LevelAnchor::CanEdit())
    {
        return;
    }

    const FVector Position = Context->CursorWorldLocation.IsZero() ? GEditor->UnsnappedClickLocation : Context->CursorWorldLocation;
    Menu->FindOrAddSection("LevelAnchor").AddMenuEntry("LevelAnchor.SetAtClick",
        LOCTEXT("SetAtClick", "Set Anchor Here"),
        LOCTEXT("SetAtClickHint", "Move the anchor to the world position where you opened this menu."),
        FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([Position]() { LevelAnchor::SetAnchor(Position); }),
            FCanExecuteAction::CreateStatic(&LevelAnchor::CanEdit)));
}
}

class FLevelAnchorModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        if (IsRunningCommandlet())
        {
            return;
        }

        LevelAnchor::Startup();
        FLevelAnchorCommands::Register();
        Actions = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").GetGlobalLevelEditorActions();
        const auto& Commands = FLevelAnchorCommands::Get();
        Input = MakeShared<FLevelAnchorViewportInput>(Actions.ToSharedRef(), TArray<TSharedPtr<FUICommandInfo>>{
            Commands.PlaceAnchorAtCursor, Commands.MoveModelsToAnchor, Commands.MoveAnchorToModelCenter});
        Actions->MapAction(Commands.PlaceAnchorAtCursor, FExecuteAction::CreateSP(Input.ToSharedRef(), &FLevelAnchorViewportInput::PlaceAtCursor),
            FCanExecuteAction::CreateStatic(&LevelAnchor::CanEdit));
        Actions->MapAction(Commands.MoveModelsToAnchor, FExecuteAction::CreateStatic(&LevelAnchor::MoveModelsToAnchor),
            FCanExecuteAction::CreateStatic(&LevelAnchor::CanMoveSelection));
        Actions->MapAction(Commands.MoveAnchorToModelCenter, FExecuteAction::CreateStatic(&LevelAnchor::MoveAnchorToModelCenter),
            FCanExecuteAction::CreateStatic(&LevelAnchor::CanCaptureSelection));

        FSlateApplication::Get().RegisterInputPreProcessor(Input, 0);
        FTabManager::RegisterDefaultTabWindowSize(PanelTabId, FVector2D(440, 292));
        FGlobalTabmanager::Get()->RegisterNomadTabSpawner(PanelTabId, FOnSpawnTab::CreateRaw(this, &FLevelAnchorModule::SpawnTab))
            .SetDisplayName(LOCTEXT("PanelTitle", "Level Anchor")).SetMenuType(ETabSpawnerMenuType::Hidden);
        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FLevelAnchorModule::RegisterMenus));
    }

    virtual void ShutdownModule() override
    {
        if (!Actions)
        {
            return;
        }
        UToolMenus::UnRegisterStartupCallback(this);
        UToolMenus::UnregisterOwner(this);
        if (const auto Tab = LiveTab.Pin())
        {
            Tab->RequestCloseTab();
        }
        FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(PanelTabId);
        FTabManager::UnregisterDefaultTabWindowSize(PanelTabId);
        if (FSlateApplication::IsInitialized())
        {
            FSlateApplication::Get().UnregisterInputPreProcessor(Input);
        }
        Actions->UnmapAction(FLevelAnchorCommands::Get().PlaceAnchorAtCursor);
        Actions->UnmapAction(FLevelAnchorCommands::Get().MoveModelsToAnchor);
        Actions->UnmapAction(FLevelAnchorCommands::Get().MoveAnchorToModelCenter);
        FLevelAnchorCommands::Unregister();
        Input.Reset();
        Actions.Reset();
        LevelAnchor::Shutdown();
    }

private:
    TSharedPtr<FUICommandList> Actions;
    TWeakPtr<SDockTab> LiveTab;
    TSharedPtr<FLevelAnchorViewportInput> Input;

    void RegisterMenus()
    {
        FToolMenuOwnerScoped Owner(this);
        UToolMenu* WindowMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window");
        WindowMenu->FindOrAddSection("WindowLayout").AddMenuEntry("LevelAnchor.OpenPanel",
            LOCTEXT("PanelTitle", "Level Anchor"), LOCTEXT("OpenPanelHint", "Edit the anchor's world coordinates and align it with selected models."),
            FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([]() { FGlobalTabmanager::Get()->TryInvokeTab(PanelTabId); })));

        UToolMenu* ViewportMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.ActorContextMenu");
        ViewportMenu->AddDynamicSection("LevelAnchorViewport", FNewToolMenuDelegate::CreateStatic(&AddViewportAnchorAction));
    }

    TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs&)
    {
        using FField = SNumericEntryBox<double>;
        const auto& Commands = FLevelAnchorCommands::Get();
        auto Tab = SNew(SDockTab).TabRole(ETabRole::NomadTab)
        [
            SNew(SScrollBox)
            + SScrollBox::Slot().Padding(12.f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
                [ SNew(STextBlock).Text(LOCTEXT("WorldPosition", "Anchor World Coordinates (cm)")) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
                [ MakeAxisField(0, TEXT("X"), "LevelAnchor.X", FField::RedLabelBackgroundColor) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
                [ MakeAxisField(1, TEXT("Y"), "LevelAnchor.Y", FField::GreenLabelBackgroundColor) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
                [ MakeAxisField(2, TEXT("Z"), "LevelAnchor.Z", FField::BlueLabelBackgroundColor) ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
                [ LevelAnchor::MakeMarkerColorControl() ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
                [ CmdButton(Actions.ToSharedRef(), Commands.MoveModelsToAnchor.ToSharedRef(), "LevelAnchor.MoveModelsToAnchor") ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
                [ CmdButton(Actions.ToSharedRef(), Commands.MoveAnchorToModelCenter.ToSharedRef(), "LevelAnchor.MoveAnchorToModelCenter") ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SButton).Tag("LevelAnchor.ResetAnchor").HAlign(HAlign_Center)
                    .Text(LOCTEXT("ResetAnchor", "Reset to World Origin"))
                    .IsEnabled_Static(&LevelAnchor::CanEdit)
                    .OnClicked_Lambda([]() { LevelAnchor::ResetAnchor(); return FReply::Handled(); })
                ]
            ]
        ];
        LiveTab = Tab;
        return Tab;
    }
};

IMPLEMENT_MODULE(FLevelAnchorModule, LevelAnchor)

#undef LOCTEXT_NAMESPACE
