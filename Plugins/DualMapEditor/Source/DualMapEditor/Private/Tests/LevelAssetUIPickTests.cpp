#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ActorEditorUtils.h"
#include "AssetRegistry/AssetData.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "IAssetViewport.h"
#include "LevelAssetTransfer.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SLevelAssetPreview.h"
#include "Slate/SceneViewport.h"
#include "Tests/AutomationEditorCommon.h"
#include "UnrealWidget.h"
#include "Utils.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace
{
EAxisList::Type TranslationHandle(HHitProxy* Hit)
{
    if (const HWidgetAxis* Handle = HitProxyCast<HWidgetAxis>(Hit)) { return Handle->Axis; }
    if (const HWidgetUtilProxy* Handle = HitProxyCast<HWidgetUtilProxy>(Hit)) { return Handle->Axis; }
    return EAxisList::None;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAssetPointerGestures, "DualMapEditor.AssetPalette.PointerGestures",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLevelAssetPointerGestures::RunTest(const FString& Parameters)
{
    TArray<UPackage*> DirtyWorlds;
    FEditorFileUtils::GetDirtyWorldPackages(DirtyWorlds);
    if (!DirtyWorlds.IsEmpty()) { AddError(TEXT("Run the pointer test in an editor without unsaved maps.")); return false; }

    const FString OriginalMap = GEditor->GetEditorWorldContext().World()->GetPackage()->GetName();
    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Root = TEXT("/PaletteGesture") + Suffix + TEXT("/");
    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() /
        TEXT("Automation/PaletteGesture") / Suffix) + TEXT("/");
    if (!IFileManager::Get().MakeDirectory(*Directory, true)) { return false; }
    FPackageName::RegisterMountPoint(Root, Directory);
    ON_SCOPE_EXIT
    {
        FAutomationEditorCommonUtils::CreateNewMap();
        if (FPackageName::DoesPackageExist(OriginalMap)) { FEditorFileUtils::LoadMap(OriginalMap, false, false); }
        FPackageName::UnRegisterMountPoint(Root, Directory);
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
    };
    UWorld* Source = FAutomationEditorCommonUtils::CreateNewMap();
    UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Test mesh"), Mesh)) { return false; }
    const FName Left(TEXT("PaletteGestureLeft")), Right(TEXT("PaletteGestureRight"));
    const FVector LeftLocation(0, -100, 0), RightLocation(0, 100, 0);
    const FVector PivotOffset(0, 0, 10);
    const FVector Scale(1.1, .9, 1.2);
    const FRotator Rotation(0, 18, 0);
    auto AddCube = [&](FName Tag, const FVector& Where)
    {
        AStaticMeshActor* Cube = Source->SpawnActor<AStaticMeshActor>(Where, Rotation);
        Cube->Tags.Add(Tag);
        Cube->GetStaticMeshComponent()->SetStaticMesh(Mesh);
        Cube->SetActorScale3D(Scale);
        Cube->SetPivotOffset(PivotOffset);
    };
    AddCube(Left, LeftLocation);
    AddCube(Right, RightLocation);
    const FString SourceFile = Directory / TEXT("Source.umap");
    if (!TestTrue(TEXT("Saved test map"), FEditorFileUtils::SaveMap(Source, SourceFile))) { return false; }
    TArray<uint8> SourceBefore;
    if (!FFileHelper::LoadFileToArray(SourceBefore, *SourceFile)) { return false; }
    UWorld* Destination = FAutomationEditorCommonUtils::CreateNewMap();
    AStaticMeshActor* MainSelection = Destination->SpawnActor<AStaticMeshActor>(FVector(1000, 2000, 0), FRotator::ZeroRotator);
    GEditor->SelectActor(MainSelection, true, true);
    const FTransform MainTransform = MainSelection->GetActorTransform();
    UWorld* SavedSource = LoadObject<UWorld>(nullptr, *(Root + TEXT("Source.Source")));
    if (!TestNotNull(TEXT("Saved source asset"), SavedSource)) { return false; }

    FSlateApplication& Slate = FSlateApplication::Get();
    const bool bBackgroundInput = Slate.GetHandleDeviceInputWhenApplicationNotActive();
    Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
    TSharedRef<SLevelAssetPreview> Preview = SNew(SLevelAssetPreview);
    TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(440, 346))
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(26.f)]
        + SVerticalBox::Slot().FillHeight(1.f)[Preview]
    ];
    Slate.AddWindow(Window);
    ON_SCOPE_EXIT
    {
        if (Slate.IsDragDropping()) { Slate.CancelDragDrop(); }
        Slate.ReleaseAllPointerCapture();
        Window->SetContent(SNullWidget::NullWidget);
        Slate.RequestDestroyWindow(Window);
        Slate.SetHandleDeviceInputWhenApplicationNotActive(bBackgroundInput);
    };
    if (!TestTrue(TEXT("Opened source in preview"), Preview->OpenMap(FAssetData(SavedSource)))) { return false; }
    Preview->GetViewportClient()->SetViewLocation(FVector(-420, 0, 0));
    Preview->GetViewportClient()->SetViewRotation(FRotator::ZeroRotator);
    Slate.Tick(ESlateTickType::TimeAndWidgets);
    FSceneViewport& Scene = *Preview->GetSceneViewport();
    const auto Client = Preview->GetViewportClient();
    TestTrue(TEXT("Unselected preview has no translation widget"), Client->GetWidgetMode() == UE::Widget::WM_None);
    TestTrue(TEXT("Preview hides brush and volume outlines while keeping solid BSP"),
        !Client->EngineShowFlags.BuilderBrush && !Client->EngineShowFlags.Brushes && !Client->EngineShowFlags.Volumes && Client->EngineShowFlags.BSP);
    Scene.InvalidateHitProxy();
    const FIntPoint Size = Scene.GetSizeXY();
    if (!TestTrue(TEXT("Rendered preview viewport"), Size.X >= 64 && Size.Y >= 64)) { return false; }

    TArray<HHitProxy*> PixelHits;
    Scene.GetHitProxyMap(FIntRect(0, 0, Size.X, Size.Y), PixelHits);
    TestFalse(TEXT("The preview builder brush does not intercept picking"), PixelHits.ContainsByPredicate([](HHitProxy* Proxy)
    {
        const HActor* ActorHit = HitProxyCast<HActor>(Proxy);
        return ActorHit && FActorEditorUtils::IsABuilderBrush(ActorHit->Actor.Get());
    }));
    FVector2D LeftSum(0, 0), RightSum(0, 0);
    int32 LeftCount = 0, RightCount = 0;
    for (int32 Index = 0; Index < PixelHits.Num(); Index += 3)
    {
        const HActor* Hit = HitProxyCast<HActor>(PixelHits[Index]);
        if (!Hit || !IsValid(Hit->Actor.Get())) { continue; }
        FVector2D Pixel(Index % Size.X, Index / Size.X);
        if (Hit->Actor->ActorHasTag(Left)) { LeftSum += Pixel; ++LeftCount; }
        if (Hit->Actor->ActorHasTag(Right)) { RightSum += Pixel; ++RightCount; }
    }
    if (!TestTrue(TEXT("Both meshes have visible hit proxies"), LeftCount > 0 && RightCount > 0)) { return false; }
    const FGeometry& Geometry = Scene.GetCachedGeometry();
    auto ToScreen = [&](FVector2D Pixel)
    {
        return FVector2D(Geometry.LocalToAbsolute(Pixel * FVector2D(Geometry.GetLocalSize()) / FVector2D(Size)));
    };
    const FVector2D LeftPos = ToScreen(LeftSum / LeftCount), RightPos = ToScreen(RightSum / RightCount);
    AActor* RightMesh = nullptr;
    for (AActor* Actor : Preview->GetPreviewWorld()->GetCurrentLevel()->Actors)
    {
        if (IsValid(Actor) && Actor->ActorHasTag(Right)) { RightMesh = Actor; break; }
    }
    if (!TestNotNull(TEXT("Unselected right mesh is available"), RightMesh)) { return false; }
    TSharedPtr<IAssetViewport> MainViewport = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").GetFirstActiveViewport();
    if (!MainViewport || !MainViewport->GetViewportWidget().IsValid()) { AddError(TEXT("Active level viewport missing")); return false; }
    const TSharedRef<SViewport> MainWidget = MainViewport->GetViewportWidget().Pin().ToSharedRef();
    const TSharedPtr<SWindow> MainWindow = Slate.FindWidgetWindow(MainWidget);
    if (!MainWindow) { AddError(TEXT("Level viewport window missing")); return false; }
    const FGeometry& TargetGeometry = MainWidget->GetCachedGeometry();
    FVector2D TargetPos;
    FWidgetPath TargetPath;
    for (const FVector2D UV : {FVector2D(.5, .5), FVector2D(.15, .5), FVector2D(.85, .5), FVector2D(.15, .8), FVector2D(.85, .8)})
    {
        TargetPos = TargetGeometry.LocalToAbsolute(FVector2D(TargetGeometry.GetLocalSize()) * UV);
        if (Window->GetRectInScreen().ContainsPoint(TargetPos)) { continue; }
        TargetPath = Slate.LocateWindowUnderMouse(TargetPos, {MainWindow.ToSharedRef()}, false, 0);
        if (TargetPath.ContainsWidget(&MainWidget.Get())) { break; }
    }

    const FWidgetPath LeftPath = Slate.LocateWindowUnderMouse(LeftPos, {Window}, false, 0);
    const FWidgetPath RightPath = Slate.LocateWindowUnderMouse(RightPos, {Window}, false, 0);
    if (!LeftPath.ContainsWidget(&Preview.Get()) || !RightPath.ContainsWidget(&Preview.Get()) ||
        !TargetPath.ContainsWidget(&MainWidget.Get()))
    {
        AddError(TEXT("Source or destination is not under the test pointer"));
        return false;
    }
    const TSet<FKey> Held = {EKeys::LeftMouseButton};
    const TSet<FKey> Released;
    auto Mouse = [&](FVector2D Pos, FVector2D Last, FKey Key, bool bHeld, bool bCtrl = false)
    {
        return FPointerEvent(FSlateApplication::CursorPointerIndex, Pos, Last, bHeld ? Held : Released, Key, 0.f,
            FModifierKeysState(false, false, bCtrl, false, false, false, false, false, false));
    };
    auto Click = [&](const FWidgetPath& Path, FVector2D Pos, bool bCtrl)
    {
        Slate.RoutePointerDownEvent(Path, Mouse(Pos, Pos, EKeys::LeftMouseButton, true, bCtrl));
        Slate.RoutePointerUpEvent(Path, Mouse(Pos, Pos, EKeys::LeftMouseButton, false, bCtrl));
    };

    auto FindScreenHit = [&](TFunctionRef<bool(HHitProxy*)> Matches, FVector2D& Screen)
    {
        Scene.InvalidateHitProxy();
        Scene.GetHitProxyMap(FIntRect(0, 0, Size.X, Size.Y), PixelHits);
        FVector2D Sum = FVector2D::ZeroVector;
        TArray<FIntPoint> Candidates;
        for (int32 Index = 0; Index < PixelHits.Num(); ++Index)
        {
            if (!Matches(PixelHits[Index])) { continue; }
            const FIntPoint Pixel(Index % Size.X, Index / Size.X);
            Candidates.Add(Pixel);
            Sum += FVector2D(Pixel);
        }
        if (!Candidates.Num()) { return false; }
        const FVector2D Center = Sum / Candidates.Num();
        Candidates.Sort([&](FIntPoint A, FIntPoint B)
        {
            return FVector2D::DistSquared(FVector2D(A), Center) < FVector2D::DistSquared(FVector2D(B), Center);
        });
        for (const FIntPoint& Pixel : Candidates)
        {
            if (Matches(Scene.GetHitProxy(Pixel.X, Pixel.Y)))
            {
                Screen = ToScreen(FVector2D(Pixel) + FVector2D(.5, .5));
                return true;
            }
        }
        return false;
    };
    auto DragHandle = [&](EAxisList::Type Axis, FVector2D ScreenDelta, bool bLoseCapture = false)
    {
        FVector2D From;
        if (!TestTrue(TEXT("Requested axis is hittable"), FindScreenHit([Axis](HHitProxy* P) { return TranslationHandle(P) == Axis; }, From))) { return false; }
        const FVector2D To = From + ScreenDelta;
        const FVector Before = Preview->ActiveActor()->GetActorLocation();
        const FWidgetPath FromPath = Slate.LocateWindowUnderMouse(From, {Window}, false, 0);
        const FWidgetPath ToPath = Slate.LocateWindowUnderMouse(To, {Window}, false, 0);
        Slate.RoutePointerDownEvent(FromPath, Mouse(From, From, EKeys::LeftMouseButton, true));
        Slate.RoutePointerMoveEvent(ToPath, Mouse(To, From, EKeys::Invalid, true), false);
        const bool bLocalDrag = !Slate.IsDragDropping();
        if (bLoseCapture)
        {
            TestFalse(TEXT("The actor moves before capture is lost"), Preview->ActiveActor()->GetActorLocation().Equals(Before, .01));
            Slate.ReleaseAllPointerCapture();
        }
        Slate.RoutePointerUpEvent(ToPath, Mouse(To, To, EKeys::LeftMouseButton, false));
        return TestTrue(TEXT("Dragging an arrow stays in the palette"), bLocalDrag);
    };
    auto SourcePathAt = [&](FVector2D Screen)
    {
        return Slate.LocateWindowUnderMouse(Screen, {Window}, false, 0);
    };
    auto PressBody = [&](AActor* Actor, FVector2D& From)
    {
        const bool bHit = FindScreenHit([Actor](HHitProxy* P)
        {
            const HActor* Hit = HitProxyCast<HActor>(P);
            return Hit && Hit->Actor.Get() == Actor;
        }, From);
        if (!TestTrue(TEXT("Found a rendered model-body hit, away from the gizmo"), bHit)) { return false; }
        Slate.RoutePointerDownEvent(SourcePathAt(From), Mouse(From, From, EKeys::LeftMouseButton, true));
        return true;
    };
    auto MoveBodyInside = [&](AActor* Actor, FVector2D ScreenDelta, FVector2D& To)
    {
        FVector2D From;
        if (!PressBody(Actor, From)) { return false; }
        const FVector Initial = Actor->GetActorLocation();
        const FVector2D Mid = From + ScreenDelta * .65;
        To = From + ScreenDelta;
        Slate.RoutePointerMoveEvent(SourcePathAt(Mid), Mouse(Mid, From, EKeys::Invalid, true), false);
        Slate.RoutePointerMoveEvent(SourcePathAt(To), Mouse(To, Mid, EKeys::Invalid, true), false);
        return TestFalse(TEXT("An in-panel body drag stays local"), Slate.IsDragDropping())
            && TestFalse(TEXT("Body drag visibly moves the actor before release"), Actor->GetActorLocation().Equals(Initial, .01));
    };
    auto ReleaseInside = [&](FVector2D Screen)
    {
        Slate.RoutePointerUpEvent(SourcePathAt(Screen), Mouse(Screen, Screen, EKeys::LeftMouseButton, false));
    };
    FVector2D LocalEnd;
    if (!MoveBodyInside(RightMesh, FVector2D(16, -18), LocalEnd)) { return false; }
    TestTrue(TEXT("Dragging a previously unselected prop picks it in one gesture"),
        Preview->SelActors().Num() == 1 && Preview->ActiveActor() == RightMesh);
    Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
    ReleaseInside(LocalEnd);
    TestTrue(TEXT("Cancelling the first drag restores the unselected prop's original transform"), RightMesh->GetActorLocation().Equals(RightLocation, .01));
    Preview->SetSel({});
    Scene.Draw(false);
    TArray<FColor> UnselectedFrame;
    if (!TestTrue(TEXT("Read unselected scene color"), Scene.ReadPixels(UnselectedFrame))) { return false; }
    Click(LeftPath, LeftPos, false);
    if (!TestEqual(TEXT("Left click picks one"), Preview->SelActors().Num(), 1)) { return false; }
    TestTrue(TEXT("The translation widget uses the selected pivot"), Client->GetWidgetMode() == UE::Widget::WM_Translate &&
        Client->GetWidgetLocation().Equals(Preview->ActiveActor()->GetActorTransform().TransformPosition(PivotOffset)));
    Scene.Draw(false);
    TArray<FColor> SelectedFrame;
    if (!TestTrue(TEXT("Read selected scene color"), Scene.ReadPixels(SelectedFrame) && SelectedFrame.Num() == UnselectedFrame.Num())) { return false; }
    int32 GreenPixels = 0, BluePixels = 0;
    const FVector2D SelectionPixel = LeftSum / LeftCount;
    for (int32 Index = 0; Index < SelectedFrame.Num(); ++Index)
    {
        if (FVector2D::DistSquared(FVector2D(Index % Size.X, Index / Size.X), SelectionPixel) > 120.f * 120.f) { continue; }
        const FColor Before = UnselectedFrame[Index], After = SelectedFrame[Index];
        if (After.G - FMath::Max(After.B, After.R) > 24 && Before.G - FMath::Max(Before.B, Before.R) <= 24) { ++GreenPixels; }
        if (After.B - FMath::Max(After.G, After.R) > 24 && Before.B - FMath::Max(Before.G, Before.R) <= 24) { ++BluePixels; }
    }
    TestTrue(TEXT("The green and blue arrows appear in the rendered scene at the selected mesh"), GreenPixels > 3 && BluePixels > 3);
    AActor* PreviewLeft = Preview->ActiveActor();
    if (!DragHandle(EAxisList::Y, FVector2D(-24, 0))) { return false; }
    const FVector AxisDelta = PreviewLeft->GetActorLocation() - LeftLocation;
    TestTrue(TEXT("Dragging green moves only along world Y"), AxisDelta.Y < -0.01 &&
        FMath::Abs(AxisDelta.X) < .01 && FMath::Abs(AxisDelta.Z) < .01);
    if (!DragHandle(EAxisList::Z, FVector2D(0, -14), true)) { return false; }
    TestTrue(TEXT("Losing axis capture restores the last committed preview position"), PreviewLeft->GetActorLocation().Equals(LeftLocation + AxisDelta, .01));
    if (!MoveBodyInside(PreviewLeft, FVector2D(19, -16), LocalEnd)) { return false; }
    ReleaseInside(LocalEnd);
    const FVector SingleDelta = PreviewLeft->GetActorLocation() - LeftLocation;
    const FVector BodyDelta = SingleDelta - AxisDelta;
    TestTrue(TEXT("Body drag follows the cursor horizontally and vertically at constant depth"),
        BodyDelta.Y > .01 && BodyDelta.Z > .01 && FMath::Abs(BodyDelta.X) < .01);
    if (!MoveBodyInside(PreviewLeft, FVector2D(-22, 12), LocalEnd)) { return false; }
    Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
    ReleaseInside(LocalEnd);
    TestTrue(TEXT("Escape cancels the body drag"), PreviewLeft->GetActorLocation().Equals(LeftLocation + SingleDelta, .01));
    if (!MoveBodyInside(PreviewLeft, FVector2D(-22, 12), LocalEnd)) { return false; }
    Slate.ReleaseAllPointerCapture();
    ReleaseInside(LocalEnd);
    TestTrue(TEXT("Losing capture cancels the body drag"), PreviewLeft->GetActorLocation().Equals(LeftLocation + SingleDelta, .01));
    if (!MoveBodyInside(PreviewLeft, FVector2D(20, 18), LocalEnd)) { return false; }
    const FVector2D Toolbar = ToScreen(FVector2D(Size.X * .5, -8));
    const FWidgetPath ToolbarPath = SourcePathAt(Toolbar);
    if (!TestTrue(TEXT("Located toolbar outside preview in the same window"), ToolbarPath.IsValid() && !ToolbarPath.ContainsWidget(&Preview.Get()))) { return false; }
    Slate.RoutePointerMoveEvent(ToolbarPath, Mouse(Toolbar, LocalEnd, EKeys::Invalid, true), false);
    TestFalse(TEXT("Moving across the palette toolbar does not export"), Slate.IsDragDropping());
    ReleaseInside(Toolbar);
    TestTrue(TEXT("Release over toolbar restores the prior position"), PreviewLeft->GetActorLocation().Equals(LeftLocation + SingleDelta, .01));
    Click(RightPath, RightPos, true);
    const TArray<AActor*> Picked = Preview->SelActors();
    if (!TestEqual(TEXT("Ctrl click adds the second mesh"), Picked.Num(), 2)) { return false; }
    TestTrue(TEXT("Picked intended source actors"), Picked[0]->ActorHasTag(Left) && Picked[1]->ActorHasTag(Right));
    TestFalse(TEXT("Source selection is local"), Picked[0]->IsSelected() || Picked[1]->IsSelected());
    TestTrue(TEXT("Single selection leaves other preview actor at its source location"), Picked[1]->GetActorLocation().Equals(RightLocation));
    TestTrue(TEXT("Multi-select follows the active actor pivot"), Client->GetWidgetLocation().Equals(Picked[1]->GetActorTransform().TransformPosition(PivotOffset)));
    if (!DragHandle(EAxisList::Z, FVector2D(0, -20))) { return false; }
    const FVector GroupDelta = Picked[1]->GetActorLocation() - RightLocation;
    TestTrue(TEXT("Dragging blue moves the group up by one shared world-Z delta"),
        GroupDelta.Z > .01 && FMath::Abs(GroupDelta.X) < .01 && FMath::Abs(GroupDelta.Y) < .01 &&
        Picked[0]->GetActorLocation().Equals(LeftLocation + SingleDelta + GroupDelta, .01));

    const FVector ObliqueEye(-320, -420, 115);
    Client->SetViewLocation(ObliqueEye);
    Client->SetViewRotation((-ObliqueEye).Rotation());
    Client->Invalidate();
    Scene.Draw(false);
    if (!DragHandle(EAxisList::X, FVector2D(-16, 0))) { return false; }
    const FVector ObliqueDelta = Picked[1]->GetActorLocation() - RightLocation - GroupDelta;
    TestTrue(TEXT("Dragging red from an oblique view stays on world X for both actors"),
        ObliqueDelta.X > .01 && FMath::Abs(ObliqueDelta.Y) < .01 && FMath::Abs(ObliqueDelta.Z) < .01 &&
        Picked[0]->GetActorLocation().Equals(LeftLocation + SingleDelta + GroupDelta + ObliqueDelta, .01));
    const FVector LeftBeforeGroup = Picked[0]->GetActorLocation();
    const FVector RightBeforeGroup = Picked[1]->GetActorLocation();
    if (!MoveBodyInside(Picked[0], FVector2D(20, 22), LocalEnd)) { return false; }
    ReleaseInside(LocalEnd);
    const FVector BodyGroupDelta = Picked[0]->GetActorLocation() - LeftBeforeGroup;
    TestTrue(TEXT("Dragging the body of a multiselection moves both props by the same offset"),
        Preview->SelActors().Num() == 2 && !BodyGroupDelta.IsNearlyZero(.01) &&
        Picked[1]->GetActorLocation().Equals(RightBeforeGroup + BodyGroupDelta, .01));
    TestTrue(TEXT("Multi-body drag from oblique view retains camera depth"),
        FMath::Abs(FVector::DotProduct(BodyGroupDelta, Client->GetViewRotation().Vector())) < .02);
    for (AActor* Actor : Picked)
    {
        TestTrue(TEXT("Translation preserves nonuniform scale and rotation"),
            Actor->GetActorScale3D().Equals(Scale) && Actor->GetActorRotation().Equals(Rotation, .01));
    }
    TestTrue(TEXT("The main editor selection keeps its transform and remains selected"), MainSelection->IsSelected() &&
        MainSelection->GetActorTransform().Equals(MainTransform));
    const FVector AdjustedSpacing = Picked[1]->GetActorLocation() - Picked[0]->GetActorLocation();
    const FVector BeforeExport = Picked[0]->GetActorLocation();
    FViewport* NativeViewport = MainViewport->GetActiveViewport();
    if (!TestNotNull(TEXT("Native level viewport is available"), NativeViewport)) { return false; }
    auto* NativeClient = static_cast<FLevelEditorViewportClient*>(NativeViewport->GetClient());
    if (!TestNotNull(TEXT("Native level viewport client is available"), NativeClient)) { return false; }
    const FVector2D OriginalCursor = Slate.GetCursorPos();
    ON_SCOPE_EXIT { Slate.SetCursorPos(OriginalCursor); };
    FVector2D Body;
    if (!PressBody(Picked[0], Body)) { return false; }

    Slate.SetCursorPos(TargetPos);
    Slate.RoutePointerMoveEvent(TargetPath, Mouse(TargetPos, Body, EKeys::Invalid, true), false);
    if (!TestTrue(TEXT("A fast drag outside the palette immediately starts native export"), Slate.IsDragDropping())) { return false; }
    TestTrue(TEXT("First crossing creates native placement preview before another mouse move"), NativeClient->HasDropPreviewActors());
    Slate.CancelDragDrop();
    Slate.RoutePointerUpEvent(TargetPath, Mouse(TargetPos, TargetPos, EKeys::LeftMouseButton, false));
    TestTrue(TEXT("A cancelled external drag preserves the last committed layout"),
        Picked[0]->GetActorLocation().Equals(BeforeExport, .01) && Picked[1]->GetActorLocation().Equals(BeforeExport + AdjustedSpacing, .01));
    if (!MoveBodyInside(Picked[0], FVector2D(-20, 12), LocalEnd)) { return false; }
    Slate.SetCursorPos(TargetPos);
    Slate.RoutePointerMoveEvent(TargetPath, Mouse(TargetPos, LocalEnd, EKeys::Invalid, true), false);
    if (!TestTrue(TEXT("A local body drag hands off to native export when it leaves the window"), Slate.IsDragDropping())) { return false; }
    TestTrue(TEXT("Export restores the preview layout from before the gesture"),
        Picked[0]->GetActorLocation().Equals(BeforeExport, .01) && Picked[1]->GetActorLocation().Equals(BeforeExport + AdjustedSpacing, .01));
    TestTrue(TEXT("Leaving after a local drag creates the native placement preview immediately"), NativeClient->HasDropPreviewActors());
    Slate.RoutePointerUpEvent(TargetPath, Mouse(TargetPos, TargetPos, EKeys::LeftMouseButton, false));
    TestFalse(TEXT("Release finishes drag"), Slate.IsDragDropping());
    AActor* DroppedLeft = nullptr;
    AActor* DroppedRight = nullptr;
    int32 DropCount = 0;
    for (TActorIterator<AStaticMeshActor> It(Destination); It; ++It)
    {
        if (It->ActorHasTag(Left)) { DroppedLeft = *It; ++DropCount; }
        if (It->ActorHasTag(Right)) { DroppedRight = *It; ++DropCount; }
    }
    TestEqual(TEXT("Exactly two dropped actors"), DropCount, 2);
    if (!TestNotNull(TEXT("Left actor dropped"), DroppedLeft) || !TestNotNull(TEXT("Right actor dropped"), DroppedRight)) { return false; }
    TestTrue(TEXT("Drop preserves the edited group spacing"),
        (DroppedRight->GetActorLocation() - DroppedLeft->GetActorLocation()).Equals(AdjustedSpacing, .01));
    FString ExportText;
    if (!TestTrue(TEXT("Export the adjusted palette selection"), LevelAssetTransfer::ExportSel(Picked, ExportText))) { return false; }
    GEditor->edactPasteSelected(Destination, false, false, false, &ExportText);
    TArray<AActor*> Pasted;
    GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(Pasted);
    TestEqual(TEXT("Both adjusted actors appear on native paste"), Pasted.Num(), 2);
    for (const AActor* Model : Picked)
    {
        const FName ExpectedTag = Model->ActorHasTag(Left) ? Left : Right;
        TestTrue(TEXT("Native paste preserves the adjusted world transform"), Pasted.ContainsByPredicate([&](const AActor* Copy)
        {
            return Copy->ActorHasTag(ExpectedTag) && Copy->GetActorTransform().Equals(Model->GetActorTransform(), .01);
        }));
    }

    if (!TestTrue(TEXT("Set up preview child attachment"), Picked[0]->AttachToActor(Picked[1], FAttachmentTransformRules::KeepWorldTransform))) { return false; }
    Preview->SetSel(Picked);
    const FVector ParentBefore = Picked[1]->GetActorLocation();
    const FTransform RelativeBefore = Picked[0]->GetRootComponent()->GetRelativeTransform();
    if (!DragHandle(EAxisList::Z, FVector2D(0, -14))) { return false; }
    TestTrue(TEXT("A selected parent and child translate once and retain their attachment"),
        Picked[1]->GetActorLocation().Z > ParentBefore.Z + .01 &&
        Picked[0]->GetAttachParentActor() == Picked[1] &&
        Picked[0]->GetRootComponent()->GetRelativeTransform().Equals(RelativeBefore, .01));
    for (AActor* Actor : SavedSource->PersistentLevel->Actors)
    {
        if (IsValid(Actor) && (Actor->ActorHasTag(Left) || Actor->ActorHasTag(Right)))
        {
            TestTrue(TEXT("Saved map actors keep their original positions"),
                Actor->GetActorLocation().Equals(Actor->ActorHasTag(Left) ? LeftLocation : RightLocation));
        }
    }
    TArray<uint8> SourceAfter;
    TestTrue(TEXT("Saved map file is byte-identical after reposition and drop"),
        FFileHelper::LoadFileToArray(SourceAfter, *SourceFile) && SourceBefore == SourceAfter);
    TestFalse(TEXT("Browsing does not dirty the saved map"), SavedSource->GetPackage()->IsDirty());
    return true;
}

#endif
