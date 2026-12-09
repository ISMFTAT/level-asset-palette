#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Components/LightComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/PointLight.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SLevelAssetPreview.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelAssetSublevelTest, "DualMapEditor.AssetPalette.SublevelEnvironment",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelAssetSublevelTest::RunTest(const FString&)
{
    TArray<UPackage*> DirtyWorlds;
    FEditorFileUtils::GetDirtyWorldPackages(DirtyWorlds);
    if (DirtyWorlds.Num()) { AddError(TEXT("Run the sublevel test with clean maps.")); return false; }
    const FString Original = GEditor->GetEditorWorldContext().World()->GetPackage()->GetName();
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Root = TEXT("/PaletteStreaming") + Id + TEXT("/");
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/PaletteStreaming") / Id) + TEXT("/");
    if (!IFileManager::Get().MakeDirectory(*Dir, true)) { return false; }
    FPackageName::RegisterMountPoint(Root, Dir);
    ON_SCOPE_EXIT
    {
        FAutomationEditorCommonUtils::CreateNewMap();
        if (FPackageName::DoesPackageExist(Original)) { FEditorFileUtils::LoadMap(Original, false, false); }
        FPackageName::UnRegisterMountPoint(Root, Dir);
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    };
    const FVector Local(74., -21., 55.);
    const FTransform LevelTransform(FRotator(0, 45, 0), FVector(1250., -425., 90.));
    for (FString Name : {FString(TEXT("Visible")), FString(TEXT("Hidden"))})
    {
        UWorld* Child = FAutomationEditorCommonUtils::CreateNewMap();
        APointLight* Light = Child->SpawnActor<APointLight>(Local, FRotator::ZeroRotator);
        if (!TestNotNull(TEXT("Child light fixture"), Light)) { return false; }
        Light->Tags.Add(FName(*Name));
        if (!TestTrue(TEXT("Saved child fixture"), FEditorFileUtils::SaveMap(Child, Dir / (Name + TEXT(".umap"))))) { return false; }
    }
    UWorld* Parent = FAutomationEditorCommonUtils::CreateNewMap();
    for (FString Name : {FString(TEXT("Visible")), FString(TEXT("Hidden"))})
    {
        ULevelStreaming* Streaming = NewObject<ULevelStreamingAlwaysLoaded>(Parent);
        Streaming->SetWorldAssetByPackageName(FName(*(Root + Name)));
        Streaming->LevelTransform = LevelTransform;
        Streaming->SetShouldBeVisibleInEditor(Name == TEXT("Visible"));
        Parent->AddStreamingLevel(Streaming);
    }
    if (!TestTrue(TEXT("Saved root fixture"), FEditorFileUtils::SaveMap(Parent, Dir / TEXT("Parent.umap")))) { return false; }
    FAutomationEditorCommonUtils::CreateNewMap();
    TSharedRef<SLevelAssetPreview> Preview = SNew(SLevelAssetPreview);
    auto Open = [&](const FString& Name)
    {
        UWorld* Asset = LoadObject<UWorld>(nullptr, *(Root + Name + TEXT(".") + Name));
        return Asset && Preview->OpenMap(FAssetData(Asset));
    };
    auto FindLight = [&](FName Tag) -> APointLight*
    {
        for (ULevel* Level : Preview->GetPreviewWorld()->GetLevels())
        {
            for (AActor* Actor : Level->Actors)
            {
                if (IsValid(Actor) && Actor->ActorHasTag(Tag)) { return Cast<APointLight>(Actor); }
            }
        }
        return nullptr;
    };
    if (!TestTrue(TEXT("Opened root with two declared children"), Open(TEXT("Parent")))) { return false; }
    APointLight* Visible = FindLight(TEXT("Visible"));
    if (!TestNotNull(TEXT("Visible child lighting is part of the rendered world"), Visible)) { return false; }
    TestTrue(TEXT("Transformed child lighting is registered"),
        Visible->GetLightComponent()->IsRegistered() && Visible->GetActorLocation().Equals(LevelTransform.TransformPosition(Local), .01));
    TestNull(TEXT("Hidden child light excluded"), FindLight(TEXT("Hidden")));
    if (!TestTrue(TEXT("Switched to another source"), Open(TEXT("Hidden")))) { return false; }
    TestNull(TEXT("Previous visible child unloaded"), FindLight(TEXT("Visible")));
    APointLight* Switched = FindLight(TEXT("Hidden"));
    TestTrue(TEXT("New source has its original light transform"), Switched && Switched->GetActorLocation().Equals(Local, .01));
    return true;
}

#endif
