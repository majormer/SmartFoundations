// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/AutoConnect/SFBlueprintLiftSeams.h"
#include "Features/AutoConnect/SFBlueprintLiftValidation.h"
#include "SFBlueprintSeamWorld.h"
#include "SmartFoundations.h"
#include "Features/AutoConnect/SFBlueprintSeamService.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Features/AutoConnect/Preview/BeltPreviewHelper.h"
#include "Features/AutoConnect/Preview/SFLiftRouteNativePreview.h"
#include "Features/AutoConnect/Holograms/SFLiftRouteBeltHologram.h"
#include "Features/Scaling/SFScalingSpec.h"
#include "Features/Scaling/SFGridCoordComponent.h"
#include "Subsystem/SFSubsystem.h"
#include "Hologram/FGBlueprintHologram.h"
#include "Buildables/FGBuildableConveyorLift.h"
#include "Buildables/FGBuildableConveyorBelt.h"
#include "Core/Construction/SFConstructionOperationCoordinator.h"
#include "Core/Construction/SFConveyorConstructionLinks.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "FGCharacterPlayer.h"
#include "Holograms/Core/SFScalingSpecExpansion.h"

// SP/MP DIVERGENCE MAP — Blueprint lift-tail seams
// [MP-CLIENT] Capture exact authored mouths, priced native splines and costs.
// [MP-AUTH] Expand whole copies and compare the complete reconstructed plan before payment.
// [MP-SEAM] Resolve only actors returned by those copies; native belts own wiring/chains.
namespace
{
const FName BlueprintLiftSeamTag(TEXT("SF_BlueprintLiftSeam"));
struct FLiftSeamPreview
{
    FSFBlueprintLiftPlanEntry Entry;
    TSharedPtr<FBeltPreviewHelper> Helper;
};
struct FLiftSeamTransaction
{
    bool bRequired = false;
    bool bValid = false;
    bool bPrepared = false;
    bool bConstructed = false;
    bool bUpdating = false;
    bool bReportedUnavailable = false;
    FString Failure;
    TArray<FLiftSeamPreview> Routes;
};
TMap<TWeakObjectPtr<AFGBlueprintHologram>, FLiftSeamTransaction> BlueprintLiftTransactions;
const TArray<FSFBlueprintLiftPlanEntry>* BlueprintLiftReplayPlan = nullptr;
const AFGBlueprintHologram* BlueprintLiftReplayRoot = nullptr;
using FBlueprintCopies = TMap<FIntVector, AFGBlueprintHologram*>;
FBlueprintCopies CollectCopies(AFGBlueprintHologram* Root)
{
    FBlueprintCopies Copies;
    Copies.Add(FIntVector::ZeroValue, Root);
    for (auto* Child : Root->GetHologramChildren())
    {
        FIntVector Cell;
        if (auto* B = Cast<AFGBlueprintHologram>(Child); B && USFGridCoordComponent::TryGetCell(B, Cell)) Copies.Add(Cell, B);
    }
    for (const auto& Copy : Copies) FSFBlueprintSeamService::EnsureLiftTailConnectors(Copy.Value);
    return Copies;
}
bool LiftSamePose(const FTransform& A, const FTransform& B)
{
    return A.GetLocation().Equals(B.GetLocation(), .1f) && A.GetRotation().Equals(B.GetRotation(), .0001f)
        && A.GetScale3D().Equals(B.GetScale3D(), .0001f);
}
bool LiftSameCost(const TArray<FItemAmount>& A, const TArray<FItemAmount>& B)
{
    TMap<UClass*, int64> Totals;
    for (const auto& I : A) Totals.FindOrAdd(I.ItemClass.Get()) += I.Amount;
    for (const auto& I : B) Totals.FindOrAdd(I.ItemClass.Get()) -= I.Amount;
    for (const auto& I : Totals) if (I.Value) return false;
    return true;
}
FSFBlueprintLiftPort CaptureLiftMouth(AFGBlueprintHologram* Copy, FIntVector Cell, int32 Index)
{
    FSFBlueprintLiftPort E; E.Cell = Cell; E.Index = Index;
    auto* Original = FSFBlueprintSeamService::GetOriginalBeltConnector(Copy, Index);
    auto* Duplicate = Original ? FSFBlueprintSeamService::ResolveBeltConnector(Copy, Index, Original->GetFName()) : nullptr;
    if (!Original || !Duplicate || !Original->GetOwner()) return E;
    E.BuildClass = Original->GetOwner()->GetClass(); E.OriginalOwner = Original->GetOwner()->GetActorTransform();
    E.PortLocalPose = Original->GetComponentTransform().GetRelativeTransform(E.OriginalOwner);
    E.OwnerPose = E.PortLocalPose.Inverse() * Duplicate->GetComponentTransform();
    E.Name = Original->GetFName(); E.Direction = static_cast<int32>(Original->GetDirection());
    return E;
}
FString LiftRouteKey(const FSFBlueprintLiftPlanEntry& E)
{
    return E.From.Cell.ToString() + TEXT("|") + FString::FromInt(E.From.Index) + TEXT("|")
        + E.To.Cell.ToString() + TEXT("|") + FString::FromInt(E.To.Index);
}
bool SameLiftSpline(const TArray<FSplinePointData>& A, const TArray<FSplinePointData>& B)
{
    if (A.Num() != B.Num()) return false;
    for (int32 I = 0; I < A.Num(); ++I)
        if (!A[I].Location.Equals(B[I].Location, .1f) || !A[I].ArriveTangent.Equals(B[I].ArriveTangent, .1f)
            || !A[I].LeaveTangent.Equals(B[I].LeaveTangent, .1f)) return false;
    return true;
}
UFGFactoryConnectionComponent* ResolveBuiltLiftMouth(const FSFBlueprintLiftPort& E, const TArray<AActor*>& Built)
{
    UFGFactoryConnectionComponent* Found = nullptr;
    TSet<AActor*> Seen;
    for (auto* Actor : Built)
    {
        if (!IsValid(Actor) || Seen.Contains(Actor)) continue;
        Seen.Add(Actor);
        if (!Actor->IsA<AFGBuildableConveyorLift>() || Actor->GetClass() != E.BuildClass
            || !LiftSamePose(Actor->GetActorTransform(), E.OwnerPose)) continue;
        TInlineComponentArray<UFGFactoryConnectionComponent*> Ports(Actor);
        for (auto* Port : Ports)
            if (Port->GetFName() == E.Name && !Port->IsConnected() && static_cast<int32>(Port->GetDirection()) == E.Direction
                && LiftSamePose(Port->GetComponentTransform().GetRelativeTransform(Actor->GetActorTransform()), E.PortLocalPose))
            { if (Found) return nullptr; Found = Port; }
    }
    return Found;
}
}

