#include "PreviewTranslationDrag.h"

#include "Editor.h"
#include "GameFramework/Actor.h"
#include "SceneView.h"
#include "Settings/LevelEditorViewportSettings.h"

bool FPreviewTranslationDrag::Begin(EAxisList::Type Handle, const FSceneView& View, const FVector2D& Pixel,
    const FVector& WidgetLocation, const TArray<AActor*>& Selection)
{
    Axis = Handle;
    Pivot = WidgetLocation;
    ViewRect = View.UnscaledViewRect;
    InverseView = View.ViewMatrices.GetInvViewMatrix();
    InverseProjection = View.ViewMatrices.GetInvProjectionMatrix();
    const FVector CameraDirection = View.GetViewDirection();
    switch (Axis)
    {
    case EAxisList::X: AxisDirection = FVector::ForwardVector; break;
    case EAxisList::Y: AxisDirection = FVector::RightVector; break;
    case EAxisList::Z: AxisDirection = FVector::UpVector; break;
    case EAxisList::XY: PlaneNormal = FVector::UpVector; break;
    case EAxisList::XZ: PlaneNormal = FVector::RightVector; break;
    case EAxisList::YZ: PlaneNormal = FVector::ForwardVector; break;
    case EAxisList::Screen: PlaneNormal = CameraDirection; break;
    default: return false;
    }
    if (!AxisDirection.IsZero())
    {
        FVector Origin, Direction;
        FSceneView::DeprojectScreenToWorld(Pixel, ViewRect, InverseView, InverseProjection, Origin, Direction);
        PlaneNormal = FVector::VectorPlaneProject(Direction, AxisDirection).GetSafeNormal();
    }
    if (!PlaneHit(Pixel, StartPoint)) { return false; }

    for (AActor* Actor : Selection)
    {
        if (!IsValid(Actor) || !Actor->GetRootComponent()) { continue; }
        int32 Depth = 0;
        for (const AActor* Parent = Actor->GetAttachParentActor(); Parent; Parent = Parent->GetAttachParentActor()) { ++Depth; }
        Starts.Add({Actor, Actor->GetActorLocation(), Depth});
    }
    Starts.Sort([](const FActorStart& A, const FActorStart& B) { return A.AttachmentDepth < B.AttachmentDepth; });
    return !Starts.IsEmpty();
}

bool FPreviewTranslationDrag::PlaneHit(const FVector2D& Pixel, FVector& Point) const
{
    FVector Origin, Direction;
    FSceneView::DeprojectScreenToWorld(Pixel, ViewRect, InverseView, InverseProjection, Origin, Direction);
    const double Denominator = FVector::DotProduct(Direction, PlaneNormal);
    if (FMath::Abs(Denominator) < KINDA_SMALL_NUMBER) { return false; }
    const double Distance = FVector::DotProduct(Pivot - Origin, PlaneNormal) / Denominator;
    if (Distance <= 0.) { return false; }
    Point = Origin + Distance * Direction;
    return !Point.ContainsNaN();
}

void FPreviewTranslationDrag::Update(const FVector2D& Pixel, bool bUseGrid) const
{
    FVector Point;
    if (!PlaneHit(Pixel, Point)) { return; }
    FVector Delta = Point - StartPoint;
    if (!AxisDirection.IsZero()) { Delta = AxisDirection * FVector::DotProduct(Delta, AxisDirection); }
    if (bUseGrid && GEditor && GetDefault<ULevelEditorViewportSettings>()->GridEnabled)
    {
        Delta = Delta.GridSnap(GEditor->GetGridSize());
    }
    SetOffset(Delta);
}

void FPreviewTranslationDrag::SetOffset(const FVector& Delta) const
{
    for (const FActorStart& Start : Starts)
    {
        if (AActor* Actor = Start.Actor.Get())
        {
            const FVector Target = Start.Location + Delta;
            if (!Target.Equals(Actor->GetActorLocation(), UE_SMALL_NUMBER))
            {
                Actor->SetActorLocation(Target, false, nullptr, ETeleportType::TeleportPhysics);
            }
        }
    }
}
