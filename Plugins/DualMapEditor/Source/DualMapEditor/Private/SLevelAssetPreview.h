#pragma once

#include "SEditorViewport.h"
#include "PreviewTranslationDrag.h"

class FPreviewScene;
class ULevelStreamingDynamic;
struct FAssetData;

class SLevelAssetPreview final : public SEditorViewport
{
public:
    SLATE_BEGIN_ARGS(SLevelAssetPreview) {}
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    virtual ~SLevelAssetPreview() override;

    bool OpenMap(const FAssetData& Map);
    bool IsWP() const;
    FName GetMapPackage() const { return MapPackage; }
    UWorld* GetPreviewWorld() const;
    bool HasSelection() const;
    bool CopySelection() const;
    TArray<AActor*> SelActors() const;
    AActor* ActiveActor() const;
    void SetSel(const TArray<AActor*>& Actors);

private:
    virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
    virtual FReply OnPreviewMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual void OnMouseCaptureLost(const FCaptureLostEvent& Event) override;
    virtual void OnFocusChanging(const FWeakWidgetPath& Previous, const FWidgetPath& Next, const FFocusEvent& Event) override;
    virtual FReply OnDragDetected(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
    bool MousePx(const FPointerEvent& Event, FVector2D& Pixel) const;
    bool Outside(const FPointerEvent& Event) const;
    FReply StartDrop(const FPointerEvent& Event);
    AActor* Pick(HHitProxy* Hit) const;
    void EndMove(bool bCancel);
    bool CanSelect(AActor* Actor) const;
    void LoadSubs(ULevel* SourceLevel);
    void UnloadSubs();

    TSharedPtr<FPreviewScene> Scene;
    TWeakObjectPtr<ULevelStreamingDynamic> MapInstance;
    TArray<TWeakObjectPtr<ULevelStreamingDynamic>> VisibleSublevels;
    FName MapPackage;
    TArray<TWeakObjectPtr<AActor>> Selection;
    TWeakObjectPtr<AActor> PressedActor;
    FVector2D PressedPixel = FVector2D::ZeroVector;
    FBox GrabBox{ForceInit};
    TOptional<FPreviewTranslationDrag> Translation;
};
