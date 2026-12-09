#include "SLevelAssetPreview.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetData.h"
#include "CollisionQueryParams.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/Level.h"
#include "Engine/HitResult.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h"
#include "LevelAssetTransfer.h"
#include "LevelEditorViewport.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/EngineVersionComparison.h"
#include "PreviewScene.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "ShaderCompiler.h"
#include "Slate/SceneViewport.h"
#include "UnrealWidget.h"
#include "Utils.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SWindow.h"

namespace
{
EAxisList::Type GetTranslationHandle(HHitProxy* Hit)
{
    if (const HWidgetAxis* Handle = HitProxyCast<HWidgetAxis>(Hit))
    {
        return Handle->bDisabled ? EAxisList::None : Handle->Axis;
    }
    if (const HWidgetUtilProxy* Handle = HitProxyCast<HWidgetUtilProxy>(Hit))
    {
        if (Handle->Mode == WMM_Translate) { return Handle->Axis; }
    }
    return EAxisList::None;
}

FBox GetGrabBounds(HHitProxy* Hit, AActor& Actor)
{
    if (const HActor* ActorHit = HitProxyCast<HActor>(Hit))
    {
        if (ActorHit->PrimComponent) { return ActorHit->PrimComponent->Bounds.GetBox(); }
    }
    else if (const auto* InstanceHit = HitProxyCast<HInstancedStaticMeshInstance>(Hit))
    {
        const UInstancedStaticMeshComponent* Component = InstanceHit->Component.Get();
        FTransform Transform;
        if (Component && Component->GetStaticMesh() && Component->GetInstanceTransform(InstanceHit->InstanceIndex, Transform, true))
        {
            return Component->GetStaticMesh()->GetBoundingBox().TransformBy(Transform);
        }
    }
    return Actor.GetComponentsBoundingBox(true);
}

FVector GetGrabPoint(const FSceneView& View, const FVector2D& Pixel, AActor& Actor, const FBox& Bounds)
{
    if (!Bounds.IsValid) { return Actor.GetActorLocation(); }
    FVector Origin, Direction;
    FSceneView::DeprojectScreenToWorld(Pixel, View.UnscaledViewRect, View.ViewMatrices.GetInvViewMatrix(),
        View.ViewMatrices.GetInvProjectionMatrix(), Origin, Direction);
    const FVector End = Origin + Direction * (FVector::Distance(Origin, Bounds.GetCenter()) + Bounds.GetExtent().Size() + 1.);
    FHitResult Hit;
    if (Actor.ActorLineTraceSingle(Hit, Origin, End, ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(PreviewBodyDrag), true)))
    {
        return Hit.ImpactPoint;
    }

    FVector Point, Normal;
    float Time;
    if (!Bounds.IsInsideOrOn(Origin) && FMath::LineExtentBoxIntersection(Bounds, Origin, End, FVector::ZeroVector, Point, Normal, Time))
    {
        return Point;
    }
    return Bounds.GetCenter();
}

class FLevelAssetPreviewClient final : public FEditorViewportClient
{
public:
    FLevelAssetPreviewClient(const TSharedRef<FPreviewScene>& Scene, const TSharedRef<SLevelAssetPreview>& Owner)
        : FEditorViewportClient(nullptr, &Scene.Get(), Owner), Panel(Owner)
    {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
        GetModeTools()->SetSupportsViewportITF(false);
#endif
        SetViewportType(LVT_Perspective);
        SetViewModes(VMI_Lit, VMI_Lit);
        SetRealtime(false);
        EngineShowFlags.SetBuilderBrush(false);
        EngineShowFlags.SetBrushes(false);
        EngineShowFlags.SetVolumes(false);
        EngineShowFlags.SetModeWidgets(true);
        EngineShowFlags.SetGrid(false);
        bDrawAxes = true;
        bDrawAxesGame = true;
        bSetListenerPosition = false;
    }

