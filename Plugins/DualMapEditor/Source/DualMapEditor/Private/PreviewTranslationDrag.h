#pragma once

#include "CoreMinimal.h"

class AActor;
class FSceneView;

struct FPreviewTranslationDrag
{
    bool Begin(EAxisList::Type Handle, const FSceneView& View, const FVector2D& Pixel,
        const FVector& WidgetLocation, const TArray<AActor*>& Selection);
    void Update(const FVector2D& Pixel, bool bUseGrid = true) const;
    void SetOffset(const FVector& Delta) const;

    EAxisList::Type Axis = EAxisList::None;

private:
    bool PlaneHit(const FVector2D& Pixel, FVector& Point) const;
    struct FActorStart
    {
        TWeakObjectPtr<AActor> Actor;
        FVector Location;
        int32 AttachmentDepth;
    };

    TArray<FActorStart> Starts;
    FIntRect ViewRect;
    FMatrix InverseView, InverseProjection;
    FVector Pivot, PlaneNormal, StartPoint;
    FVector AxisDirection = FVector::ZeroVector;
};
