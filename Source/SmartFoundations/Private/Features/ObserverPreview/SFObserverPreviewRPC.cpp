// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Core/Net/SFRCO.h"
#include "Engine/World.h"
#include "FGPlayerController.h"
#include "GameFramework/Pawn.h"
#include "Features/ObserverPreview/SFObserverPreviewSubsystem.h"

void USFRCO::Server_SubmitObserverPreview_Implementation(const FSFObserverPreviewSnapshot& Snapshot)
{
    if (auto* Controller = Cast<AFGPlayerController>(GetOuter()))
        if (auto* Preview = Controller->GetWorld()->GetSubsystem<USFObserverPreviewSubsystem>())
            Preview->Relay(Controller, Snapshot);
}

void USFRCO::Client_ReceiveObserverPreview_Implementation(int32 BuilderPreviewId, APawn* BuilderPawn, const FSFObserverPreviewSnapshot& Snapshot)
{
    if (auto* Controller = Cast<AFGPlayerController>(GetOuter()))
        if (auto* Preview = Controller->GetWorld()->GetSubsystem<USFObserverPreviewSubsystem>())
            Preview->Receive(BuilderPreviewId, BuilderPawn, Snapshot);
}
