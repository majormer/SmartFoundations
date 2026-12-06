// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/AutoConnect/SFAutoConnectOrchestrator.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "SmartFoundations.h"

namespace
{
	enum class ELaneRole { Splitter, Merger };

	bool RunsAlongLocalX(const TArray<AFGHologram*>& Members, const FTransform& Frame)
	{
		float MinX = TNumericLimits<float>::Max(), MaxX = TNumericLimits<float>::Lowest();
		float MinY = TNumericLimits<float>::Max(), MaxY = TNumericLimits<float>::Lowest();
		for (const AFGHologram* Member : Members)
		{
			if (!Member) continue;
			const FVector Local = Frame.InverseTransformPosition(Member->GetActorLocation());
			MinX = FMath::Min(MinX, static_cast<float>(Local.X));
			MaxX = FMath::Max(MaxX, static_cast<float>(Local.X));
			MinY = FMath::Min(MinY, static_cast<float>(Local.Y));
			MaxY = FMath::Max(MaxY, static_cast<float>(Local.Y));
		}
		return MaxX - MinX >= MaxY - MinY;
	}

	int32 FindLaneCoordinate(TArray<float>& Coordinates, float Value, float Tolerance)
	{
		for (int32 Index = 0; Index < Coordinates.Num(); ++Index)
			if (FMath::Abs(Coordinates[Index] - Value) <= Tolerance) return Index;
		return Coordinates.Add(Value);
	}

	void SortLane(TArray<AFGHologram*>& Members, const FTransform& Frame)
	{
		const bool bUseX = RunsAlongLocalX(Members, Frame);
		Members.Sort([&Frame, bUseX](const AFGHologram& A, const AFGHologram& B)
		{
			const FVector LA = Frame.InverseTransformPosition(A.GetActorLocation());
			const FVector LB = Frame.InverseTransformPosition(B.GetActorLocation());
			const float First = bUseX ? LA.X : LA.Y;
			const float Second = bUseX ? LB.X : LB.Y;
			return FMath::Abs(First - Second) > 1.0f ? First < Second : A.GetName() < B.GetName();
		});
	}

	struct FLanePorts
	{
		UFGFactoryConnectionComponent* Output = nullptr;
		UFGFactoryConnectionComponent* Input = nullptr;
	};

	FLanePorts GetLanePorts(USFAutoConnectService& Service, AFGHologram* Member, ELaneRole Role)
	{
		FLanePorts Ports;
		auto* Middle = Service.FindMiddleConnector(Member);
		TArray<UFGFactoryConnectionComponent*> Connectors;
		Member->GetComponents(Connectors);
		if (Role == ELaneRole::Merger)
		{
			Ports.Input = Middle;
			for (auto* Component : Connectors)
			{
				if (Component && Component->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT)
				{
					Ports.Output = Component; // A merger has a single output.
					break;
				}
			}
		}
		else
		{
			if (Middle && Middle->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT) Ports.Output = Middle;
			const FVector Forward = Member->GetActorForwardVector();
			float BestDot = 1.0f;
			for (auto* Component : Connectors)
			{
				if (!Component || Component->GetDirection() != EFactoryConnectionDirection::FCD_INPUT) continue;
				const float Dot = FVector::DotProduct(Component->GetForwardVector(), Forward);
				if (!Ports.Input || Dot < BestDot)
				{
					BestDot = Dot;
					Ports.Input = Component;
				}
			}
		}
		return Ports;
	}

	struct FManifoldOption
	{
		UFGFactoryConnectionComponent* Output;
		UFGFactoryConnectionComponent* Input;
		AFGHologram* StoreOn;
		float Dot;
		float Distance;
		int32 Index;
	};

	void AddOrientation(TArray<FManifoldOption>& Options, UFGFactoryConnectionComponent* Output,
		UFGFactoryConnectionComponent* Input, AFGHologram* StoreOn, int32 Index)
	{
		if (!Output || !Input) return;
		const FVector Delta = Input->GetComponentLocation() - Output->GetComponentLocation();
		Options.Add({Output, Input, StoreOn, static_cast<float>(FVector::DotProduct(Output->GetConnectorNormal(), Delta.GetSafeNormal())),
			static_cast<float>(Delta.Size()), Index});
	}

