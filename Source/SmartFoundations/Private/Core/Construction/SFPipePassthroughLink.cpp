// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Core/Construction/SFPipePassthroughLink.h"
#include "Buildables/FGBuildablePassthrough.h"
#include "Buildables/FGBuildablePipeBase.h"
#include "Buildables/FGBuildablePipeline.h"
#include "FGPipeConnectionComponent.h"
#include "Patching/NativeHookManager.h"
#include "UObject/UnrealType.h"

bool SFPipePassthroughLink::TryRegister(AFGBuildablePassthrough* Hole, bool bTop, UFGConnectionComponent* Port)
{
    if (!IsValid(Hole) || !IsValid(Port) || !Hole->HasAuthority()) return false;
    AFGBuildablePipeBase* Pipe = Cast<AFGBuildablePipeBase>(Port->GetOwner());
    if (!IsValid(Pipe) || Pipe->GetWorld() != Hole->GetWorld() || !Pipe->HasAuthority()) return false;
    const int32 End = Port == Pipe->GetConnection0() ? 0 : Port == Pipe->GetConnection1() ? 1 : INDEX_NONE;
    if (End == INDEX_NONE) return false;

    const auto Face = [&](bool Top)
    {
        return Top ? Hole->GetTopSnappedConnection<UFGConnectionComponent>()
                   : Hole->GetBottomSnappedConnection<UFGConnectionComponent>();
    };
    UFGConnectionComponent* Current = Face(bTop);
    if ((Current && Current != Port) || Face(!bTop) == Port) return false;
    const auto AttachFace = [&]()
    {
        if (Current == Port) return true;
        if (bTop) Hole->SetTopSnappedConnection(Port);
        else Hole->SetBottomSnappedConnection(Port);
        return Face(bTop) == Port;
    };
    // Hypertube construction shares this caller and uses its native face setter.
    if (!Pipe->IsA<AFGBuildablePipeline>()) return AttachFace();

    // The public accessor returns a copy. The native saved array is indexed
    // by pipe end, independently of whether it uses the top or bottom face.
    static const FArrayProperty* Property = FindFProperty<FArrayProperty>(
        AFGBuildablePipeBase::StaticClass(), TEXT("mSnappedPassthroughs"));
    static const FObjectPropertyBase* Element = Property ? CastField<FObjectPropertyBase>(Property->Inner) : nullptr;
    if (!Element || Element->PropertyClass != AFGBuildablePassthrough::StaticClass()) return false;
    FScriptArrayHelper Ends(Property, Property->ContainerPtrToValuePtr<void>(Pipe));
    if (Ends.IsValidIndex(End))
    {
        UObject* Mounted = Element->GetObjectPropertyValue(Ends.GetRawPtr(End));
        if (Mounted && Mounted != Hole) return false;
        if (Mounted == Hole && Current == Port) return true;
    }
    if (!AttachFace()) return false;
    if (Ends.Num() < 2) Ends.Resize(2);
    Element->SetObjectPropertyValue(Ends.GetRawPtr(End), Hole);
    return true;
}

void SFPipePassthroughLink::RestoreSavedEnds(AFGBuildablePassthrough* Hole)
{
    if (!IsValid(Hole) || !Hole->HasAuthority()) return;
    for (bool Top : {false, true})
    {
        UFGConnectionComponent* Port = Top ? Hole->GetTopSnappedConnection<UFGConnectionComponent>()
                                          : Hole->GetBottomSnappedConnection<UFGConnectionComponent>();
        if (IsValid(Port) && Cast<AFGBuildablePipeline>(Port->GetOwner())) TryRegister(Hole, Top, Port);
    }
}

void SFPipePassthroughLink::RegisterLoadHook()
{
#if !WITH_EDITOR
    SUBSCRIBE_METHOD_VIRTUAL_AFTER(AFGBuildable::PostLoadGame_Implementation,
        GetMutableDefault<AFGBuildablePassthrough>(),
        [](AFGBuildable* Building, int32, int32)
        {
            if (auto* Hole = Cast<AFGBuildablePassthrough>(Building)) RestoreSavedEnds(Hole);
        });
#endif
}
