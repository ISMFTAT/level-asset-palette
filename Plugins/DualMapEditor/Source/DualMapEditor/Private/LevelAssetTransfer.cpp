#include "LevelAssetTransfer.h"

#include "DragAndDrop/ExportTextDragDropOp.h"
#include "Engine/Brush.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Engine/LevelScriptActor.h"
#include "GameFramework/DefaultPhysicsVolume.h"
#include "GameFramework/WorldSettings.h"
#include "Editor/GroupActor.h"
#include "Exporters/Exporter.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 5
#include "Exporters/ExportTextContainer.h"
#include "UObject/StrongObjectPtr.h"
#endif
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ScopeExit.h"
#include "UnrealExporter.h"
#include "UObject/Package.h"
#include "UObject/PropertyPortFlags.h"

namespace
{
    bool HasActorRef(FStringView Fields, ULevel& Level)
    {
        int32 Start = 0, End = 0;
        while (Fields.FindChar('\'', Start))
        {
            Fields.RightChopInline(Start + 1);
            if (!Fields.FindChar('\'', End)) { break; }
            FStringView Path = Fields.Left(End);
            Fields.RightChopInline(End + 1);
            if (Path.IsEmpty() || Path.StartsWith('/')) { continue; }
            int32 Dot = 0;
            if (Path.FindChar('.', Dot)) { Path.LeftInline(Dot); }
            if (Path.Len() >= NAME_SIZE) { continue; }
            const FName RootName(Path, FNAME_Find);
            if (!RootName.IsNone() && FindObjectFast<AActor>(&Level, RootName)) { return true; }
        }
        return false;
    }

    void RemapName(FString& Header, const TCHAR* Field, const AActor* Actor, const TMap<const AActor*, FName>& Names)
    {
        if (!Actor) { return; }
        const FName* Name = Names.Find(Actor);
        if (Name && *Name == Actor->GetFName()) { return; }
        const FString Prefix = FString::Printf(TEXT(" %s="), Field);
        const FString Original = Prefix + Actor->GetName() + TEXT(" ");
        const FString Replacement = Name ? Prefix + Name->ToString() + TEXT(" ") : FString(TEXT(" "));
        Header.ReplaceInline(*Original, *Replacement, ESearchCase::CaseSensitive);
    }

    bool FixCopyText(FString& Text, ULevel& Level, const TArray<AActor*>& Actors, const TMap<const AActor*, FName>& Names)
    {
        const FString MapPrefix = Level.GetOutermost()->GetName() + TEXT(".");
        int32 NumActorsOut = 0;
        TArray<FString> Lines;
        Text.ParseIntoArrayLines(Lines, false);
        for (FString& Line : Lines)
        {
            FStringView Fields = FStringView(Line).TrimStart();
            const bool bActorHeader = Fields.StartsWith(TEXT("Begin Actor "));
            if (bActorHeader || Fields.StartsWith(TEXT("Begin Object ")))
            {
                const int32 PathIdx = Fields.Find(TEXT(" ExportPath="));
                if (PathIdx != INDEX_NONE) { Fields.LeftInline(PathIdx); }
            }

            if (Fields.Contains(MapPrefix) || Fields.Contains(TEXT(":PersistentLevel.")) ||
                Fields.Contains(TEXT("/Engine/Transient.")) || HasActorRef(Fields, Level))
            {
                return false;
            }
            if (bActorHeader)
            {
                ++NumActorsOut;
                FName SourceName;
                if (!FParse::Value(*Line, TEXT("Name="), SourceName)) { return false; }
                const AActor* Actor = FindObjectFast<AActor>(&Level, SourceName);
                if (!Actor || !Names.Contains(Actor)) { return false; }

                RemapName(Line, TEXT("Name"), Actor, Names);
                RemapName(Line, TEXT("ParentActor"), Actor->GetAttachParentActor(), Names);
                RemapName(Line, TEXT("GroupActor"), Actor->GroupActor, Names);
            }
        }
        Text = FString::Join(Lines, LINE_TERMINATOR);
        return NumActorsOut == Actors.Num();
    }

    class FPreviewActorDrag final : public FExportTextDragDropOp
    {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 5
        FDelegateHandle OnConstructed;
        TArray<TStrongObjectPtr<UExportTextContainer>> DropPayloads;

