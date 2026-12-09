#include "LevelAnchorColor.h"
#include "LevelAnchorUserSettings.h"

#include "Editor.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "LevelAnchorColor"

namespace
{
TOptional<FLinearColor> ColorTmp;

void RedrawMarker()
{
    if (GEditor)
    {
        GEditor->RedrawLevelEditingViewports(false);
    }
}

class SMarkerColorControl final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SMarkerColorControl) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&)
    {
        ChildSlot
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
            [ SNew(STextBlock).Text(LOCTEXT("MarkerColor", "Anchor Color")) ]
            + SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 6, 0)
            [
                SNew(SButton).Tag("LevelAnchor.MarkerColor")
                .ToolTipText(LOCTEXT("PickColor", "Choose the anchor color in the viewport."))
                .OnClicked(this, &SMarkerColorControl::OpenPicker)
                [
                    SNew(SColorBlock).Size(FVector2D(48, 14))
                    .Color_Static(&LevelAnchor::GetMarkerColor)
                    .AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Tag("LevelAnchor.ResetMarkerColor")
                .Text(LOCTEXT("ResetColor", "Restore Gold"))
                .OnClicked(this, &SMarkerColorControl::ResetColor)
            ]
        ];
    }

    virtual ~SMarkerColorControl() override
    {
        ClosePicker();
    }

private:
    TWeakPtr<SColorPicker> OwnedPicker;
    bool bEditing = false;

    FReply OpenPicker()
    {
        if (!bEditing)
        {
            FColorPickerArgs Args;
            Args.ParentWidget = AsShared();
            Args.bUseAlpha = false;
            Args.InitialColor = LevelAnchor::GetMarkerColor();
            Args.OnColorCommitted = FOnLinearColorValueChanged::CreateSP(this, &SMarkerColorControl::PreviewColor);
            Args.OnColorPickerCancelled = FOnColorPickerCancelled::CreateSP(this, &SMarkerColorControl::CancelColor);
            Args.OnColorPickerWindowClosed = FOnWindowClosed::CreateSP(this, &SMarkerColorControl::FinishColor);
            bEditing = true;
            if (OpenColorPicker(Args))
            {
                OwnedPicker = GetColorPicker();
            }
            else
            {
                bEditing = false;
            }
        }
        return FReply::Handled();
    }

    void PreviewColor(FLinearColor Color)
    {
        if (bEditing)
        {
            Color.A = 1.f;
            ColorTmp = Color;
            RedrawMarker();
        }
    }

    void CancelColor(FLinearColor)
    {
        ColorTmp.Reset();
        bEditing = false;
        RedrawMarker();
    }

    void FinishColor(const TSharedRef<SWindow>&)
    {
        if (bEditing && ColorTmp.IsSet())
        {
            const FLinearColor Confirmed = ColorTmp.GetValue();
            LevelAnchor::SetMarkerColor(Confirmed);
        }
        bEditing = false;
        OwnedPicker.Reset();
    }

    void ClosePicker()
    {
        if (bEditing)
        {
            CancelColor(FLinearColor());
        }
        if (OwnedPicker.IsValid() && OwnedPicker.Pin() == GetColorPicker())
        {
            DestroyColorPicker();
        }
        OwnedPicker.Reset();
    }

    FReply ResetColor()
    {
        ClosePicker();
        LevelAnchor::ResetMarkerColor();
        return FReply::Handled();
    }
};
}

namespace LevelAnchor
{
FLinearColor GetMarkerColor()
{
    return ColorTmp.IsSet() ? ColorTmp.GetValue() : GetDefault<ULevelAnchorUserSettings>()->MarkerColor;
}

void SetMarkerColor(const FLinearColor& NewColor)
{
    FLinearColor Color = NewColor;
    Color.A = 1.f;
    ColorTmp.Reset();
    ULevelAnchorUserSettings* Settings = GetMutableDefault<ULevelAnchorUserSettings>();
    if (Settings->MarkerColor != Color)
    {
        Settings->MarkerColor = Color;
        Settings->SaveConfig(CPF_Config, *GEditorPerProjectIni);
    }
    RedrawMarker();
}

void ResetMarkerColor()
{
    SetMarkerColor(ULevelAnchorUserSettings::DefaultMarkerColor());
}

TSharedRef<SWidget> MakeMarkerColorControl()
{
    return SNew(SMarkerColorControl);
}
}

#undef LOCTEXT_NAMESPACE