bool FSFBlueprintLiftSeams::SamePort(const FSFBlueprintLiftPort& A, const FSFBlueprintLiftPort& B)
{
    return A.Cell == B.Cell && A.Index == B.Index && A.BuildClass == B.BuildClass && A.Name == B.Name
        && A.Direction == B.Direction && LiftSamePose(A.OriginalOwner, B.OriginalOwner)
        && LiftSamePose(A.OwnerPose, B.OwnerPose) && LiftSamePose(A.PortLocalPose, B.PortLocalPose);
}

void FSFBlueprintLiftSeams::ReleasePreview(AFGBlueprintHologram* Root)
{
    if (auto* State = BlueprintLiftTransactions.Find(Root))
        for (auto& R : State->Routes) if (R.Helper)
        { RetireProbe(Root, R.Helper->GetHologram()); R.Helper->DestroyPreview(); }
    FSFBlueprintSeamService::ReleaseLiftTailConnectors(Root);
}

void FSFBlueprintLiftSeams::ResetPreview(AFGHologram* Hologram)
{
    auto* Root = Cast<AFGBlueprintHologram>(Hologram);
    ReleasePreview(Root);
    BlueprintLiftTransactions.Remove(Root);
}

void FSFBlueprintLiftSeams::ResetForWorld(const UWorld* World)
{
    SFBlueprintSeamWorld::Retire(BlueprintLiftTransactions, World,
        [](AFGBlueprintHologram* Root, FLiftSeamTransaction&) { if (Root) ReleasePreview(Root); });
    ResetAlignmentForWorld(World);
}

