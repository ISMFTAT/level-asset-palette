#include "Modules/ModuleManager.h"

#include "SLevelAssetPreview.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserMenuContexts.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "IContentBrowserSingleton.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/PackageName.h"
#include "ToolMenus.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#if PLATFORM_WINDOWS
#include "GenericPlatform/GenericWindow.h"
#include "Interfaces/IMainFrameModule.h"
#include "Windows/WindowsHWrapper.h"
#endif

#define LOCTEXT_NAMESPACE "DualMapEditor"

namespace
{
constexpr const TCHAR* SettingsSection = TEXT("DualMapEditor.AssetPalette");

FAssetData FindMap(FString ObjectPath)
{
    if (ObjectPath.IsEmpty()) { return {}; }
    if (!ObjectPath.Contains(TEXT(".")))
    {
        ObjectPath += TEXT(".") + FPackageName::GetShortName(ObjectPath);
    }
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
#if UE_VERSION_OLDER_THAN(5, 1, 0)
    return Registry.GetAssetByObjectPath(FName(*ObjectPath));
#else
    return Registry.GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
#endif
}

#if PLATFORM_WINDOWS
HWND NativeHandle(const TSharedPtr<SWindow>& Window)
{
    const auto Native = Window ? Window->GetNativeWindow() : nullptr;
    return Native ? static_cast<HWND>(Native->GetOSWindowHandle()) : nullptr;
}

HWND MainHandle()
{
    const auto* Frame = FModuleManager::GetModulePtr<IMainFrameModule>("MainFrame");
    return Frame ? NativeHandle(Frame->GetParentWindow()) : nullptr;
}

bool IsWindowPinned(HWND Window)
{
    return Window && (::GetWindowLongPtrW(Window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
}

bool SetWindowPinned(HWND Window, bool bPin)
{
    return Window && ::SetWindowPos(Window, bPin ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER);
}
#endif
}

class FDualMapEditorModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        if (IsRunningCommandlet()) { return; }
        GConfig->GetBool(SettingsSection, TEXT("KeepOnTop"), bPinned, GEditorPerProjectIni);
        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FDualMapEditorModule::RegisterMenus));
        FEditorDelegates::OnShutdownPostPackagesSaved.AddRaw(this, &FDualMapEditorModule::ClosePalette);
        OpenCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("DualMap.Preview"),
            TEXT("Open the level asset palette. Optional argument: a map package path."),
            FConsoleCommandWithArgsDelegate::CreateRaw(this, &FDualMapEditorModule::OpenFromCommand));
    }

    virtual void ShutdownModule() override
    {
        if (IsRunningCommandlet()) { return; }
        UToolMenus::UnRegisterStartupCallback(this);
        UToolMenus::UnregisterOwner(this);
        FEditorDelegates::OnShutdownPostPackagesSaved.RemoveAll(this);
        if (OpenCommand) { IConsoleManager::Get().UnregisterConsoleObject(OpenCommand); }
        ClosePalette();
    }

private:
    TSharedPtr<SWindow> Window;
    TSharedPtr<SLevelAssetPreview> Preview;
    IConsoleObject* OpenCommand = nullptr;
    bool bPinned = true;

#if PLATFORM_WINDOWS
    bool PinPalette(bool bPin)
    {
        const HWND Panel = NativeHandle(Window);
        if (!Panel) { return false; }
        const HWND Main = MainHandle();

        const HWND Owner = bPin && IsWindowPinned(Main) ? Main : nullptr;
        ::SetWindowLongPtrW(Panel, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(Owner));
        return SetWindowPinned(Panel, bPin);
    }

    void ToggleMainPin()
    {
        const HWND Main = MainHandle();
        const HWND Panel = NativeHandle(Window);
        if (Panel && bPinned) { ::SetWindowLongPtrW(Panel, GWLP_HWNDPARENT, 0); }
        SetWindowPinned(Main, !IsWindowPinned(Main));
        if (Panel && bPinned) { PinPalette(true); }
    }