    virtual UE::Widget::EWidgetMode GetWidgetMode() const override
    {
        const TSharedPtr<SLevelAssetPreview> Owner = Panel.Pin();
        return Owner && Owner->HasSelection() ? UE::Widget::WM_Translate : UE::Widget::WM_None;
    }

    virtual FVector GetWidgetLocation() const override
    {
        const TSharedPtr<SLevelAssetPreview> Owner = Panel.Pin();
        const AActor* Active = Owner ? Owner->ActiveActor() : nullptr;
        return Active ? Active->GetActorTransform().TransformPosition(Active->GetPivotOffset()) : FVector::ZeroVector;
    }

    virtual FMatrix GetWidgetCoordSystem() const override { return FMatrix::Identity; }
    virtual ECoordSystem GetWidgetCoordSystemSpace() const override { return COORD_World; }

    virtual void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) override
    {
        const bool bDrawAxesAtSelection = GetWidgetMode() == UE::Widget::WM_Translate
            && View->WorldToScreen(GetWidgetLocation()).W > 0;
        static const IConsoleVariable* LegacyWidget = IConsoleManager::Get().FindConsoleVariable(TEXT("Gizmos.UseLegacyWidget"));
        const bool bUseViewportWidget = !LegacyWidget || LegacyWidget->GetInt() != 0;
        TGuardValue<bool> ShowWidgetForPass(bShowWidget, bDrawAxesAtSelection && bUseViewportWidget);
        FEditorViewportClient::Draw(View, PDI);
        if (bDrawAxesAtSelection && !bUseViewportWidget)
        {
            FUnrealEdUtils::DrawWidget(View, PDI, FTranslationMatrix(GetWidgetLocation()), 0, 0,
                GetCurrentWidgetAxis(), WMM_Translate, PDI->IsHitTesting());
        }
    }

    virtual void CheckHoveredHitProxy(HHitProxy* Hit) override
    {
        const EAxisList::Type Hover = GetTranslationHandle(Hit);
        if (!bWidgetAxisControlledByDrag && Hover != GetCurrentWidgetAxis())
        {
            SetCurrentWidgetAxis(Hover);
            Invalidate(false, false);
        }
    }

    void HighlightDrag(EAxisList::Type Handle)
    {
        bWidgetAxisControlledByDrag = Handle != EAxisList::None;
        SetCurrentWidgetAxis(Handle);
        Invalidate(false, false);
    }

private:
    TWeakPtr<SLevelAssetPreview> Panel;
    bool bRefreshCapturesAfterLoad = false;
    bool bResetExposure = false;

    void RefreshEnvironment()
    {
        GetWorld()->SendAllEndOfFrameUpdates();
        PreviewScene->UpdateCaptureContents();
        bResetExposure = true;
        RequestRealTimeFrames(32);
        Invalidate(false, false);
    }

public:
    void OnLevelLoaded()
    {
        if (const FLevelEditorViewportClient* Main = GCurrentLevelEditingViewportClient; Main && Main->IsPerspective())
        {
            ExposureSettings = Main->ExposureSettings;
            SetViewModes(Main->GetViewMode() == VMI_Unlit ? VMI_Unlit : VMI_Lit, VMI_Lit);
        }
        RefreshEnvironment();

        bRefreshCapturesAfterLoad = true;
    }

    virtual void Tick(float DeltaTime) override
    {
        FEditorViewportClient::Tick(DeltaTime);

        GetWorld()->CachedViewInfoRenderedLastFrame.Reset();
        if (bRefreshCapturesAfterLoad && !(GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
            && FAssetCompilingManager::Get().GetNumRemainingAssets() == 0)
        {
            bRefreshCapturesAfterLoad = false;
            RefreshEnvironment();
        }
    }

    virtual void PerspectiveCameraMoved() override
    {
        RequestRealTimeFrames(16);
    }

    virtual FSceneView* CalcSceneView(FSceneViewFamily* Family, int32 StereoIndex = INDEX_NONE) override
    {
        const FLevelEditorViewportClient* Main = GCurrentLevelEditingViewportClient;
        if (Main && Main->bForcingUnlitForNewMap && !GetScene()->HasAnyLights())
        {
            Family->EngineShowFlags.SetLighting(false);
        }
        FSceneView* View = FEditorViewportClient::CalcSceneView(Family, StereoIndex);
        if (View && bResetExposure && !Family->EngineShowFlags.HitProxies)
        {
            View->bCameraCut = true;
            bResetExposure = false;
        }
        return View;
    }

    virtual FLinearColor GetBackgroundColor() const override
    {
        return GEditor ? FLinearColor(GEditor->C_WireBackground) : FEditorViewportClient::GetBackgroundColor();
    }
};

