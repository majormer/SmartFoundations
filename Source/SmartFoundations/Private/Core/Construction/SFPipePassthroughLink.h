// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

class AFGBuildablePassthrough;
class UFGConnectionComponent;

namespace SFPipePassthroughLink
{
    /** Register both native owners so removing the pipe releases this exact face. */
    bool TryRegister(AFGBuildablePassthrough* Hole, bool bTop, UFGConnectionComponent* Port);
    /** Recover the pipe end from an older saved hole's exact face reference. */
    void RestoreSavedEnds(AFGBuildablePassthrough* Hole);
    void RegisterLoadHook();
}