        void HoldDropPayload(UObject* Object)
        {
            if (IsInGameThread() && Object->GetClass() == UExportTextContainer::StaticClass() && Object->GetOuter() == GetTransientPackage())
            {
                DropPayloads.Emplace(static_cast<UExportTextContainer*>(Object));
            }
        }
#endif
    public:
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 5
        virtual ~FPreviewActorDrag() override
        {
            FCoreUObjectDelegates::OnObjectConstructed.Remove(OnConstructed);
        }
#endif
        static TSharedRef<FPreviewActorDrag> FromText(FString&& Text, int32 Count)
        {
            TSharedRef<FPreviewActorDrag> Drag = MakeShared<FPreviewActorDrag>();
            Drag->ActorExportText = MoveTemp(Text);
            Drag->NumActors = Count;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 5
            Drag->OnConstructed = FCoreUObjectDelegates::OnObjectConstructed.AddSP(Drag, &FPreviewActorDrag::HoldDropPayload);
#endif
            Drag->Construct();
            return Drag;
        }
    };
}

bool LevelAssetTransfer::CanTransfer(const AActor* Actor)
{
    return IsValid(Actor) && Actor->GetWorld() && Actor->GetWorld()->WorldType == EWorldType::EditorPreview
        && Actor->GetLevel() && Actor != Actor->GetLevel()->GetDefaultBrush()
        && !Actor->IsA<AWorldSettings>() && !Actor->IsA<ADefaultPhysicsVolume>()
        && !Actor->IsA<ALevelScriptActor>() && !Actor->IsA<AGroupActor>() && !Actor->IsChildActor();
}

bool LevelAssetTransfer::ExportSel(const TArray<AActor*>& Actors, FString& Out)
{
    Out.Reset();
    if (Actors.IsEmpty() || !IsValid(Actors[0])) { return false; }
    UWorld* World = Actors[0]->GetWorld();
    TMap<ULevel*, TArray<AActor*>> ByLevel;
    TMap<const AActor*, FName> Names;
    TSet<FName> Used;
    for (AActor* Actor : Actors)
    {
        if (!CanTransfer(Actor) || Actor->GetWorld() != World || !Actor->ShouldExport()) { return false; }
        ByLevel.FindOrAdd(Actor->GetLevel()).AddUnique(Actor);
        for (const AActor* Identity : {Actor, Actor->GroupActor.Get()})
        {
            if (!Identity || Names.Contains(Identity)) { continue; }
            FName Name = Identity->GetFName();
            while (Used.Contains(Name)) { Name = FName(Name, Name.GetNumber() + 1); }
            Names.Add(Identity, Name);
            Used.Add(Name);
        }
    }

    ULevel* Prev = World->GetCurrentLevel();
    ON_SCOPE_EXIT { World->SetCurrentLevel(Prev); };
    FString Buf;
    for (const auto& Grp : ByLevel)
    {
        World->SetCurrentLevel(Grp.Key);
        if (!World->GetModel()) { return false; }
        const FSelectedActorExportObjectInnerContext Ctx(Grp.Value);
        FStringOutputDevice Text;
        if (!UExporter::ExportToOutputDevice(&Ctx, World, nullptr, Text, TEXT("copy"), 0,
            PPF_DeepCompareInstances | PPF_ExportsNotFullyQualified) || !FixCopyText(Text, *Grp.Key, Grp.Value, Names))
        {
            return false;
        }
        Buf += Text;
        Buf += LINE_TERMINATOR;
    }
    Out = MoveTemp(Buf);
    return true;
}

bool LevelAssetTransfer::ClipCopy(const TArray<AActor*>& Actors)
{
    FString Text;
    if (!ExportSel(Actors, Text)) { return false; }
    FPlatformApplicationMisc::ClipboardCopy(*Text);
    return true;
}

TSharedPtr<FDragDropOperation> LevelAssetTransfer::MakeDrag(const TArray<AActor*>& Actors)
{
    FString Text;
    if (!ExportSel(Actors, Text)) { return nullptr; }

    return FPreviewActorDrag::FromText(MoveTemp(Text), Actors.Num());
}