	using FReservations = TMap<UFGFactoryConnectionComponent*, AFGHologram*>;

	bool TryConnectPair(USFAutoConnectService& Service, ELaneRole Role, int32 Lane, int32 StepsAhead,
		AFGHologram* Source, const FLanePorts& SourcePorts, AFGHologram* Target,
		FReservations& ReservedInputs, FReservations& ReservedOutputs)
	{
		const FLanePorts TargetPorts = GetLanePorts(Service, Target, Role);
		if (Role == ELaneRole::Splitter && !TargetPorts.Output)
		{
			UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("      ℹ️ %s has no middle output (may be merger)"), *Target->GetName());
		}
		if (!TargetPorts.Input)
		{
			UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("      ❌ Target %s has no back input"), *Target->GetName());
			return false;
		}

		TArray<FManifoldOption> Options;
		AddOrientation(Options, SourcePorts.Output, TargetPorts.Input, Source, 0);
		AddOrientation(Options, TargetPorts.Output, SourcePorts.Input, Target, 1);
		// #424: nearly equal facing uses distance, then the forward orientation.
		Options.Sort([](const FManifoldOption& A, const FManifoldOption& B)
		{
			if (FMath::Abs(A.Dot - B.Dot) > 0.01f) return A.Dot > B.Dot;
			if (!FMath::IsNearlyEqual(A.Distance, B.Distance, 1.0f)) return A.Distance < B.Distance;
			return A.Index < B.Index;
		});
		for (const FManifoldOption& Option : Options)
		{
			if (Option.Dot < 0.2f)
			{
				UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("      ⏭️ Skipping option: poor facing alignment (dot=%.2f)"), Option.Dot);
				continue;
			}
			if (ReservedInputs.Contains(Option.Input))
			{
				UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("      ⏭️ Manifold target input already reserved - skip option"));
				continue;
			}
			if (ReservedOutputs.Contains(Option.Output))
			{
				UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("      ⏭️ Manifold source output already reserved - skip option"));
				continue;
			}

			if (Role == ELaneRole::Splitter)
			{
				UE_LOG(LogSmartAutoConnect, Verbose, TEXT("      🔗 MANIFOLD BELT: %s.%s → %s.%s [Input%d lane, lookahead +%d] (dot=%.2f)"),
					*Option.StoreOn->GetName(), *Option.Output->GetName(), *Option.Input->GetOwner()->GetName(),
					*Option.Input->GetName(), Lane, StepsAhead, Option.Dot);
			}
			else
			{
				UE_LOG(LogSmartAutoConnect, Verbose, TEXT("      🔗 MERGER MANIFOLD: %s → %s [Output%d lane, lookahead +%d] (dot=%.2f)"),
					*Option.StoreOn->GetName(), *Option.Input->GetOwner()->GetName(), Lane, StepsAhead, Option.Dot);
			}

			if (Service.ConnectAnyConnectors(Option.Output, Option.Input, Option.StoreOn, false))
			{
				ReservedInputs.Add(Option.Input, Option.StoreOn);
				ReservedOutputs.Add(Option.Output, Option.StoreOn);
				return true;
			}
		}
		return false;
	}

	void ConnectLane(USFAutoConnectService& Service, ELaneRole Role, int32 Lane, TArray<AFGHologram*>& Members,
		const FTransform& Frame, FReservations& ReservedInputs, FReservations& ReservedOutputs)
	{
		const TCHAR* Side = Role == ELaneRole::Splitter ? TEXT("Input") : TEXT("Output");
		const TCHAR* Type = Role == ELaneRole::Splitter ? TEXT("splitter") : TEXT("merger");
		if (Members.Num() < 2)
		{
			UE_LOG(LogSmartAutoConnect, Verbose, TEXT("   ⏭️ %s%d lane: Only %d %s(s) - skipping manifold"), Side, Lane, Members.Num(), Type);
			return;
		}
		SortLane(Members, Frame);
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("   🔗 %s%d lane: Connecting %d %ss in manifold (sorted spatially)"), Side, Lane, Members.Num(), Type);

		// #464: among the next three members, prefer the source's level, then proximity.
		constexpr int32 Lookahead = 3;
		for (int32 SourceIndex = 0; SourceIndex < Members.Num() - 1; ++SourceIndex)
		{
			AFGHologram* Source = Members[SourceIndex];
			const FLanePorts SourcePorts = GetLanePorts(Service, Source, Role);
			if (!SourcePorts.Output)
			{
				UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("      ❌ %s%s has no middle output"),
					Role == ELaneRole::Merger ? TEXT("Source ") : TEXT(""), *Source->GetName());
				continue;
			}
			const FVector SourcePos = Source->GetActorLocation();
			bool bHadSameLevelCandidate = false;
			TArray<int32> Candidates;
			for (int32 Index = SourceIndex + 1; Index < Members.Num() && Index <= SourceIndex + Lookahead; ++Index)
			{
				Candidates.Add(Index);
				if (USFAutoConnectService::LevelAffinityPenalty(SourcePos, Members[Index]->GetActorLocation()) == 0.0f)
					bHadSameLevelCandidate = true;
			}
			auto Score = [&](int32 Index) -> float
			{
				const FVector Position = Members[Index]->GetActorLocation();
				return USFAutoConnectService::LevelAffinityPenalty(SourcePos, Position) + FVector::Dist(SourcePos, Position);
			};
			Candidates.Sort([&Score](int32 A, int32 B) { return Score(A) < Score(B); });
			bool bLinked = false;
			for (int32 Index : Candidates)
			{
				bLinked = TryConnectPair(Service, Role, Lane, Index - SourceIndex, Source, SourcePorts,
					Members[Index], ReservedInputs, ReservedOutputs);
				if (bLinked) break;
			}
			if (!bLinked)
			{
				// An interleaved lane tail with no same-level continuation is expected.
				if (bHadSameLevelCandidate) ++Service.GetSkipSummary().BeltLanesBlocked;
				UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("      ℹ️ No valid manifold continuation found within lookahead"));
			}
		}
	}
}