#endif

    void RegisterMenus()
    {
        FToolMenuOwnerScoped Owner(this);
        UToolMenu* MapMenu = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu.World");
        MapMenu->AddDynamicSection("DualMapEditorActions", FNewToolMenuDelegate::CreateLambda([this](UToolMenu* Menu)
        {
            const auto* Context = Menu->Context.FindContext<UContentBrowserAssetContextMenuContext>();
            if (!Context || Context->SelectedAssets.Num() != 1) { return; }
            const FAssetData Map = Context->SelectedAssets[0];
            Menu->FindOrAddSection("DualMapEditor").AddMenuEntry("DualMapEditor.OpenPreview",
                LOCTEXT("OpenPreview", "Open in Level Asset Palette"),
                LOCTEXT("OpenPreviewTip", "Browse this level and copy or drag its actors into the current level."),
                FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this, Map]() { ShowPalette(Map); })));
        }));

        FToolMenuSection& Section = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window")->FindOrAddSection("DualMapEditor");
        Section.AddMenuEntry("DualMapEditor.AssetPalette", LOCTEXT("AssetPalette", "Level Asset Palette"),
            LOCTEXT("AssetPaletteTip", "Open the level asset palette."), FSlateIcon(),
            FUIAction(FExecuteAction::CreateLambda([this]() { ShowPalette({}); })));
#if PLATFORM_WINDOWS
        Section.AddMenuEntry("DualMapEditor.ToggleTopmost", LOCTEXT("ToggleTopmost", "Keep This Editor Window on Top"),
            LOCTEXT("ToggleTopmostTip", "Keep this editor window above other windows. Click again to turn this off."), FSlateIcon(),
            FUIAction(FExecuteAction::CreateRaw(this, &FDualMapEditorModule::ToggleMainPin),
                FCanExecuteAction::CreateLambda([]() { return MainHandle() != nullptr; }),
                FIsActionChecked::CreateLambda([]() { return IsWindowPinned(MainHandle()); })), EUserInterfaceActionType::ToggleButton);