void FSFBlueprintLiftSeams::UpdatePreview(AFGBlueprintHologram* Root, USFSubsystem* Subsystem, USFAutoConnectService* Service)
{
    if (!Root || !Subsystem || !Service) return;
    if (const auto* State = BlueprintLiftTransactions.Find(Root); State && (State->bPrepared || State->bUpdating)) return;
    for (auto It = BlueprintLiftTransactions.CreateIterator(); It; ++It) if (!It.Key().IsValid()) It.RemoveCurrent();
    auto Copies = CollectCopies(Root);
    TArray<FSFBlueprintLiftAlignment::FTail> Tails;
    FSFBlueprintSeamService::GetOpenLiftTails(Root, Tails);
    const auto Pairing = FSFBlueprintLiftAlignment::PairTails(Tails, FSFBlueprintSeamService::LANE_MATCH_TOLERANCE,
        GetDefault<ASFConveyorBeltHologram>()->GetMaxSplineLength());
    bool HasZNeighbor = false;
    for (const auto& Copy : Copies) HasZNeighbor |= Copies.Contains(Copy.Key + FIntVector(0, 0, 1));
    const bool Required = HasZNeighbor && (!Pairing.Pairs.IsEmpty() || Pairing.bAmbiguous || Pairing.bInvalid);
    if (!Required) { ResetPreview(Root); return; }
    auto& State = BlueprintLiftTransactions.FindOrAdd(Root);
    TGuardValue<bool> Updating(State.bUpdating, true);
    State.bRequired = true; State.bValid = false;
    const bool ReplayThisRoot = BlueprintLiftReplayRoot == Root && BlueprintLiftReplayPlan;
    State.Failure = TEXT("no compatible native lift-tail layout");
    int32 Tier = ReplayThisRoot && !BlueprintLiftReplayPlan->IsEmpty()
        ? (*BlueprintLiftReplayPlan)[0].Tier : Subsystem->GetAutoConnectRuntimeSettings().BeltTierMain;
    if (!Tier) Tier = Subsystem->GetHighestUnlockedBeltTier(Subsystem->GetLastController());
    TArray<FLiftSeamPreview> Next;
    bool Valid = !Pairing.bAmbiguous && !Pairing.bInvalid && !Pairing.Pairs.IsEmpty() && Tier >= 1 && Tier <= 6;
    TArray<FIntVector> Cells; Copies.GetKeys(Cells);
    Cells.Sort([](const auto& A, const auto& B) { return A.X != B.X ? A.X < B.X : A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z; });
    for (const auto& Cell : Cells)
    {
        auto** Neighbor = Copies.Find(Cell + FIntVector(0, 0, 1));
        if (!Neighbor) continue;
        auto* A = Copies[Cell]; auto* B = *Neighbor;
        const bool ALower = A->GetActorLocation().Z < B->GetActorLocation().Z;
        if (!ValidateCopy(A) || !ValidateCopy(B))
        { Valid = false; State.Failure = TEXT("complete Blueprint copy failed native placement: ") + SFBlueprintLiftValidation::LastCopyFailure(); }
        for (const auto& Pair : Pairing.Pairs)
        {
            FLiftSeamPreview R;
            const bool FromA = ALower == Pair.bOutputInLowerCopy;
            R.Entry.From = CaptureLiftMouth(FromA ? A : B, FromA ? Cell : Cell + FIntVector(0, 0, 1), Pair.Output);
            R.Entry.To = CaptureLiftMouth(FromA ? B : A, FromA ? Cell + FIntVector(0, 0, 1) : Cell, Pair.Input);
            auto* From = FSFBlueprintSeamService::ResolveBeltConnector(FromA ? A : B, Pair.Output, R.Entry.From.Name);
            auto* To = FSFBlueprintSeamService::ResolveBeltConnector(FromA ? B : A, Pair.Input, R.Entry.To.Name);
            const FString Key = LiftRouteKey(R.Entry);
            for (auto& Old : State.Routes) if (LiftRouteKey(Old.Entry) == Key) { R.Helper = MoveTemp(Old.Helper); break; }
            if (R.Helper && R.Helper->GetTier() != Tier)
            { RetireProbe(Root, R.Helper->GetHologram()); R.Helper->DestroyPreview(); R.Helper.Reset(); }
            if (!R.Helper) R.Helper = MakeShared<FBeltPreviewHelper>(Root->GetWorld(), Tier, Root);
            if (auto* H = R.Helper->GetHologram(); H && H->IsHologramLocked()) H->LockHologramPosition(false);
            auto* Previous = R.Helper->GetHologram();
            bool RouteValid = false;
            if (Valid && ReplayThisRoot)
            {
                const auto* Expected = BlueprintLiftReplayPlan->FindByPredicate([&](const auto& E) { return LiftRouteKey(E) == Key; });
                if (Expected && SamePort(R.Entry.From, Expected->From) && SamePort(R.Entry.To, Expected->To))
                {
                    // Spawn through the normal helper, then validate the exact priced
                    // spline. Authority settings must not select a different route/tier.
                    R.Helper->UpdatePreview(From, To);
                    if (auto* Native = R.Helper->GetTypedHologram())
                    {
                        Native->SetActorTransform(Expected->Pose);
                        Native->SetSplineDataAndUpdate(Expected->Spline);
                        Native->CheckValidPlacement();
                        RouteValid = Native->GetLastVanillaPlacementValid();
                    }
                }
            }
            else if (Valid) RouteValid = Service->CreateOrUpdateBeltPreview(From, To, R.Helper,
                USFAutoConnectService::FACING_SANITY_ANGLE, false, Root);
            if (!RouteValid)
            {
                if (Valid) State.Failure = TEXT("exact mouth identity or native routed belt failed");
                RetireProbe(Root, Previous); Valid = false; Next.Add(MoveTemp(R)); continue;
            }
            auto* Belt = R.Helper->GetTypedHologram();
            auto* Recipes = AFGRecipeManager::Get(Root->GetWorld());
            if (!Belt || !Recipes || !Recipes->IsRecipeAvailable(Belt->GetRecipe()))
            { Valid = false; State.Failure = TEXT("native belt tier or recipe unavailable"); Next.Add(MoveTemp(R)); continue; }
            Belt->Tags.AddUnique(BlueprintLiftSeamTag);
            Belt->TriggerMeshGeneration(); Belt->ForceApplyHologramMaterial();
            R.Entry.Tier = Tier; R.Entry.BuildClass = Belt->GetBuildClass(); R.Entry.Recipe = Belt->GetRecipe();
            R.Entry.Pose = Belt->GetActorTransform(); R.Entry.Spline = Belt->GetSplineData(); R.Entry.Cost = Belt->GetCost(false);
            Next.Add(MoveTemp(R));
        }
    }
    for (auto& Old : State.Routes) if (Old.Helper)
    { RetireProbe(Root, Old.Helper->GetHologram()); Old.Helper->DestroyPreview(); }
    State.Routes = MoveTemp(Next);
    State.bValid = Valid && !State.Routes.IsEmpty();
    if (State.bValid) State.bReportedUnavailable = false;
    else if (!State.bReportedUnavailable)
    {
        State.bReportedUnavailable = true;
        Subsystem->ShowSmartNotice(NSLOCTEXT("SmartFoundations", "BlueprintLiftConnectionUnavailable",
            "Blueprint lift connections unavailable. Check endpoint direction, spacing and the selected belt tier.").ToString());
    }
    if (!State.bValid) for (auto& R : State.Routes) if (R.Helper)
    { RetireProbe(Root, R.Helper->GetHologram()); R.Helper->DestroyPreview(); }
}

