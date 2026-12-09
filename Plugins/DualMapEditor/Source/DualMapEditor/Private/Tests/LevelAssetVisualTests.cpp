#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "IAssetViewport.h"
#include "ImageUtils.h"
#include "LevelEditor.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SLevelAssetPreview.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace
{
struct FPaletteVisualFrame
{
    FIntVector Size = FIntVector::ZeroValue;
    TArray<FColor> Pixels;

    bool Save(const TSharedRef<SWidget>& Widget, const FString& File)
    {
        if (!FSlateApplication::Get().TakeScreenshot(Widget, Pixels, Size)) { return false; }
        TArray64<uint8> Png;
        FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
        return FFileHelper::SaveArrayToFile(Png, *File) && Size.X >= 80 && Size.Y >= 60;
    }

    FColor Sample(double U, double V) const
    {
        return Pixels[int32(V * Size.Y) * Size.X + int32(U * Size.X)];
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAssetVisualTest, "DualMapEditor.AssetPalette.VisualComparison",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLevelAssetVisualTest::RunTest(const FString&)
{
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || !FPackageName::DoesPackageExist(World->GetPackage()->GetName()) || World->GetPackage()->IsDirty())
    {
        AddInfo(TEXT("Visual comparison requires a saved, unmodified map."));
        return true;
    }
    TSharedPtr<IAssetViewport> LevelViewport = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").GetFirstActiveViewport();
    if (!LevelViewport || !LevelViewport->GetActiveViewport() || !LevelViewport->GetViewportWidget().IsValid()) { return false; }
    auto* MainClient = static_cast<FEditorViewportClient*>(LevelViewport->GetActiveViewport()->GetClient());
    if (!MainClient || !MainClient->IsPerspective()) { AddError(TEXT("Perspective viewport required.")); return false; }
    const TSharedRef<SViewport> MainWidget = LevelViewport->GetViewportWidget().Pin().ToSharedRef();
    const FVector OriginalLocation = MainClient->GetViewLocation();
    const FRotator OriginalRotation = MainClient->GetViewRotation();
    AStaticMeshActor* Focus = nullptr;
    for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
    {
        UStaticMesh* Mesh = It->GetStaticMeshComponent()->GetStaticMesh();
        if (!Mesh) { continue; }
        if (!Focus) { Focus = *It; }
        if (Mesh->GetName() == TEXT("SM_Chair") || Mesh->GetName() == TEXT("SM_DisplayProp")) { Focus = *It; break; }
    }
    if (!Focus) { AddInfo(TEXT("No static mesh fixture in the active map.")); return true; }
    const FBox Bounds = Focus->GetComponentsBoundingBox(true);
    const FVector Center = Bounds.GetCenter();
    const double Distance = FMath::Max(2.8 * Bounds.GetExtent().Size(), 225.);
    const FVector Eye = Center + FVector(-1.4, -1.2, .55) * Distance;
    const FRotator Rotation = (Center - Eye).Rotation();
    const FName FocusName = Focus->GetFName();

    TSharedRef<SLevelAssetPreview> Preview = SNew(SLevelAssetPreview);
    const FVector2D MainSize = MainWidget->GetCachedGeometry().GetLocalSize();
    TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(MainSize).SupportsMaximize(false)[Preview];
    FSlateApplication::Get().AddWindow(Window);
    if (!Preview->OpenMap(FAssetData(World)))
    {
        FSlateApplication::Get().RequestDestroyWindow(Window);
        AddError(TEXT("Source map could not be streamed into the preview."));
        return false;
    }
    MainClient->SetViewLocation(Eye);
    MainClient->SetViewRotation(Rotation);
    MainClient->Invalidate();
    Preview->GetViewportClient()->ViewFOV = MainClient->ViewFOV;
    Preview->GetViewportClient()->SetViewLocation(Eye);
    Preview->GetViewportClient()->SetViewRotation(Rotation);
    Preview->GetViewportClient()->Invalidate();
    FString Output;
    if (!FParse::Value(FCommandLine::Get(), TEXT("PaletteVisualOutput="), Output))
    {
        Output = FPaths::ProjectSavedDir() / TEXT("Automation/PaletteVisual") / World->GetName();
    }
    IFileManager::Get().MakeDirectory(*Output, true);
    const double Start = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, MainClient, MainWidget, Preview, Window, Output, Start,
        OriginalLocation, OriginalRotation, FocusName, Stage = 0]() mutable
    {
        if (Stage < 2)
        {
            MainClient->Invalidate(false, false);
            Preview->GetViewportClient()->Invalidate(false, false);
        }
        if (Stage == 0 && FPlatformTime::Seconds() - Start > 3.0)
        {
            const auto PreviewWidget = Preview->GetSceneViewport()->GetViewportWidget().Pin().ToSharedRef();
            FPaletteVisualFrame Main, Panel;
            const bool bCaptured = Main.Save(MainWidget, Output / TEXT("Native.png")) && Panel.Save(PreviewWidget, Output / TEXT("Palette.png"));
            TestTrue(TEXT("Saved both native-rendered comparison frames"), bCaptured);
            if (bCaptured)
            {
                double Error = 0., RangeMin = 255., RangeMax = 0.;
                int32 Samples = 0;

                for (int32 Y = 3; Y < 18; ++Y)
                {
                    for (int32 X = 2; X < 38; ++X)
                    {
                        const FColor A = Main.Sample(X / 40., Y / 20.);
                        const FColor B = Panel.Sample(X / 40., Y / 20.);
                        Error += (FMath::Abs(int32(A.R) - B.R) + FMath::Abs(int32(A.G) - B.G) + FMath::Abs(int32(A.B) - B.B)) / 3.;
                        const double Luma = (.2126 * A.R + .7152 * A.G + .0722 * A.B);
                        RangeMin = FMath::Min(RangeMin, Luma);
                        RangeMax = FMath::Max(RangeMax, Luma);
                        ++Samples;
                    }
                }
                AddInfo(FString::Printf(TEXT("Native %dx%d, palette %dx%d, image RGB mean absolute error %.2f/255, native contrast %.2f/255, files %s."),
                    Main.Size.X, Main.Size.Y, Panel.Size.X, Panel.Size.Y, Error / Samples, RangeMax - RangeMin, *Output));
                TestTrue(TEXT("Reference contains visible scene detail"), RangeMax - RangeMin > 8.);
                TestTrue(TEXT("Preview broadly matches native scene lighting and colors"), Error / Samples < 28.);
            }
            for (AActor* Actor : Preview->GetPreviewWorld()->GetCurrentLevel()->Actors)
            {
                if (IsValid(Actor) && Actor->GetFName() == FocusName) { Preview->SetSel({Actor}); break; }
            }
            TestTrue(TEXT("Selected matching source actor for axis comparison"), Preview->HasSelection());
            ++Stage;
            return false;
        }
        if (Stage == 1 && FPlatformTime::Seconds() - Start > 4.0)
        {
            FPaletteVisualFrame Selected;
            TestTrue(TEXT("Saved palette selection and axes"),
                Selected.Save(Preview->GetSceneViewport()->GetViewportWidget().Pin().ToSharedRef(), Output / TEXT("PaletteSelected.png")));
            MainClient->SetViewLocation(OriginalLocation);
            MainClient->SetViewRotation(OriginalRotation);
            MainClient->Invalidate();
            Window->SetContent(SNullWidget::NullWidget);
            FSlateApplication::Get().RequestDestroyWindow(Window);
            return true;
        }
        return false;
    }));
    return true;
}

#endif
