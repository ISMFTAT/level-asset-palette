#pragma once

#include "CoreMinimal.h"

class AActor;
class FDragDropOperation;

namespace LevelAssetTransfer
{
    bool CanTransfer(const AActor* Actor);
    bool ExportSel(const TArray<AActor*>& Actors, FString& Out);
    bool ClipCopy(const TArray<AActor*>& Actors);
    TSharedPtr<FDragDropOperation> MakeDrag(const TArray<AActor*>& Actors);
}