void FSFBlueprintLiftSeams::Capture(AFGHologram* Hologram, FSFScalingSpec& Spec)
{
    Spec.BlueprintLiftSeams.Reset(); Spec.bBlueprintLiftSeamsRequired = false;
    if (const auto* State = BlueprintLiftTransactions.Find(Cast<AFGBlueprintHologram>(Hologram)))
    {
        Spec.bBlueprintLiftSeamsRequired = State->bRequired;
        if (State->bValid) for (const auto& R : State->Routes) Spec.BlueprintLiftSeams.Add(R.Entry);
    }
}

bool FSFBlueprintLiftSeams::IsBounded(const TArray<FSFBlueprintLiftPlanEntry>& Plan)
{
    if (Plan.Num() > 4096) return false;
    TSet<FString> Mouths;
    for (const auto& E : Plan)
    {
        if (E.Tier < 1 || E.Tier > 6 || !E.BuildClass || !E.Recipe || E.Pose.ContainsNaN()
            || E.Spline.Num() < 2 || E.Spline.Num() > 64 || E.Cost.IsEmpty() || E.Cost.Num() > 16) return false;
        for (const auto& Point : E.Spline)
            if (Point.Location.ContainsNaN() || Point.ArriveTangent.ContainsNaN() || Point.LeaveTangent.ContainsNaN()) return false;
        for (const auto& I : E.Cost) if (!I.ItemClass || I.Amount < 1 || I.Amount > 10000) return false;
        for (const auto* P : {&E.From, &E.To})
        {
            if (!P->BuildClass || !P->BuildClass->IsChildOf(AFGBuildableConveyorLift::StaticClass()) || P->Index < 0
                || P->Index > 65535 || P->Name.IsNone() || P->OriginalOwner.ContainsNaN() || P->OwnerPose.ContainsNaN()
                || P->PortLocalPose.ContainsNaN() || P->Direction < 0
                || P->Direction >= static_cast<int32>(EFactoryConnectionDirection::FCD_ANY)) return false;
            if (P->Cell.X < 0 || P->Cell.Y < 0 || P->Cell.Z < 0
                || P->Cell.X > 100000 || P->Cell.Y > 100000 || P->Cell.Z > 100000) return false;
            const FString Key = P->Cell.ToString() + TEXT("|") + FString::FromInt(P->Index);
            if (Mouths.Contains(Key)) return false;
            Mouths.Add(Key);
        }
        if (E.From.Direction == E.To.Direction || E.From.Cell.X != E.To.Cell.X || E.From.Cell.Y != E.To.Cell.Y
            || FMath::Abs(E.From.Cell.Z - E.To.Cell.Z) != 1) return false;
    }
    return true;
}

