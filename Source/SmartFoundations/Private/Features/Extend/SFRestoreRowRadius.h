// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

class AFGHologram;
struct FSFCounterState;

/** Radius of the restored base row in centimeters. Zero means the replay has no measurable circular arc. */
float GetRestoredBaseRowRadius(const AFGHologram* ParentHologram, const FSFCounterState& State);