void UnloadMaps(UWorld* World, const TArray<TWeakObjectPtr<ULevelStreamingDynamic>>& Instances)
{
    if (Instances.IsEmpty()) { return; }
    TArray<TWeakObjectPtr<ULevel>> Unloading;
    for (const TWeakObjectPtr<ULevelStreamingDynamic>& Instance : Instances)
    {
        if (!Instance.IsValid()) { continue; }
        Unloading.Add(Instance->GetLoadedLevel());
        Instance->SetIsRequestingUnloadAndRemoval(true);
    }
    World->FlushLevelStreaming(EFlushLevelStreamingType::Full);

    for (const TWeakObjectPtr<ULevel>& Level : Unloading)
    {
        if (Level.IsValid() && !Level->bIsVisible) { World->RemoveLevel(Level.Get()); }
    }
}

FBox GetAssetBounds(UWorld* World)
{
    FBox Bounds(ForceInit);
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->IsHiddenEd()) { continue; }
        TInlineComponentArray<UMeshComponent*> Meshes(*It);
        for (const UMeshComponent* Mesh : Meshes)
        {
            if (!Mesh->IsRegistered() || !Mesh->IsVisible() || Mesh->IsEditorOnly()) { continue; }
#if UE_VERSION_OLDER_THAN(5, 2, 0)
            if (Mesh->IgnoreBoundsForEditorFocus()) { continue; }
#else
            if (Mesh->GetIgnoreBoundsForEditorFocus()) { continue; }
#endif
            bool bSkyMesh = Mesh->GetNumMaterials() > 0;
            for (int32 Index = 0; bSkyMesh && Index < Mesh->GetNumMaterials(); ++Index)
            {
                UMaterialInterface* Material = Mesh->GetMaterial(Index);
                bSkyMesh = Material && Material->GetMaterial() && Material->GetMaterial()->bIsSky;
            }
            if (!bSkyMesh) { Bounds += Mesh->Bounds.GetBox(); }
        }
    }
    return Bounds;
}

void NotifyCopyFailed()
{
    FNotificationInfo Info(NSLOCTEXT("DualMapEditor", "CopyFailed", "These actors could not be copied. Check for references to actors in the source level."));
    Info.ExpireDuration = 4.f;
    FSlateNotificationManager::Get().AddNotification(Info);
}
}

void SLevelAssetPreview::Construct(const FArguments& Args)
{
    Scene = MakeShared<FPreviewScene>(FPreviewScene::ConstructionValues()
        .SetForceMipsResident(false).SetTransactional(false).AllowAudioPlayback(false));
    Scene->DirectionalLight->SetVisibility(false);
    Scene->SkyLight->SetVisibility(false);
    SEditorViewport::Construct(SEditorViewport::FArguments());
}

SLevelAssetPreview::~SLevelAssetPreview()
{
    if (UWorld* World = GetPreviewWorld(); IsValid(World) && !World->bIsTearingDown && !IsEngineExitRequested())
    {
        World->SetCurrentLevel(World->PersistentLevel);
        UnloadSubs();
    }
    if (Client)
    {
        Client->Viewport = nullptr;
        SceneViewport->SetViewportClient(nullptr);
        Client.Reset();
    }
}