bool FSFBlueprintLiftSeams::Prepare(AFGBlueprintHologram* Root, const FSFScalingSpec& Spec)
{
    auto Reject = [&](const FString& Reason)
    {
        UE_LOG(LogSmartFoundations, Warning, TEXT("Blueprint lift plan rejected before payment: %s."), *Reason);
        return false;
    };
    if (!Root || !Root->HasAuthority() || !Spec.bBlueprintLiftSeamsRequired || Spec.BlueprintLiftSeams.IsEmpty()
        || !IsBounded(Spec.BlueprintLiftSeams)) return Reject(TEXT("invalid root or bounded request"));
    if (Root->mBuildableToNewRoot.IsEmpty()) return Reject(TEXT("native root Blueprint content is not staged"));
    // The usual staged Blueprint grid expansion preserves the measured client cell basis.
    bool HasGrid = false;
    for (auto* Child : Root->GetHologramChildren()) { FIntVector Cell; HasGrid |= USFGridCoordComponent::TryGetCell(Child, Cell); }
    if (!HasGrid) SFScalingSpecExpansion::ExpandScalingSpecIntoChildren(Root, Spec, Root->GetRecipe());
    for (auto* Child : Root->GetHologramChildren()) if (auto* Copy = Cast<AFGBlueprintHologram>(Child))
        if (Copy->mBlueprintDescriptor != Root->mBlueprintDescriptor
            || Copy->mBuildableToNewRoot.Num() != Root->mBuildableToNewRoot.Num())
            return Reject(TEXT("native copy descriptor or member population differs"));
    ResetPreview(Root);
    auto* SS = USFSubsystem::Get(Root->GetWorld());
    if (!SS) return Reject(TEXT("authority subsystem unavailable"));
    const FVector Shift = Root->GetActorRotation().RotateVector(
        SFScalingSpecExpansion::MeasureBlueprintContentAnchor(Root) - Spec.ClientParentAnchorRel);
    auto Replay = Spec.BlueprintLiftSeams;
    for (auto& Entry : Replay)
    {
        Entry.Pose.AddToTranslation(Shift); Entry.From.OwnerPose.AddToTranslation(Shift); Entry.To.OwnerPose.AddToTranslation(Shift);
    }
    TGuardValue<const TArray<FSFBlueprintLiftPlanEntry>*> ReplayScope(BlueprintLiftReplayPlan, &Replay);
    TGuardValue<const AFGBlueprintHologram*> ReplayRootScope(BlueprintLiftReplayRoot, Root);
    UpdatePreview(Root, SS, SS->GetAutoConnectService());
    auto* State = BlueprintLiftTransactions.Find(Root);
    if (!State || !State->bValid || State->Routes.Num() != Replay.Num())
        return Reject(FString::Printf(TEXT("layout=%s routes=%d expected=%d nativeMembers=%d"),
            State ? *State->Failure : TEXT("no eligible lift-tail transaction"), State ? State->Routes.Num() : 0,
            Replay.Num(), Root->mBuildableToNewRoot.Num()));
    for (int32 I = 0; I < State->Routes.Num(); ++I)
    {
        const auto& Actual = State->Routes[I].Entry;
        const auto& Expected = Replay[I];
        if (!SamePort(Actual.From, Expected.From) || !SamePort(Actual.To, Expected.To) || Actual.BuildClass != Expected.BuildClass
            || Actual.Recipe != Expected.Recipe || Actual.Tier != Expected.Tier || !LiftSamePose(Actual.Pose, Expected.Pose)
            || !SameLiftSpline(Actual.Spline, Expected.Spline) || !LiftSameCost(Actual.Cost, Expected.Cost))
            return Reject(FString::Printf(TEXT("priced plan mismatch from=%d to=%d class=%d recipe=%d tier=%d pose=%d spline=%d cost=%d"),
                SamePort(Actual.From, Expected.From), SamePort(Actual.To, Expected.To), Actual.BuildClass == Expected.BuildClass,
                Actual.Recipe == Expected.Recipe, Actual.Tier == Expected.Tier, LiftSamePose(Actual.Pose, Expected.Pose),
                SameLiftSpline(Actual.Spline, Expected.Spline), LiftSameCost(Actual.Cost, Expected.Cost)));
    }
    State->bPrepared = true;
    UE_LOG(LogSmartFoundations, Log, TEXT("Blueprint lift plan prepared before payment: %d routes, %d native members per copy."),
        State->Routes.Num(), Root->mBuildableToNewRoot.Num());
    return true;
}