#endif
    }

    void OpenFromCommand(const TArray<FString>& Args)
    {
        if (Args.IsEmpty()) { ShowPalette({}); return; }
        const FAssetData Map = FindMap(Args[0]);
        if (Map.IsValid()) { ShowPalette(Map); }
        else { LoadErr(Args[0]); }
    }

    void LoadErr(const FString& Name)
    {
        FNotificationInfo Notice(FText::Format(LOCTEXT("LoadFailed", "Could not preview {0}."), FText::FromString(Name)));
        Notice.ExpireDuration = 5.0f;
        FSlateNotificationManager::Get().AddNotification(Notice);
    }

    void LoadMap(const FAssetData& Map)
    {
        if (!Preview->OpenMap(Map)) { LoadErr(Map.AssetName.ToString()); return; }
        GConfig->SetString(SettingsSection, TEXT("LastMap"), *Map.PackageName.ToString(), GEditorPerProjectIni);
        GConfig->Flush(false, GEditorPerProjectIni);
    }

    void ShowPalette(FAssetData Map)
    {
        if (!FSlateApplication::IsInitialized() || !GEditor || GEditor->PlayWorld) { return; }
        if (!Window)
        {
            Preview = SNew(SLevelAssetPreview);
            const FSlateRect Area = FSlateApplication::Get().GetPreferredWorkArea();
            const FVector2D Size(Area.GetSize().X * .44f, Area.GetSize().Y * .62f);
            NewPalette(FVector2D(Area.Right - Size.X - 20.f, Area.Top + 36.f), Size);
            if (!Map.IsValid())
            {
                FString Last;
                GConfig->GetString(SettingsSection, TEXT("LastMap"), Last, GEditorPerProjectIni);
                Map = FindMap(Last);
            }
        }
        if (Map.IsValid()) { LoadMap(Map); }
        if (Window->IsWindowMinimized()) { Window->Restore(); }
        Window->BringToFront();
    }

    TSharedRef<SWidget> MapPicker()
    {
        FAssetPickerConfig Config;
#if UE_VERSION_OLDER_THAN(5, 1, 0)
        Config.Filter.ClassNames.Add(UWorld::StaticClass()->GetFName());
#else
        Config.Filter.ClassPaths.Add(UWorld::StaticClass()->GetClassPathName());
#endif
        Config.SelectionMode = ESelectionMode::Single;
        Config.InitialAssetViewType = EAssetViewType::List;
        Config.bAllowNullSelection = false;
        Config.OnAssetSelected = FOnAssetSelected::CreateLambda([this](const FAssetData& Map)
        {
            if (!Map.IsValid()) { return; }
            FSlateApplication::Get().DismissAllMenus();
            if (Preview) { LoadMap(Map); }
        });
        return SNew(SBox).WidthOverride(380.f).HeightOverride(340.f)
            [FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().CreateAssetPicker(Config)];
    }

    TSharedRef<SWidget> PanelContent()
    {
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(6.f, 4.f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
                [
                    SNew(SComboButton).Tag("DualMap.ChooseLevel")
                    .ToolTipText(LOCTEXT("ChooseLevelTip", "Choose a saved level to browse."))
                    .OnGetMenuContent_Raw(this, &FDualMapEditorModule::MapPicker)
                    .ButtonContent()[SNew(STextBlock).Text_Lambda([this]()
                    {
                        const FName Map = Preview ? Preview->GetMapPackage() : NAME_None;
                        return Map.IsNone() ? LOCTEXT("ChooseLevel", "Choose Level") : FText::FromString(FPackageName::GetShortName(Map));
                    })]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 10.f, 0.f)
                [
                    SNew(SButton).Tag("DualMap.CopySelection").Text(LOCTEXT("CopySelection", "Copy Selection"))
                    .ToolTipText(LOCTEXT("CopySelectionTip", "Copy the selected actors. Paste them into the current level with Ctrl+V."))
                    .IsEnabled_Lambda([this]() { return Preview && Preview->HasSelection(); })
                    .OnClicked_Lambda([this]() { if (Preview) { Preview->CopySelection(); } return FReply::Handled(); })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SCheckBox).Tag("DualMap.PinPalette")
                    .IsChecked_Lambda([this]() { return bPinned ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                    .ToolTipText(LOCTEXT("PinPaletteTip", "Keep the palette above other windows."))
                    .OnCheckStateChanged_Raw(this, &FDualMapEditorModule::ChangePin)
                    [SNew(STextBlock).Text(LOCTEXT("PinPalette", "Keep on Top"))]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(6.f, 0.f)
            [
                SNew(STextBlock)
                .Visibility_Lambda([this]() { return Preview && Preview->IsWP() ? EVisibility::Visible : EVisibility::Collapsed; })
                .Text(LOCTEXT("PartitionedPreview", "World Partition: only loaded actors are shown."))
            ]
            + SVerticalBox::Slot().FillHeight(1.f)[Preview.ToSharedRef()];
    }

    void NewPalette(FVector2D Position, FVector2D Size)
    {
        Window = SNew(SWindow).Title(LOCTEXT("AssetPalette", "Level Asset Palette"))
            .AutoCenter(EAutoCenter::None).AdjustInitialSizeAndPositionForDPIScale(false)
            .ScreenPosition(Position).ClientSize(Size).MinWidth(320.f).MinHeight(220.f)
            .IsTopmostWindow(bPinned).SupportsMaximize(true).SupportsMinimize(true);
        Window->SetContent(PanelContent());
        Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([this](const TSharedRef<SWindow>& Closed)
        {
            if (Window == Closed) { Window.Reset(); Preview.Reset(); }
        }));
        FSlateApplication::Get().AddWindow(Window.ToSharedRef());
#if PLATFORM_WINDOWS
        if (bPinned && IsWindowPinned(MainHandle())) { PinPalette(true); }
#endif
    }

    void ChangePin(ECheckBoxState State)
    {
        const bool bNewPin = State == ECheckBoxState::Checked;
        if (!Window || bNewPin == bPinned) { return; }
#if PLATFORM_WINDOWS
        if (!PinPalette(bNewPin)) { return; }
        bPinned = bNewPin;
#else

        const FVector2D Position = Window->GetPositionInScreen();
        const FVector2D Size = Window->GetClientSizeInScreen();
        auto OldWindow = Window;
        OldWindow->SetContent(SNullWidget::NullWidget);
        OldWindow->SetOnWindowClosed(FOnWindowClosed());
        bPinned = bNewPin;
        NewPalette(Position, Size);
        OldWindow->RequestDestroyWindow();
#endif
        GConfig->SetBool(SettingsSection, TEXT("KeepOnTop"), bPinned, GEditorPerProjectIni);
        GConfig->Flush(false, GEditorPerProjectIni);
    }

    void ClosePalette()
    {
        if (Window && FSlateApplication::IsInitialized())
        {
            const TSharedRef<SWindow> Closing = Window.ToSharedRef();
            FSlateApplication::Get().DestroyWindowImmediately(Closing);
        }
        Window.Reset();
        Preview.Reset();
    }
};

IMPLEMENT_MODULE(FDualMapEditorModule, DualMapEditor)
#undef LOCTEXT_NAMESPACE