TSharedRef<FEditorViewportClient> SLevelAssetPreview::MakeEditorViewportClient()
{
    return MakeShared<FLevelAssetPreviewClient>(Scene.ToSharedRef(), SharedThis(this));
}

UWorld* SLevelAssetPreview::GetPreviewWorld() const
{
    return Scene ? Scene->GetWorld() : nullptr;
}

bool SLevelAssetPreview::IsWP() const
{
    const ULevelStreamingDynamic* Instance = MapInstance.Get();
    const ULevel* Level = Instance ? Instance->GetLoadedLevel() : nullptr;
    return Level && Level->GetWorldPartition();
}

void SLevelAssetPreview::UnloadSubs()
{
    TArray<TWeakObjectPtr<ULevelStreamingDynamic>> Previous = MoveTemp(VisibleSublevels);
    if (MapInstance.IsValid()) { Previous.Add(MapInstance); }
    MapInstance.Reset();
    UnloadMaps(GetPreviewWorld(), Previous);
}

void SLevelAssetPreview::LoadSubs(ULevel* SourceLevel)
{
    const UWorld* SourceWorld = SourceLevel->GetTypedOuter<UWorld>();
    if (!SourceWorld || SourceLevel->GetWorldPartition()) { return; }

    UWorld* PreviewWorld = GetPreviewWorld();
    for (const ULevelStreaming* Sublevel : SourceWorld->GetStreamingLevels())
    {
        if (!Sublevel || !Sublevel->GetShouldBeVisibleInEditor()) { continue; }
        const FName Package = Sublevel->GetWorldAssetPackageFName();
        if (Package.IsNone() || Package == MapPackage) { continue; }
        bool bStarted = false;
        const FTransform& Transform = Sublevel->LevelTransform;
        ULevelStreamingDynamic* Instance = ULevelStreamingDynamic::LoadLevelInstance(PreviewWorld,
            Package.ToString(), Transform.GetLocation(), Transform.Rotator(), bStarted, FString(), nullptr, true);
        if (bStarted && Instance)
        {
            Instance->LevelTransform = Transform;
            VisibleSublevels.Add(Instance);
        }
    }
    if (!VisibleSublevels.IsEmpty()) { PreviewWorld->FlushLevelStreaming(EFlushLevelStreamingType::Full); }
}

bool SLevelAssetPreview::OpenMap(const FAssetData& Map)
{
    UWorld* World = GetPreviewWorld();
    if (!World || Map.GetClass() != UWorld::StaticClass()) { return false; }
    if (Map.PackageName == MapPackage && MapInstance.IsValid()) { return true; }

    bool bStarted = false;
    ULevelStreamingDynamic* NewInstance = ULevelStreamingDynamic::LoadLevelInstance(
        World, Map.PackageName.ToString(), FVector::ZeroVector, FRotator::ZeroRotator,
        bStarted, FString(), nullptr, true);
    if (!bStarted || !NewInstance) { return false; }
    World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
    ULevel* Level = NewInstance->GetLoadedLevel();
    if (!Level || !NewInstance->IsLevelVisible() || Level->GetWorld() != World)
    {
        UnloadMaps(World, {NewInstance});
        return false;
    }

    EndMove(true);
    Selection.Reset();
    PressedActor.Reset();
    World->SetCurrentLevel(Level);
    UnloadSubs();
    MapInstance = NewInstance;
    MapPackage = Map.PackageName;
    LoadSubs(Level);

    const UWorld* MapWorld = Level->GetTypedOuter<UWorld>();
    if (MapWorld && MapWorld->EditorViews.IsValidIndex(LVT_Perspective)
        && !MapWorld->EditorViews[LVT_Perspective].CamPosition.IsNearlyZero())
    {
        const FLevelViewportInfo& Camera = MapWorld->EditorViews[LVT_Perspective];
        Client->SetInitialViewTransform(LVT_Perspective, Camera.CamPosition, Camera.CamRotation, Camera.CamOrthoZoom);
    }
    else if (const FBox MeshBounds = GetAssetBounds(World); MeshBounds.IsValid)
    {
        Client->SetViewRotation(FRotator(-20.f, -135.f, 0.f));
        Client->FocusViewportOnBox(MeshBounds, true);
    }
    StaticCastSharedPtr<FLevelAssetPreviewClient>(Client)->OnLevelLoaded();
    Client->Invalidate();
    Invalidate();
    return true;
}

