// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

class AFGBuildablePassthrough;
class UFGConnectionComponent;
class UWorld;

namespace SFPipePassthroughLink
{
    /** Register both native owners so removing the pipe releases this exact face. */
    bool TryRegister(AFGBuildablePassthrough* Hole, bool bTop, UFGConnectionComponent* Port);
    /** Recover older one-sided attachments once both owners have finished loading. */
    void RegisterWorld(UWorld* World);
}
