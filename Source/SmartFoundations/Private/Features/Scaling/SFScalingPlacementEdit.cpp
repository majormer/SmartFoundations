// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Subsystem/SFSubsystem.h"
#include "Features/Extend/Net/SFExtendAuthorityScope.h"
#include "Holograms/Adapters/ISFHologramAdapter.h"
#include "Services/SFGridSpawnerService.h"
#include "Subsystem/SFPlacementPanelContext.h"

void USFSubsystem::ApplyPlacementEdit(const FSFCounterState& NewState)
{
	ApplyPlacementEdit(NewState, GetActiveHologram());
}

void USFSubsystem::ApplyPlacementEdit(const FSFCounterState& NewState, const AFGHologram* EditingParent)
{
	const FSFCounterState& Applied = GetCounterState();
	// Equals tolerates rounding for display. A player's explicit rotation edit is exact.
	if (NewState.RotationZ == Applied.RotationZ && NewState.Equals(Applied)
		&& EditingParent && EditingParent == GetActiveHologram()
		&& CurrentAdapter && CurrentAdapter->GetHologram().Get() == EditingParent
		&& !ShouldSuppressNormalGridChildren() && !IsWalkModeActive()
		&& !FSFExtendAuthorityScope::IsActive(this) && FSFPlacementPanelContext(*this).bScaling)
	{
		return;
	}
	CommitCounterState(NewState, NewState.GridCounters != Applied.GridCounters);
}

ESFLatchedTransformMode USFSubsystem::GetEffectiveScalingAdjustment() const
{
	if (bSpacingModeActive) return ESFLatchedTransformMode::Spacing;
	if (bStepsModeActive) return ESFLatchedTransformMode::Steps;
	if (bStaggerModeActive) return ESFLatchedTransformMode::Stagger;
	if (bRotationModeActive) return ESFLatchedTransformMode::Rotation;
	return ESFLatchedTransformMode::None;
}

bool USFSubsystem::ApplyPlacementValueAdjust(int32 Steps, int32 Direction, bool bUseAxisOverride, ESFScaleAxis Axis, int32 AxisSign)
{
	// Resolving a modal key also selects its axis in the input state. Commit that selection with its value.
	FSFCounterState Edit = CounterState;
	const auto Result = GridStateService->DispatchValueAdjust(Edit, Steps, Direction,
		GetEffectiveScalingAdjustment(), bRecipeModeActive,
		CachedScrollIncrements, bUseAxisOverride, Axis, AxisSign);
	if (Result == USFGridStateService::EValueAdjustResult::CountersChanged)
	{
		ApplyPlacementEdit(Edit);
		return true;
	}
	if (Result == USFGridStateService::EValueAdjustResult::RecipeChanged)
	{
		if (Direction > 0) { CycleRecipeForward(Steps); }
		else { CycleRecipeBackward(Steps); }
		return true;
	}
	return false;
}

void USFSubsystem::CommitCounterState(const FSFCounterState& NewState, bool bReconcileGridSize)
{
	// Push to service if available
	if (GridStateService)
	{
		GridStateService->UpdateCounterState(NewState);
	}

	// Keep local state in sync (Phase 1 source for getters and HUD)
	CounterState = NewState;

	// Mirror GridCounters for legacy API compatibility (non-const ref accessor required)
	GridCounters = CounterState.GridCounters;  // Sync deprecated mirror

    // [MP-AUTH] Transaction counters never rebuild the host's preview or change its HUD/latch.
    if (FSFExtendAuthorityScope::IsActive(this)) return;

	// Refresh HUD immediately
	UpdateCounterDisplay();

	// Scaled Extend (Issue #265): Notify extend service when modal values change
	// This handles spacing, steps, rotation adjustments via DispatchValueAdjust path
	if (IsExtendModeActive() && ExtendService)
	{
		// [#482] Stagger has no meaning during Extend (its hold path is gated off); a stagger
		// latch engaged BEFORE Extend activated must not survive into the Extend session.
		if (LatchedTransformMode == ESFLatchedTransformMode::Stagger)
		{
			ClearLatchedTransformMode(TEXT("Extend activated"));
		}
		ExtendService->SynchronizeDirectionFromCounterState(NewState);
		ExtendService->OnScaledExtendStateChanged();
	}
	else if (ExtendService)
	{
		ExtendService->OnRestoredCloneTopologyStateChanged();
	}

	// Reconcile the set of children only when its dimensions change. Both routes
	// notify the parent's connection orchestrator after the children have moved.
	if (USFGridSpawnerService* Spawner = GetGridSpawnerService())
	{
		if (bReconcileGridSize && !ShouldSuppressNormalGridChildren())
		{
			Spawner->RegenerateChildHologramGrid();
		}
		else
		{
			Spawner->UpdateChildPositions();
		}
	}
}