bool SLevelAssetPreview::CanSelect(AActor* Actor) const
{
    if (!MapInstance.IsValid() || !LevelAssetTransfer::CanTransfer(Actor) || Actor->GetWorld() != GetPreviewWorld()) { return false; }
    const ULevel* Level = Actor->GetLevel();
    return Level == MapInstance->GetLoadedLevel() || VisibleSublevels.ContainsByPredicate([Level](const auto& Child)
    {
        return Child.IsValid() && Child->GetLoadedLevel() == Level;
    });
}

bool SLevelAssetPreview::MousePx(const FPointerEvent& Event, FVector2D& Pixel) const
{
    const FGeometry& View = SceneViewport->GetCachedGeometry();
    const FVector2D Extent = View.GetLocalSize();
    const FIntPoint Size = SceneViewport->GetSizeXY();
    if (Extent.X <= 0 || Extent.Y <= 0 || Size.X <= 0 || Size.Y <= 0) { return false; }
    const FVector2D Local = View.AbsoluteToLocal(Event.GetScreenSpacePosition());
    Pixel = FVector2D(Local.X * Size.X / Extent.X, Local.Y * Size.Y / Extent.Y);
    return true;
}

AActor* SLevelAssetPreview::Pick(HHitProxy* Hit) const
{
    AActor* Actor = nullptr;
    if (const HActor* ActorHit = HitProxyCast<HActor>(Hit))
    {
        Actor = ActorHit->Actor;
    }
    else if (const HInstancedStaticMeshInstance* MeshHit = HitProxyCast<HInstancedStaticMeshInstance>(Hit))
    {
        if (const UInstancedStaticMeshComponent* Component = MeshHit->Component.Get())
        {
            Actor = Component->GetOwner();
        }
    }
    while (IsValid(Actor) && Actor->GetParentActor()) { Actor = Actor->GetParentActor(); }
    return CanSelect(Actor) ? Actor : nullptr;
}

TArray<AActor*> SLevelAssetPreview::SelActors() const
{
    TArray<AActor*> Actors;
    for (const TWeakObjectPtr<AActor>& Item : Selection)
    {
        if (AActor* Actor = Item.Get()) { Actors.Add(Actor); }
    }
    return Actors;
}

AActor* SLevelAssetPreview::ActiveActor() const
{
    for (int32 Index = Selection.Num() - 1; Index >= 0; --Index)
    {
        if (AActor* Actor = Selection[Index].Get()) { return Actor; }
    }
    return nullptr;
}

void SLevelAssetPreview::SetSel(const TArray<AActor*>& Actors)
{
    EndMove(true);
    Selection.Reset();
    for (AActor* Actor : Actors)
    {
        if (CanSelect(Actor)) { Selection.AddUnique(Actor); }
    }
    Client->Invalidate();
    Invalidate();
}

bool SLevelAssetPreview::HasSelection() const
{
    return Selection.ContainsByPredicate([](const TWeakObjectPtr<AActor>& Item) { return Item.IsValid(); });
}

bool SLevelAssetPreview::CopySelection() const
{
    if (!HasSelection()) { return false; }
    if (LevelAssetTransfer::ClipCopy(SelActors())) { return true; }
    NotifyCopyFailed();
    return false;
}

