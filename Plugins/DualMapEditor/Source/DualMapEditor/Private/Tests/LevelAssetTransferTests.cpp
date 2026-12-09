#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Components/StaticMeshComponent.h"
#include "DragAndDrop/ExportTextDragDropOp.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/Selection.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelAssetTransfer.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SLevelAssetPreview.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAssetTransferTest, "DualMapEditor.Preview.Transfer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelAssetTransferTest::RunTest(const FString& Parameters)
{
    TArray<UPackage*> DirtyWorlds;
    FEditorFileUtils::GetDirtyWorldPackages(DirtyWorlds);
    if (!DirtyWorlds.IsEmpty())
    {
        AddError(TEXT("Run the transfer test in an editor without unsaved maps."));
        return false;
    }
    const FString OriginalMap = GEditor->GetEditorWorldContext().World()->GetPackage()->GetName();
    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Root = TEXT("/DualMapTransfer") + Suffix + TEXT("/");
    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() /
        TEXT("Automation/DualMapTransfer") / Suffix) + TEXT("/");
    if (!IFileManager::Get().MakeDirectory(*Directory, true)) { return false; }
    FPackageName::RegisterMountPoint(Root, Directory);
    ON_SCOPE_EXIT
    {
        FAutomationEditorCommonUtils::CreateNewMap();
        if (FPackageName::DoesPackageExist(OriginalMap))
        {
            FEditorFileUtils::LoadMap(OriginalMap, false, false);
        }

        const uint64 CleanupFrame = GFrameCounter + 2;
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Root, Directory, CleanupFrame]()
        {
            if (GFrameCounter < CleanupFrame) { return false; }
            FPackageName::UnRegisterMountPoint(Root, Directory);
            IFileManager::Get().DeleteDirectory(*Directory, false, true);
            return true;
        }));
    };

    const FName FirstTag(TEXT("DualMapFirst"));
    const FName SecondTag(TEXT("DualMapSecond"));
    const FRotator Rotation(13., 27., -11.);
    const FVector Scale(1.2, 0.75, 1.8);
    const FVector FirstLocation(126., -347., 89.);
    const FVector Offset(-65., 189., 212.);
    const TCHAR* MeshPath = TEXT("/Engine/BasicShapes/Cube.Cube");
    const TCHAR* MaterialPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");

    UWorld* Source = FAutomationEditorCommonUtils::CreateNewMap();
    UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, MeshPath);
    UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, MaterialPath);
    if (!TestNotNull(TEXT("Mesh fixture"), Mesh) || !TestNotNull(TEXT("Material fixture"), Material)) { return false; }
    UPackage* BlueprintPackage = CreatePackage(*(Root + TEXT("BP_Prop")));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
        AStaticMeshActor::StaticClass(), BlueprintPackage, TEXT("BP_Prop"), BPTYPE_Normal);
    if (!TestTrue(TEXT("Blueprint fixture"), Blueprint && Blueprint->GeneratedClass)) { return false; }
    FSavePackageArgs SaveArgs;
    SaveArgs.TopLevelFlags = RF_Standalone;
    if (!TestTrue(TEXT("Save Blueprint fixture"), UPackage::SavePackage(
        BlueprintPackage, Blueprint, *(Directory / TEXT("BP_Prop.uasset")), SaveArgs))) { return false; }
    const FString BlueprintClassPath = Blueprint->GeneratedClass->GetPathName();
    auto SpawnMesh = [&](FName Tag, const FVector& Location)
    {
        UClass* ActorClass = Tag == FirstTag ? Blueprint->GeneratedClass.Get() : AStaticMeshActor::StaticClass();
        AStaticMeshActor* Actor = Source->SpawnActor<AStaticMeshActor>(ActorClass);
        Actor->Tags.Add(Tag);
        Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
        Actor->GetStaticMeshComponent()->SetMaterial(0, Material);
        Actor->SetActorTransform(FTransform(Rotation, Location, Scale));
        return Actor;
    };
    AActor* FirstSource = SpawnMesh(FirstTag, FirstLocation);
    SpawnMesh(SecondTag, FirstLocation + Offset);
    SpawnMesh(TEXT("DualMapExcluded"), FVector::ZeroVector)->SetOwner(FirstSource);
    const FString SourceFile = Directory / TEXT("Source.umap");
    if (!TestTrue(TEXT("Save source fixture"), FEditorFileUtils::SaveMap(Source, SourceFile))) { return false; }
    TArray<uint8> BytesBefore;
    if (!FFileHelper::LoadFileToArray(BytesBefore, *SourceFile)) { return false; }

    UWorld* Destination = FAutomationEditorCommonUtils::CreateNewMap();
    AStaticMeshActor* InitialSelection = Destination->SpawnActor<AStaticMeshActor>();
    GEditor->SelectActor(InitialSelection, true, true);
    TStrongObjectPtr<UWorld> SourceAsset(LoadObject<UWorld>(nullptr, *(Root + TEXT("Source.Source"))));
    if (!TestNotNull(TEXT("Source asset"), SourceAsset.Get())) { return false; }
    TSharedPtr<SLevelAssetPreview> Preview = SNew(SLevelAssetPreview);
    if (!TestTrue(TEXT("Load a separate preview instance"), Preview->OpenMap(FAssetData(SourceAsset.Get())))) { return false; }
    TArray<AActor*> Selection;
    AActor* LinkedSource = nullptr;
    for (AActor* Actor : Preview->GetPreviewWorld()->GetCurrentLevel()->Actors)
    {
        if (IsValid(Actor) && (Actor->ActorHasTag(FirstTag) || Actor->ActorHasTag(SecondTag))) { Selection.Add(Actor); }
        if (IsValid(Actor) && Actor->ActorHasTag(TEXT("DualMapExcluded"))) { LinkedSource = Actor; }
    }
    if (!TestEqual(TEXT("Source instances"), Selection.Num(), 2)) { return false; }
    Preview->SetSel(Selection);
    FString ClipboardBefore;
    FPlatformApplicationMisc::ClipboardPaste(ClipboardBefore);
    FString Text;
    if (!TestNotNull(TEXT("Actor with scene reference"), LinkedSource)) { return false; }
    TestFalse(TEXT("World-bound property reference is rejected"), LevelAssetTransfer::ExportSel({LinkedSource}, Text));
    if (!TestTrue(TEXT("Export preview selection"), LevelAssetTransfer::ExportSel(Preview->SelActors(), Text))) { return false; }
    const TSharedPtr<FDragDropOperation> Drag = LevelAssetTransfer::MakeDrag(Selection);
    if (!TestTrue(TEXT("Native viewport drag payload"), Drag.IsValid() && Drag->IsOfType<FExportTextDragDropOp>())) { return false; }
    TestFalse(TEXT("Invalid selection cannot copy"), LevelAssetTransfer::ClipCopy({InitialSelection}));
    FString ClipboardAfter;
    FPlatformApplicationMisc::ClipboardPaste(ClipboardAfter);
    TestTrue(TEXT("Drag and rejected copy preserve clipboard"), ClipboardAfter == ClipboardBefore);
    TestTrue(TEXT("Keep editor selection"), GEditor->GetSelectedActorCount() == 1 && InitialSelection->IsSelected());
    TestFalse(TEXT("Source actors stay locally selected"), Selection[0]->IsSelected() || Selection[1]->IsSelected());
    TestFalse(TEXT("Read-only source asset"), SourceAsset->GetPackage()->IsDirty());

    {
        UWorld* PreviewWorld = Preview->GetPreviewWorld();
        ULevel* OriginalLevel = PreviewWorld->GetCurrentLevel();
        bool bLoaded = false;
        const FVector StreamOffset(3000., 0., 0.);
        ULevelStreamingDynamic* Extra = ULevelStreamingDynamic::LoadLevelInstance(PreviewWorld, Root + TEXT("Source"),
            StreamOffset, FRotator::ZeroRotator, bLoaded, FString(), nullptr, true);
        if (!TestTrue(TEXT("Load a second instance with duplicate actor names"), Extra && bLoaded)) { return false; }
        PreviewWorld->FlushLevelStreaming(EFlushLevelStreamingType::Full);
        ON_SCOPE_EXIT
        {
            Extra->SetIsRequestingUnloadAndRemoval(true);
            PreviewWorld->FlushLevelStreaming(EFlushLevelStreamingType::Full);
        };
        if (!TestNotNull(TEXT("Second streaming level"), Extra->GetLoadedLevel())) { return false; }
        AActor* ExtraFirst = nullptr;
        AActor* ExtraLinked = nullptr;
        for (AActor* Actor : Extra->GetLoadedLevel()->Actors)
        {
            if (!IsValid(Actor)) { continue; }
            if (Actor->ActorHasTag(FirstTag)) { ExtraFirst = Actor; }
            if (Actor->ActorHasTag(TEXT("DualMapExcluded"))) { ExtraLinked = Actor; }
        }
        if (!TestNotNull(TEXT("Extra source actor"), ExtraFirst) || !TestNotNull(TEXT("Extra actor with scene reference"), ExtraLinked)) { return false; }
        FString MixedText;
        TestTrue(TEXT("Can copy from a noncurrent source sublevel"), LevelAssetTransfer::ExportSel({ExtraFirst}, MixedText));
        TestTrue(TEXT("Single-sublevel export restores the preview level"), PreviewWorld->GetCurrentLevel() == OriginalLevel);
        TestFalse(TEXT("Rejects the entire mixed export when one reference is invalid"), LevelAssetTransfer::ExportSel({Selection[0], ExtraLinked}, MixedText));
        TestTrue(TEXT("Failed export leaves no partial payload and restores preview level"), MixedText.IsEmpty() && PreviewWorld->GetCurrentLevel() == OriginalLevel);
        AActor* OriginalFirst = Selection[0]->ActorHasTag(FirstTag) ? Selection[0] : Selection[1];
        if (!TestTrue(TEXT("Copy same-named actors from two instances"), LevelAssetTransfer::ExportSel({OriginalFirst, ExtraFirst}, MixedText))) { return false; }
        TestTrue(TEXT("Mixed export restores the active preview level"), PreviewWorld->GetCurrentLevel() == OriginalLevel);
        GEditor->edactPasteSelected(Destination, false, false, false, &MixedText);
        TArray<AActor*> MixedPaste;
        GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(MixedPaste);
        TestEqual(TEXT("Both source levels survive native paste"), MixedPaste.Num(), 2);
        bool bOriginal = false, bOffset = false;
        for (AActor* Actor : MixedPaste)
        {
            bOriginal |= Actor->GetActorLocation().Equals(FirstLocation, .01);
            bOffset |= Actor->GetActorLocation().Equals(FirstLocation + StreamOffset, .01);
            Destination->EditorDestroyActor(Actor, false);
        }
        TestTrue(TEXT("Same-named actors preserve distinct streaming world positions"), bOriginal && bOffset);
    }

    auto CheckInstances = [&](const TArray<AActor*>& Actors, bool bCheckLocation)
    {
        AStaticMeshActor* First = nullptr;
        AStaticMeshActor* Second = nullptr;
        for (AActor* Actor : Actors)
        {
            if (Actor->ActorHasTag(FirstTag)) { First = Cast<AStaticMeshActor>(Actor); }
            if (Actor->ActorHasTag(SecondTag)) { Second = Cast<AStaticMeshActor>(Actor); }
            TestFalse(TEXT("Unselected source excluded"), Actor->ActorHasTag(TEXT("DualMapExcluded")));
        }
        if (!TestNotNull(TEXT("First instance"), First) || !TestNotNull(TEXT("Second instance"), Second)) { return; }
        TestEqual(TEXT("Blueprint instance class"), First->GetClass()->GetPathName(), BlueprintClassPath);
        for (AStaticMeshActor* Actor : {First, Second})
        {
            UStaticMesh* InstanceMesh = Actor->GetStaticMeshComponent()->GetStaticMesh();
            TestTrue(TEXT("Mesh asset"), InstanceMesh && InstanceMesh->GetPathName() == MeshPath);
            UMaterialInterface* InstanceMaterial = Actor->GetStaticMeshComponent()->GetMaterial(0);
            TestTrue(TEXT("Material override"), InstanceMaterial && InstanceMaterial->GetPathName() == MaterialPath);
            TestTrue(TEXT("Rotation and scale"), Actor->GetActorRotation().Equals(Rotation, 0.001) && Actor->GetActorScale3D().Equals(Scale, 0.001));
        }
        TestTrue(TEXT("Relative placement"), (Second->GetActorLocation() - First->GetActorLocation()).Equals(Offset, 0.001));
        if (bCheckLocation) { TestTrue(TEXT("Original paste location"), First->GetActorLocation().Equals(FirstLocation, 0.001)); }
    };
    GEditor->edactPasteSelected(Destination, false, false, false, &Text);
    TArray<AActor*> Pasted;
    GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(Pasted);
    TestEqual(TEXT("Native paste count"), Pasted.Num(), 2);
    CheckInstances(Pasted, true);
    const TSharedPtr<FExportTextDragDropOp> NativeDrag = StaticCastSharedPtr<FExportTextDragDropOp>(Drag);
    TGuardValue<FVector> RestoreClick(GEditor->ClickLocation, FVector(420., 820., 120.));
    const TArray<AActor*> Dropped = GEditor->AddExportTextActors(NativeDrag->ActorExportText, true);
    TestEqual(TEXT("Native viewport import count"), Dropped.Num(), 2);
    CheckInstances(Dropped, false);
    for (AActor* Actor : Dropped) { Actor->Tags.Add(TEXT("DualMapDropped")); }

    Preview.Reset();
    SourceAsset.Reset();
    const FString DestinationFile = Directory / TEXT("Destination.umap");
    if (!TestTrue(TEXT("Save transferred instances"), FEditorFileUtils::SaveMap(Destination, DestinationFile))) { return false; }
    FAutomationEditorCommonUtils::CreateNewMap();
    if (!TestTrue(TEXT("Reload saved destination"), FEditorFileUtils::LoadMap(DestinationFile, false, false))) { return false; }
    TArray<AActor*> ReloadedPaste, ReloadedDrop;
    for (TActorIterator<AStaticMeshActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
    {
        if (It->ActorHasTag(FirstTag) || It->ActorHasTag(SecondTag))
        {
            (It->ActorHasTag(TEXT("DualMapDropped")) ? ReloadedDrop : ReloadedPaste).Add(*It);
        }
    }
    TestEqual(TEXT("Saved paste count"), ReloadedPaste.Num(), 2);
    TestEqual(TEXT("Saved drag count"), ReloadedDrop.Num(), 2);
    CheckInstances(ReloadedPaste, true);
    CheckInstances(ReloadedDrop, false);
    TArray<uint8> BytesAfter;
    TestTrue(TEXT("Source map on disk is identical"), FFileHelper::LoadFileToArray(BytesAfter, *SourceFile) && BytesBefore == BytesAfter);
    return true;
}

#endif