bool FSFBlueprintLiftSeams::IsPrepared(AFGHologram* Root)
{
    const auto* State = BlueprintLiftTransactions.Find(Cast<AFGBlueprintHologram>(Root));
    return State && State->bPrepared;
}

void FSFBlueprintLiftSeams::Construct(AFGBlueprintHologram* Root, const TArray<AActor*>& Copies, FNetConstructionID ID, TArray<AActor*>& Seams)
{
    auto* State = BlueprintLiftTransactions.Find(Root);
    if (!State || !State->bPrepared || State->bConstructed || !Root->HasAuthority()) return;
    struct FReady
    {
        TSharedPtr<FSFLiftRouteNativePreview> Pool;
        ASFLiftRouteBeltHologram* Belt = nullptr;
        UFGFactoryConnectionComponent* From = nullptr;
        UFGFactoryConnectionComponent* To = nullptr;
    };
    TArray<FReady> Ready;
    const auto Routes = State->Routes; // No map pointer/iterator survives a native callback.
    auto Reject = [&](const TCHAR* Reason)
    {
        FSFConveyorConstructionLinks::RejectPrepared(Root, ID, Reason);
    };
    // Resolve and configure every exact native mouth before creating any seam actor.
    for (const auto& R : Routes)
    {
        auto* From = ResolveBuiltLiftMouth(R.Entry.From, Copies); auto* To = ResolveBuiltLiftMouth(R.Entry.To, Copies);
        const auto SourcePool = FSFLiftRouteNativePreview::Acquire(Root, R.Entry.Tier);
        auto Pool = SourcePool ? SourcePool->CreateConstructionPreview() : nullptr;
        auto* Belt = Pool ? Pool->ConfigureBelt(Root, From, To) : nullptr;
        if (!Belt)
        {
            Reject(TEXT("prepared_lift_mouth_unavailable_after_native_copy"));
            return;
        }
        Belt->SetActorTransform(R.Entry.Pose); Belt->SetSplineDataAndUpdate(R.Entry.Spline);
        if (Belt->GetBuildClass() != R.Entry.BuildClass || Belt->GetRecipe() != R.Entry.Recipe
            || !Belt->IsNativePlacementValid() || !LiftSameCost(Belt->GetCost(false), R.Entry.Cost))
        {
            Reject(TEXT("prepared_lift_seam_changed_after_native_copy"));
            return;
        }
        Ready.Add({Pool, Belt, From, To});
    }
    const int32 ExpectedRoutes = Routes.Num();
    State = BlueprintLiftTransactions.Find(Root);
    if (!State || !State->bPrepared || State->bConstructed)
    { Reject(TEXT("prepared_lift_seam_transaction_expired")); return; }
    State->bConstructed = true;
    TArray<FSFConveyorConstructionEdge> Connections;
    for (auto& R : Ready)
    {
        TArray<AActor*> Children;
        // These exact native cells retire before any new link is installed. Native
        // BeginPlay owns initial registration; the queued adapter owns added edges.
        R.Belt->DeferRouteConnections();
        auto* Built = R.Belt->Construct(Children, ID);
        if (Built) Seams.AddUnique(Built);
        if (auto* Belt = Cast<AFGBuildableConveyorBelt>(Built))
        {
            for (auto* Peer : {R.From, R.To})
            {
                UFGFactoryConnectionComponent* Mouth = nullptr;
                for (auto* Port : {Belt->GetConnection0(), Belt->GetConnection1()})
                    if (IsValid(Peer) && IsValid(Port)
                        && ((Peer->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT && Port->GetDirection() == EFactoryConnectionDirection::FCD_INPUT)
                            || (Peer->GetDirection() == EFactoryConnectionDirection::FCD_INPUT && Port->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT)))
                    { if (Mouth) { Mouth = nullptr; break; } Mouth = Port; }
                if (Mouth) Connections.Add({FSFConveyorConstructionLinks::Capture(Mouth), FSFConveyorConstructionLinks::Capture(Peer)});
            }
        }
        for (auto* A : Children) Seams.AddUnique(A);
        R.Pool->Hide();
    }
    Ready.Reset();
    // All generated ordinary belts and lift-tail belts share the original root/ID
    // batch, preventing competing leases on the same freshly copied native cohort.
    const bool Retained = !Connections.IsEmpty() && FSFConveyorConstructionLinks::Defer(Root, ID, Connections);
    if (Connections.Num() != ExpectedRoutes * 2 || !Retained)
    {
        Reject(TEXT("incomplete_or_unretained_lift_seam_materialization"));
        return;
    }
    UE_LOG(LogSmartFoundations, Log, TEXT("Blueprint lift seams materialized: %d routes, %d actors; exact links retained for native-phase admission, parent payment separate."),
        ExpectedRoutes, Seams.Num());
}

