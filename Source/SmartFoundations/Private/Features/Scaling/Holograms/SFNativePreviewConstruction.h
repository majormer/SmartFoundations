// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#include "Hologram/FGHologram.h"

namespace SFNativePreviewConstruction
{
	/** Construct one mesh-only cell through its native recipe, preserving the family's selected geometry. */
	AActor* ConstructCell(AFGHologram& Preview, AFGHologram& Parent, FName ChildName,
		void (*SyncSelection)(AFGHologram*, AFGHologram*), TArray<AActor*>& OutChildren, FNetConstructionID ConstructionID);
}