FReply SLevelAssetPreview::OnPreviewMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (Event.GetEffectingButton() != EKeys::LeftMouseButton || Event.IsAltDown()
        || Event.IsMouseButtonDown(EKeys::RightMouseButton))
    {
        return FReply::Unhandled();
    }
    if (Translation.IsSet()) { return FReply::Handled(); }
    FVector2D Pixel;
    const FIntPoint Size = SceneViewport->GetSizeXY();
    if (!MousePx(Event, Pixel) || Pixel.X < 0 || Pixel.Y < 0 || Pixel.X >= Size.X || Pixel.Y >= Size.Y)
    {
        return FReply::Unhandled();
    }
    HHitProxy* Hit = SceneViewport->GetHitProxy(FMath::FloorToInt(Pixel.X), FMath::FloorToInt(Pixel.Y));
    const EAxisList::Type Handle = GetTranslationHandle(Hit);
    if (Handle != EAxisList::None && HasSelection())
    {
        FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(SceneViewport.Get(), Client->GetScene(), Client->EngineShowFlags));
        FSceneView* View = Client->CalcSceneView(&Family);
        if (View && Translation.Emplace().Begin(Handle, *View, Pixel, Client->GetWidgetLocation(), SelActors()))
        {
            PressedActor.Reset();
            StaticCastSharedPtr<FLevelAssetPreviewClient>(Client)->HighlightDrag(Handle);
            return FReply::Handled().SetUserFocus(ViewportWidget.ToSharedRef(), EFocusCause::Mouse).CaptureMouse(AsShared());
        }
        Translation.Reset();
        return FReply::Handled();
    }
    AActor* Actor = Pick(Hit);
    if (Actor)
    {
        PressedPixel = Pixel;
        GrabBox = GetGrabBounds(Hit, *Actor);
    }
    const bool bToggle = Event.IsControlDown() || Event.IsCommandDown();
    TArray<AActor*> Actors = SelActors();
    if (bToggle && Actor)
    {
        if (!Actors.Remove(Actor)) { Actors.Add(Actor); }
    }
    else if (!bToggle && (!Actor || !Actors.Contains(Actor)))
    {
        Actors.Reset();
        if (Actor) { Actors.Add(Actor); }
    }
    SetSel(Actors);
    PressedActor = Actor && Actors.Contains(Actor) ? Actor : nullptr;
    FReply Reply = FReply::Handled().SetUserFocus(ViewportWidget.ToSharedRef(), EFocusCause::Mouse);
    if (PressedActor.IsValid())
    {
        Reply.CaptureMouse(AsShared()).DetectDrag(AsShared(), EKeys::LeftMouseButton);
    }
    return Reply;
}

void SLevelAssetPreview::EndMove(bool bCancel)
{
    PressedActor.Reset();
    if (!Translation.IsSet()) { return; }
    if (bCancel) { Translation->SetOffset(FVector::ZeroVector); }
    Translation.Reset();
    StaticCastSharedPtr<FLevelAssetPreviewClient>(Client)->HighlightDrag(EAxisList::None);
    Client->Invalidate();
    Invalidate();
}

bool SLevelAssetPreview::Outside(const FPointerEvent& Event) const
{
    const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(AsShared());
    return Window && !Window->GetRectInScreen().ContainsPoint(Event.GetScreenSpacePosition());
}