#if WITH_DEV_AUTOMATION_TESTS
#include "SFBlueprintSeamWorldTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFBlueprintLiftWorldTeardownTest, "SmartFoundations.AutoConnect.BlueprintSeamWorld.Lift",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFBlueprintLiftWorldTeardownTest::RunTest(const FString& Parameters)
{
    FSFBlueprintSeamTestWorld A, B;
    auto Stage = [](AFGBlueprintHologram* Root, int32 Tier)
    {
        auto& State = BlueprintLiftTransactions.Add(Root);
        State.bRequired = State.bValid = State.bPrepared = true;
        State.Routes.AddDefaulted_GetRef().Entry.Tier = Tier;
        auto* Mouth = NewObject<UFGFactoryConnectionComponent>(Root);
        Mouth->ComponentTags.Add(TEXT("SF_BlueprintLiftTail"));
        Root->AddInstanceComponent(Mouth);
        Mouth->RegisterComponent();
        return TWeakObjectPtr<UFGFactoryConnectionComponent>(Mouth);
    };
    const auto MouthA = Stage(A.Root, 2);
    const auto MouthB = Stage(B.Root, 4);
    auto* Orphan = A.World->SpawnActor<AFGBlueprintHologram>();
    const TWeakObjectPtr<AFGBlueprintHologram> InvalidKey(Orphan);
    Stage(Orphan, 1);
    Orphan->Destroy();
    TestFalse(TEXT("Stale root is invalid before cleanup"), InvalidKey.IsValid());
    TestTrue(TEXT("Both lift plans are prepared before shutdown"),
        FSFBlueprintLiftSeams::IsPrepared(A.Root) && FSFBlueprintLiftSeams::IsPrepared(B.Root));

    A.Service->Shutdown();
    A.Service->Shutdown();
    FSFScalingSpec PlanA, PlanB;
    FSFBlueprintLiftSeams::Capture(A.Root, PlanA);
    FSFBlueprintLiftSeams::Capture(B.Root, PlanB);
    TestFalse(TEXT("World A lift plan retired"), PlanA.bBlueprintLiftSeamsRequired);
    TestFalse(TEXT("World A retired its temporary lift connector"), MouthA.IsValid());
    TestTrue(TEXT("World B temporary lift connector stays attached"), MouthB.IsValid() && MouthB->IsRegistered());
    TestFalse(TEXT("A stale lift session was retired"), BlueprintLiftTransactions.Contains(InvalidKey));
    TestTrue(TEXT("World B lift plan remains prepared"), FSFBlueprintLiftSeams::IsPrepared(B.Root));
    TestTrue(TEXT("World B can capture its original lift route"),
        PlanB.bBlueprintLiftSeamsRequired && PlanB.BlueprintLiftSeams.Num() == 1 && PlanB.BlueprintLiftSeams[0].Tier == 4);
    B.Service->Shutdown();
    TestFalse(TEXT("World B can retire its own lift plan"), FSFBlueprintLiftSeams::IsPrepared(B.Root));
    TestFalse(TEXT("World B can retire its own temporary connector"), MouthB.IsValid());
    return !HasAnyErrors();
}
#endif