void USFAutoConnectOrchestrator::EvaluateBeltManifolds(const TArray<AFGHologram*>& Distributors, const FTransform& ParentTransform)
{
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔗 Manifold Detection: Evaluating %d distributors for chaining"), Distributors.Num());

	// #464: the physical lane is the parent-local lateral coordinate plus world height.
	// Factory assignments and their port names do not determine manifold membership.
	const bool bRunIsLocalX = RunsAlongLocalX(Distributors, ParentTransform);
	const FTransform SortTransform = ParentHologram.IsValid() ? ParentHologram->GetActorTransform() : FTransform::Identity;
	ManifoldReservedInputs.Empty();
	ManifoldReservedOutputs.Empty();
	TArray<float> LateralCoordinates, LevelHeights;
	for (ELaneRole Role : {ELaneRole::Splitter, ELaneRole::Merger})
	{
		TMap<int32, TArray<AFGHologram*>> Lanes;
		for (AFGHologram* Member : Distributors)
		{
			const bool bRoleMatches = Role == ELaneRole::Splitter
				? USFAutoConnectService::IsSplitterHologram(Member) : USFAutoConnectService::IsMergerHologram(Member);
			if (!bRoleMatches) continue;
			const FVector Position = Member->GetActorLocation();
			const FVector Local = ParentTransform.InverseTransformPosition(Position);
			const int32 Side = FindLaneCoordinate(LateralCoordinates, bRunIsLocalX ? Local.Y : Local.X, 100.0f);
			const int32 Level = FindLaneCoordinate(LevelHeights, Position.Z, USFAutoConnectService::SAME_LEVEL_TOLERANCE);
			Lanes.FindOrAdd(Side * 1024 + Level).AddUnique(Member);
		}
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("   📊 Found %d %s index groups for manifold chaining"), Lanes.Num(),
			Role == ELaneRole::Splitter ? TEXT("input") : TEXT("merger output"));
		for (auto& Lane : Lanes)
			ConnectLane(*AutoConnectService, Role, Lane.Key, Lane.Value, SortTransform, ManifoldReservedInputs, ManifoldReservedOutputs);
	}
	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🎯 Orchestrator: Manifold evaluation complete"));
}