FReply SLevelAssetPreview::StartDrop(const FPointerEvent& Event)
{
    EndMove(true);
    if (TSharedPtr<FDragDropOperation> Drag = LevelAssetTransfer::MakeDrag(SelActors()))
    {
        const FReply Reply = FReply::Handled().BeginDragDrop(Drag.ToSharedRef());
        FSlateApplication& Slate = FSlateApplication::Get();
        const FWidgetPath Dst = Slate.LocateWindowUnderMouse(Event.GetScreenSpacePosition(),
            Slate.GetInteractiveTopLevelWindows(), false, Event.GetUserIndex());
        if (Dst.IsValid())
        {
            Slate.ProcessReply(Dst, Reply, &Dst, &Event, Event.GetUserIndex());
            return FReply::Handled();
        }
        return Reply;
    }
    if (HasSelection()) { NotifyCopyFailed(); }
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SLevelAssetPreview::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (!Translation.IsSet()) { return SEditorViewport::OnMouseMove(Geometry, Event); }
    if (!Event.IsMouseButtonDown(EKeys::LeftMouseButton))
    {
        EndMove(true);
        return FReply::Handled().ReleaseMouseCapture();
    }
    const bool bBody = PressedActor.IsValid();
    if (bBody)
    {
        if (Outside(Event)) { return StartDrop(Event); }
        if (!SceneViewport->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition())) { return FReply::Handled(); }
    }
    FVector2D Pixel;
    if (MousePx(Event, Pixel))
    {
        Translation->Update(Pixel, !bBody);
        Client->Invalidate(false, false);
        Invalidate();
    }
    return FReply::Handled();
}

void SLevelAssetPreview::OnMouseCaptureLost(const FCaptureLostEvent& Event)
{
    EndMove(true);
    SEditorViewport::OnMouseCaptureLost(Event);
}

void SLevelAssetPreview::OnFocusChanging(const FWeakWidgetPath& Previous, const FWidgetPath& Next, const FFocusEvent& Event)
{
    SEditorViewport::OnFocusChanging(Previous, Next, Event);
    if ((Translation.IsSet() || PressedActor.IsValid()) && !Next.ContainsWidget(this))
    {
        EndMove(true);
        const TSharedPtr<FSlateUser> User = FSlateApplication::Get().GetUser(Event.GetUser());
        if (User && User->GetCursorCaptor().Get() == this) { User->ReleaseCursorCapture(); }
    }
}

FReply SLevelAssetPreview::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (Event.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture())
    {
        if (Translation.IsSet())
        {
            const bool bBody = PressedActor.IsValid();
            const bool bCancel = bBody && !SceneViewport->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition());
            FVector2D Pixel;
            if (!bCancel && MousePx(Event, Pixel)) { Translation->Update(Pixel, !bBody); }
            EndMove(bCancel);
            return FReply::Handled().ReleaseMouseCapture();
        }
        if (PressedActor.IsValid() && !Event.IsControlDown() && !Event.IsCommandDown())
        {
            SetSel({PressedActor.Get()});
        }
        PressedActor.Reset();
        return FReply::Handled().ReleaseMouseCapture();
    }
    return FReply::Unhandled();
}

FReply SLevelAssetPreview::OnDragDetected(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (AActor* Actor = PressedActor.Get(); Actor && Event.IsMouseButtonDown(EKeys::LeftMouseButton))
    {
        FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(SceneViewport.Get(), Client->GetScene(), Client->EngineShowFlags));
        FSceneView* View = Client->CalcSceneView(&Family);
        if (View && Translation.Emplace().Begin(EAxisList::Screen, *View, PressedPixel,
            GetGrabPoint(*View, PressedPixel, *Actor, GrabBox), SelActors()))
        {
            return FReply::Handled();
        }
        Translation.Reset();
    }
    PressedActor.Reset();
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SLevelAssetPreview::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    if (Translation.IsSet() || PressedActor.IsValid())
    {
        if (Event.GetKey() == EKeys::Escape)
        {
            EndMove(true);
            return FReply::Handled().ReleaseMouseCapture();
        }
        return FReply::Handled();
    }
    if (Event.IsControlDown() || Event.IsCommandDown())
    {
        if (Event.GetKey() == EKeys::C && !Event.IsAltDown() && !Event.IsShiftDown()) { CopySelection(); }

        return FReply::Handled();
    }
    if (Event.GetKey() == EKeys::Delete || Event.GetKey() == EKeys::BackSpace)
    {
        return FReply::Handled();
    }
    if (Event.GetKey() == EKeys::Escape && HasSelection())
    {
        SetSel({});
        return FReply::Handled();
    }
    return FReply::Unhandled();
}
