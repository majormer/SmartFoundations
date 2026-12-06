// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

/**
 * SFExtendWiringService Implementation
 *
 * Post-build connection wiring for EXTEND. Methods moved verbatim from SFExtendService
 * (slice E2); they operate on the owning service shared registry maps via ExtendService->
 * (friended). Subsystem references use this service own Subsystem back-ref. Behavior is
 * identical to the pre-split version. Impl split across SFExtendWiringService*.cpp by unit.
 */

#include "Features/Extend/SFExtendWiringService.h"
#include "Features/Extend/SFExtendWiringServiceImpl.h"

USFExtendWiringService::USFExtendWiringService()
{
}

void USFExtendWiringService::Initialize(USFSubsystem* InSubsystem, USFExtendService* InExtendService)
{
    Subsystem = InSubsystem;
    ExtendService = InExtendService;
    UE_LOG(LogSmartExtend, VeryVerbose, TEXT("SFExtendWiringService initialized"));
}

void USFExtendWiringService::Shutdown()
{
    ExtendService = nullptr;
    Subsystem.Reset();
    UE_LOG(LogSmartExtend, VeryVerbose, TEXT("SFExtendWiringService shutdown"));
}

// ==================== E-chain wiring (slice E2a) ====================

void USFExtendWiringService::ClearConnectionWiringMaps()
{
    // Clear the actors recorded for post-build wiring.
    ExtendService->BuiltConveyorsByChain.Empty();
    ExtendService->BuiltDistributorsByChain.Empty();
    ExtendService->BuiltJunctionsByChain.Empty();
    ExtendService->BuiltPipesByChain.Empty();
    ExtendService->BuiltChainIsInputMap.Empty();
    ExtendService->BuiltPipeChainIsInputMap.Empty();

    // Clear power pole wiring data (Issue #229)
    ExtendService->PowerPoleWiringData.Empty();

    // Clear source distributor/junction tracking maps
    ExtendService->SourceDistributorsByChain.Empty();
    ExtendService->SourceJunctionsByChain.Empty();

    // Clear distributor connector name map (used by Construct() to find correct output)
    ExtendService->DistributorConnectorNameByChain.Empty();
}

void USFExtendWiringService::ConnectAllChainElements(AFGBuildableFactory* NewFactory)
{
    // Preserve the Blueprint notification API. The complete captured graph is
    // always applied once by the operation after native returned-output adoption
    // and payment. An early or repeated Blueprint notification owns no effects.
}
