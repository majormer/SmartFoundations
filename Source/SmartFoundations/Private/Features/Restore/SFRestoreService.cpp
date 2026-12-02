// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/Restore/SFRestoreService.h"
#include "JsonObjectConverter.h"
#include "Features/Restore/SFRestoreTypes.h"
#include "Subsystem/SFSubsystem.h"
#include "Services/SFGridStateService.h"
#include "Services/SFRecipeManagementService.h"
#include "Features/Extend/SFExtendService.h"
#include "Features/Extend/SFExtendTypes.h"
#include "SmartFoundations.h"

// Satisfactory includes
#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "FGConstructDisqualifier.h"
#include "Resources/FGBuildDescriptor.h"
#include "Buildables/FGBuildableFactory.h"
#include "Buildables/FGBuildableManufacturer.h"
#include "Hologram/FGHologram.h"
#include "FGCharacterPlayer.h"
#include "FGPlayerController.h"
#include "Equipment/FGBuildGun.h"
#include "Equipment/FGBuildGunBuild.h"

// Engine includes
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "TimerManager.h"

namespace
{
	constexpr int32 SF_RESTORE_MIN_SUPPORTED_PRESET_VERSION = 1;

	// ── #427 v3 string tokens ────────────────────────────────────────────────
	// New v3 enum fields serialize as STABLE STRING TOKENS, never raw ints, so reordering a C++
	// enum can never remap meaning in saved/shared presets. Unknown token -> the field's
	// legacy-implicit default. APPEND-ONLY: never rename or remove a token.

	const TCHAR* AxisToToken(ESFScaleAxis Axis)
	{
		switch (Axis)
		{
		case ESFScaleAxis::Y:  return TEXT("y");
		case ESFScaleAxis::Z:  return TEXT("z");
		case ESFScaleAxis::ZX: return TEXT("zx");
		case ESFScaleAxis::ZY: return TEXT("zy");
		case ESFScaleAxis::X:
		default:               return TEXT("x");
		}
	}

	ESFScaleAxis TokenToAxis(const FString& Token, ESFScaleAxis Default)
	{
		if (Token == TEXT("x"))  return ESFScaleAxis::X;
		if (Token == TEXT("y"))  return ESFScaleAxis::Y;
		if (Token == TEXT("z"))  return ESFScaleAxis::Z;
		if (Token == TEXT("zx")) return ESFScaleAxis::ZX;
		if (Token == TEXT("zy")) return ESFScaleAxis::ZY;
		return Default;
	}

	const TCHAR* SpacingModeToToken(ESFSpacingMode Mode)
	{
		switch (Mode)
		{
		case ESFSpacingMode::X:    return TEXT("x");
		case ESFSpacingMode::XY:   return TEXT("xy");
		case ESFSpacingMode::XYZ:  return TEXT("xyz");
		case ESFSpacingMode::None:
		default:                   return TEXT("none");
		}
	}

	ESFSpacingMode TokenToSpacingMode(const FString& Token, ESFSpacingMode Default)
	{
		if (Token == TEXT("none")) return ESFSpacingMode::None;
		if (Token == TEXT("x"))    return ESFSpacingMode::X;
		if (Token == TEXT("xy"))   return ESFSpacingMode::XY;
		if (Token == TEXT("xyz"))  return ESFSpacingMode::XYZ;
		return Default;
	}

	/**
	 * #427 migration chain (v1/v2 -> v3). Runs IN-MEMORY on every load/import; files rewrite as
	 * v3 lazily on the next save (SavePreset stamps the current version). Missing fields keep
	 * their LEGACY-IMPLICIT values - the axis/mode struct defaults already ARE those values
	 * (RotationAxis=X is the pre-#372 behavior, so old rotation-fan presets restore correctly).
	 */
	void MigratePresetToCurrentVersion(FSFRestorePreset& Preset)
	{
		if (Preset.Version < 3)
		{
			// Production recipe: v2 had no explicit "none". Under v3 semantics an empty recipe
			// ACTIVELY CLEARS - but v2's semantics were "skip / don't touch". Preserve legacy
			// behavior by turning the group flag off for recipe-less v2 presets; v3-authored
			// presets always carry the explicit state.
			Preset.bHasProductionRecipe = !Preset.RecipeClassName.IsEmpty();
			if (!Preset.bHasProductionRecipe)
			{
				Preset.CaptureFlags.bRecipe = false;
			}
			Preset.Version = SF_RESTORE_PRESET_VERSION;
		}

		// The single Kind chokepoint - after EVERY load/import path (see SFRestoreTypes.h).
		Preset.NormalizeKind();
	}

	FSFCounterState BuildCounterStateFromPreset(const FSFCounterState& CurrentState, const FSFRestorePreset& Preset)
	{
		FSFCounterState State = CurrentState;

		if (Preset.CaptureFlags.bGrid)
		{
			State.GridCounters = Preset.GridCounters;
		}

		if (Preset.CaptureFlags.bSpacing)
		{
			State.SpacingX = Preset.SpacingX;
			State.SpacingY = Preset.SpacingY;
			State.SpacingZ = Preset.SpacingZ;
			State.SpacingMode = Preset.SpacingMode;
			State.SpacingAxis = Preset.SpacingAxis;
		}

		if (Preset.CaptureFlags.bSteps)
		{
			State.StepsX = Preset.StepsX;
			State.StepsY = Preset.StepsY;
			State.StepsAxis = Preset.StepsAxis;
		}

		if (Preset.CaptureFlags.bStagger)
		{
			State.StaggerX = Preset.StaggerX;
			State.StaggerY = Preset.StaggerY;
			State.StaggerZX = Preset.StaggerZX;
			State.StaggerZY = Preset.StaggerZY;
			State.StaggerAxis = Preset.StaggerAxis;
		}

		if (Preset.CaptureFlags.bRotation)
		{
			State.RotationZ = Preset.RotationZ;
			State.RotationAxis = Preset.RotationAxis;
		}

		return State;
	}

	bool IsActiveHologramReadyForPreset(AFGHologram* ActiveHologram, const FSFRestorePreset& Preset)
	{
		if (!ActiveHologram || !IsValid(ActiveHologram) || !ActiveHologram->GetBuildClass())
		{
			return false;
		}

		if (!Preset.BuildingClassName.IsEmpty())
		{
			UClass* ActiveRecipe = ActiveHologram->GetRecipe();
			if (!ActiveRecipe || ActiveRecipe->GetName() != Preset.BuildingClassName)
			{
				return false;
			}
		}

		return true;
	}

	UClass* FindBuildableClassByName(const FString& BuildClassName)
	{
		if (BuildClassName.IsEmpty())
		{
			return nullptr;
		}

		UClass* FoundClass = FindFirstObject<UClass>(*BuildClassName, EFindFirstObjectOptions::ExactClass);
		if (!FoundClass)
		{
			FoundClass = FindFirstObject<UClass>(*BuildClassName, EFindFirstObjectOptions::None);
		}

		return FoundClass && FoundClass->IsChildOf(AFGBuildable::StaticClass()) ? FoundClass : nullptr;
	}

	UClass* GetFirstBuildableProductClass(TSubclassOf<UFGRecipe> Recipe)
	{
		if (!Recipe)
		{
			return nullptr;
		}

		for (const FItemAmount& Product : UFGRecipe::GetProducts(Recipe))
		{
			UClass* ProductItemClass = Product.ItemClass.Get();
			if (!ProductItemClass || !ProductItemClass->IsChildOf(UFGBuildDescriptor::StaticClass()))
			{
				continue;
			}

			TSubclassOf<UFGBuildDescriptor> BuildDescriptorClass(ProductItemClass);
			TSubclassOf<AActor> ProductBuildClass = UFGBuildDescriptor::GetBuildClass(BuildDescriptorClass);
			UClass* BuildClass = ProductBuildClass.Get();
			if (BuildClass && BuildClass->IsChildOf(AFGBuildable::StaticClass()))
			{
				return BuildClass;
			}
		}

		return nullptr;
	}

	TSharedPtr<FJsonObject> VecToJson(const FSFVec3& Vec)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("x"), Vec.X);
		Obj->SetNumberField(TEXT("y"), Vec.Y);
		Obj->SetNumberField(TEXT("z"), Vec.Z);
		return Obj;
	}

	void JsonToVec(const TSharedPtr<FJsonObject>& Obj, FSFVec3& OutVec)
	{
		if (!Obj.IsValid()) return;
		double Val = 0.0;
		if (Obj->TryGetNumberField(TEXT("x"), Val)) OutVec.X = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("y"), Val)) OutVec.Y = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("z"), Val)) OutVec.Z = static_cast<float>(Val);
	}

	TSharedPtr<FJsonObject> RotToJson(const FSFRot3& Rot)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("pitch"), Rot.Pitch);
		Obj->SetNumberField(TEXT("yaw"), Rot.Yaw);
		Obj->SetNumberField(TEXT("roll"), Rot.Roll);
		return Obj;
	}

	void JsonToRot(const TSharedPtr<FJsonObject>& Obj, FSFRot3& OutRot)
	{
		if (!Obj.IsValid()) return;
		double Val = 0.0;
		if (Obj->TryGetNumberField(TEXT("pitch"), Val)) OutRot.Pitch = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("yaw"), Val)) OutRot.Yaw = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("roll"), Val)) OutRot.Roll = static_cast<float>(Val);
	}

	TSharedPtr<FJsonObject> TransformToJson(const FSFTransform& Transform)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetObjectField(TEXT("location"), VecToJson(Transform.Location));
		Obj->SetObjectField(TEXT("rotation"), RotToJson(Transform.Rotation));
		return Obj;
	}

	void JsonToTransform(const TSharedPtr<FJsonObject>& Obj, FSFTransform& OutTransform)
	{
		if (!Obj.IsValid()) return;
		const TSharedPtr<FJsonObject>* Child = nullptr;
		if (Obj->TryGetObjectField(TEXT("location"), Child) && Child) JsonToVec(*Child, OutTransform.Location);
		if (Obj->TryGetObjectField(TEXT("rotation"), Child) && Child) JsonToRot(*Child, OutTransform.Rotation);
	}

	TSharedPtr<FJsonObject> ConnectionRefToJson(const FSFConnectionRef& Ref)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("target"), Ref.Target);
		Obj->SetStringField(TEXT("connector"), Ref.Connector);
		return Obj;
	}

	void JsonToConnectionRef(const TSharedPtr<FJsonObject>& Obj, FSFConnectionRef& OutRef)
	{
		if (!Obj.IsValid()) return;
		Obj->TryGetStringField(TEXT("target"), OutRef.Target);
		Obj->TryGetStringField(TEXT("connector"), OutRef.Connector);
	}

	TSharedPtr<FJsonObject> ConnectionsToJson(const FSFConnections& Connections)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetObjectField(TEXT("conveyorAny0"), ConnectionRefToJson(Connections.ConveyorAny0));
		Obj->SetObjectField(TEXT("conveyorAny1"), ConnectionRefToJson(Connections.ConveyorAny1));
		return Obj;
	}

	void JsonToConnections(const TSharedPtr<FJsonObject>& Obj, FSFConnections& OutConnections)
	{
		if (!Obj.IsValid()) return;
		const TSharedPtr<FJsonObject>* Child = nullptr;
		if (Obj->TryGetObjectField(TEXT("conveyorAny0"), Child) && Child) JsonToConnectionRef(*Child, OutConnections.ConveyorAny0);
		if (Obj->TryGetObjectField(TEXT("conveyorAny1"), Child) && Child) JsonToConnectionRef(*Child, OutConnections.ConveyorAny1);
	}

	TSharedPtr<FJsonObject> SplinePointToJson(const FSFSplinePoint& Point)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetObjectField(TEXT("local"), VecToJson(Point.Local));
		Obj->SetObjectField(TEXT("world"), VecToJson(Point.World));
		Obj->SetObjectField(TEXT("arriveTangent"), VecToJson(Point.ArriveTangent));
		Obj->SetObjectField(TEXT("leaveTangent"), VecToJson(Point.LeaveTangent));
		return Obj;
	}

	void JsonToSplinePoint(const TSharedPtr<FJsonObject>& Obj, FSFSplinePoint& OutPoint)
	{
		if (!Obj.IsValid()) return;
		const TSharedPtr<FJsonObject>* Child = nullptr;
		if (Obj->TryGetObjectField(TEXT("local"), Child) && Child) JsonToVec(*Child, OutPoint.Local);
		if (Obj->TryGetObjectField(TEXT("world"), Child) && Child) JsonToVec(*Child, OutPoint.World);
		if (Obj->TryGetObjectField(TEXT("arriveTangent"), Child) && Child) JsonToVec(*Child, OutPoint.ArriveTangent);
		if (Obj->TryGetObjectField(TEXT("leaveTangent"), Child) && Child) JsonToVec(*Child, OutPoint.LeaveTangent);
	}

	TSharedPtr<FJsonObject> SplineDataToJson(const FSFSplineData& Spline)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("length"), Spline.Length);
		TArray<TSharedPtr<FJsonValue>> Points;
		for (const FSFSplinePoint& Point : Spline.Points)
		{
			Points.Add(MakeShared<FJsonValueObject>(SplinePointToJson(Point)));
		}
		Obj->SetArrayField(TEXT("points"), Points);
		return Obj;
	}

	void JsonToSplineData(const TSharedPtr<FJsonObject>& Obj, FSFSplineData& OutSpline)
	{
		if (!Obj.IsValid()) return;
		double Val = 0.0;
		if (Obj->TryGetNumberField(TEXT("length"), Val)) OutSpline.Length = static_cast<float>(Val);
		OutSpline.Points.Reset();
		const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
		if (Obj->TryGetArrayField(TEXT("points"), Points) && Points)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Points)
			{
				FSFSplinePoint Point;
				JsonToSplinePoint(Value.IsValid() ? Value->AsObject() : nullptr, Point);
				OutSpline.Points.Add(Point);
			}
		}
	}

	TSharedPtr<FJsonObject> LiftDataToJson(const FSFLiftData& Lift)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("height"), Lift.Height);
		Obj->SetBoolField(TEXT("isReversed"), Lift.bIsReversed);
		Obj->SetObjectField(TEXT("topTransform"), TransformToJson(Lift.TopTransform));
		Obj->SetObjectField(TEXT("bottomTransform"), TransformToJson(Lift.BottomTransform));
		TArray<TSharedPtr<FJsonValue>> Passthroughs;
		for (const FString& CloneId : Lift.PassthroughCloneIds)
		{
			Passthroughs.Add(MakeShared<FJsonValueString>(CloneId));
		}
		Obj->SetArrayField(TEXT("passthroughCloneIds"), Passthroughs);
		return Obj;
	}

	void JsonToLiftData(const TSharedPtr<FJsonObject>& Obj, FSFLiftData& OutLift)
	{
		if (!Obj.IsValid()) return;
		double Val = 0.0;
		if (Obj->TryGetNumberField(TEXT("height"), Val)) OutLift.Height = static_cast<float>(Val);
		Obj->TryGetBoolField(TEXT("isReversed"), OutLift.bIsReversed);
		const TSharedPtr<FJsonObject>* Child = nullptr;
		if (Obj->TryGetObjectField(TEXT("topTransform"), Child) && Child) JsonToTransform(*Child, OutLift.TopTransform);
		if (Obj->TryGetObjectField(TEXT("bottomTransform"), Child) && Child) JsonToTransform(*Child, OutLift.BottomTransform);
		OutLift.PassthroughCloneIds.Reset();
		const TArray<TSharedPtr<FJsonValue>>* Passthroughs = nullptr;
		if (Obj->TryGetArrayField(TEXT("passthroughCloneIds"), Passthroughs) && Passthroughs)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Passthroughs)
			{
				OutLift.PassthroughCloneIds.Add(Value.IsValid() ? Value->AsString() : FString());
			}
		}
	}

	TSharedPtr<FJsonObject> CloneHologramToJson(const FSFCloneHologram& Holo)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("hologramId"), Holo.HologramId);
		Obj->SetStringField(TEXT("role"), Holo.Role);
		Obj->SetStringField(TEXT("sourceId"), Holo.SourceId);
		Obj->SetStringField(TEXT("sourceClass"), Holo.SourceClass);
		Obj->SetStringField(TEXT("sourceChain"), Holo.SourceChain);
		Obj->SetNumberField(TEXT("sourceSegmentIndex"), Holo.SourceSegmentIndex);
		Obj->SetStringField(TEXT("hologramClass"), Holo.HologramClass);
		Obj->SetStringField(TEXT("buildClass"), Holo.BuildClass);
		Obj->SetStringField(TEXT("recipeClass"), Holo.RecipeClass);
		Obj->SetObjectField(TEXT("transform"), TransformToJson(Holo.Transform));
		Obj->SetObjectField(TEXT("splineData"), SplineDataToJson(Holo.SplineData));
		Obj->SetObjectField(TEXT("liftData"), LiftDataToJson(Holo.LiftData));
		Obj->SetBoolField(TEXT("hasSplineData"), Holo.bHasSplineData);
		Obj->SetBoolField(TEXT("hasLiftData"), Holo.bHasLiftData);
		Obj->SetObjectField(TEXT("sourceConnections"), ConnectionsToJson(Holo.SourceConnections));
		Obj->SetObjectField(TEXT("cloneConnections"), ConnectionsToJson(Holo.CloneConnections));
		Obj->SetBoolField(TEXT("constructible"), Holo.bConstructible);
		Obj->SetBoolField(TEXT("previewOnly"), Holo.bPreviewOnly);
		Obj->SetNumberField(TEXT("thickness"), Holo.Thickness);
        if (Holo.SelectedPole.bCaptured)
        {
            TSharedPtr<FJsonObject> Pole = MakeShared<FJsonObject>();
            Pole->SetNumberField(TEXT("height"), Holo.SelectedPole.Height);
            Pole->SetNumberField(TEXT("variation"), Holo.SelectedPole.Variation);
            Pole->SetNumberField(TEXT("verticalAngle"), Holo.SelectedPole.VerticalAngle);
            Obj->SetObjectField(TEXT("selectedPole"), Pole);
        }
		Obj->SetBoolField(TEXT("hasPassthroughLinks"), Holo.bHasPassthroughLinks);
		Obj->SetObjectField(TEXT("passthroughTop"), ConnectionRefToJson(Holo.PassthroughTop));
		Obj->SetObjectField(TEXT("passthroughBottom"), ConnectionRefToJson(Holo.PassthroughBottom));
		Obj->SetNumberField(TEXT("userFlowLimit"), Holo.UserFlowLimit);
		Obj->SetStringField(TEXT("connectedPowerPoleHologramId"), Holo.ConnectedPowerPoleHologramId);
		Obj->SetNumberField(TEXT("powerPoleMaxConnections"), Holo.PowerPoleMaxConnections);
		Obj->SetStringField(TEXT("powerConnectorName"), Holo.PowerConnectorName);
		Obj->SetStringField(TEXT("connectedPowerPoleConnectorName"), Holo.ConnectedPowerPoleConnectorName);
		Obj->SetStringField(TEXT("factoryPowerConnectorName"), Holo.FactoryPowerConnectorName);
		Obj->SetObjectField(TEXT("powerFrom"), ConnectionRefToJson(Holo.PowerFrom));
		Obj->SetNumberField(TEXT("powerFromCapacity"), Holo.PowerFromCapacity);
		Obj->SetNumberField(TEXT("powerMaxLength"), Holo.PowerMaxLength);
		Obj->SetNumberField(TEXT("powerToCapacity"), Holo.PowerToCapacity);
		Obj->SetObjectField(TEXT("powerTo"), ConnectionRefToJson(Holo.PowerTo));
		Obj->SetBoolField(TEXT("isSourceToCloneWire"), Holo.bIsSourceToCloneWire);
		TSharedPtr<FJsonObject> PowerCaps = MakeShared<FJsonObject>();
		for (const auto& Port : Holo.PowerPortCapacities) PowerCaps->SetNumberField(Port.Key, Port.Value);
		Obj->SetObjectField(TEXT("powerPortCapacities"), PowerCaps);
		Obj->SetBoolField(TEXT("isLaneSegment"), Holo.bIsLaneSegment);
		Obj->SetStringField(TEXT("laneFromDistributorId"), Holo.LaneFromDistributorId);
		Obj->SetStringField(TEXT("laneFromConnector"), Holo.LaneFromConnector);
		Obj->SetStringField(TEXT("laneToDistributorId"), Holo.LaneToDistributorId);
		Obj->SetStringField(TEXT("laneToConnector"), Holo.LaneToConnector);
		Obj->SetStringField(TEXT("laneSegmentType"), Holo.LaneSegmentType);
		Obj->SetBoolField(TEXT("laneStartNormalVerified"), Holo.bLaneStartNormalVerified);
		Obj->SetBoolField(TEXT("laneEndNormalVerified"), Holo.bLaneEndNormalVerified);
		Obj->SetObjectField(TEXT("laneStartNormal"), VecToJson(Holo.LaneStartNormal));
		Obj->SetObjectField(TEXT("laneEndNormal"), VecToJson(Holo.LaneEndNormal));
		// [#477] Captured appearance - written only when captured: uncaptured children emit no
		// "customization" object (additive schema; loaders without the field simply ignore it).
		if (Holo.Customization.bCaptured)
		{
			TSharedPtr<FJsonObject> Custom = MakeShared<FJsonObject>();
			Custom->SetStringField(TEXT("swatchClass"), Holo.Customization.SwatchClass);
			Custom->SetStringField(TEXT("patternClass"), Holo.Customization.PatternClass);
			Custom->SetStringField(TEXT("materialClass"), Holo.Customization.MaterialClass);
			Custom->SetStringField(TEXT("skinClass"), Holo.Customization.SkinClass);
			Custom->SetStringField(TEXT("paintFinishClass"), Holo.Customization.PaintFinishClass);
			Custom->SetStringField(TEXT("overridePrimary"), Holo.Customization.OverridePrimary.ToString());
			Custom->SetStringField(TEXT("overrideSecondary"), Holo.Customization.OverrideSecondary.ToString());
			Custom->SetNumberField(TEXT("patternRotation"), Holo.Customization.PatternRotation);
			Obj->SetObjectField(TEXT("customization"), Custom);
		}
		if (Holo.DistributorSettings.bCaptured)
		{
			TSharedPtr<FJsonObject> Settings = MakeShared<FJsonObject>();
			FJsonObjectConverter::UStructToJsonObject(FSFCapturedDistributorSettings::StaticStruct(), &Holo.DistributorSettings, Settings.ToSharedRef(), 0, 0);
			Obj->SetObjectField(TEXT("distributorSettings"), Settings);
		}
		return Obj;
	}

	void JsonToCloneHologram(const TSharedPtr<FJsonObject>& Obj, FSFCloneHologram& OutHolo)
	{
		if (!Obj.IsValid()) return;
		double Val = 0.0;
		Obj->TryGetStringField(TEXT("hologramId"), OutHolo.HologramId);
		Obj->TryGetStringField(TEXT("role"), OutHolo.Role);
		Obj->TryGetStringField(TEXT("sourceId"), OutHolo.SourceId);
		Obj->TryGetStringField(TEXT("sourceClass"), OutHolo.SourceClass);
		Obj->TryGetStringField(TEXT("sourceChain"), OutHolo.SourceChain);
		if (Obj->TryGetNumberField(TEXT("sourceSegmentIndex"), Val)) OutHolo.SourceSegmentIndex = static_cast<int32>(Val);
		Obj->TryGetStringField(TEXT("hologramClass"), OutHolo.HologramClass);
		Obj->TryGetStringField(TEXT("buildClass"), OutHolo.BuildClass);
		Obj->TryGetStringField(TEXT("recipeClass"), OutHolo.RecipeClass);
		const TSharedPtr<FJsonObject>* Child = nullptr;
		if (Obj->TryGetObjectField(TEXT("transform"), Child) && Child) JsonToTransform(*Child, OutHolo.Transform);
		if (Obj->TryGetObjectField(TEXT("splineData"), Child) && Child) JsonToSplineData(*Child, OutHolo.SplineData);
		if (Obj->TryGetObjectField(TEXT("liftData"), Child) && Child) JsonToLiftData(*Child, OutHolo.LiftData);
		Obj->TryGetBoolField(TEXT("hasSplineData"), OutHolo.bHasSplineData);
		Obj->TryGetBoolField(TEXT("hasLiftData"), OutHolo.bHasLiftData);
		if (Obj->TryGetObjectField(TEXT("sourceConnections"), Child) && Child) JsonToConnections(*Child, OutHolo.SourceConnections);
		if (Obj->TryGetObjectField(TEXT("cloneConnections"), Child) && Child) JsonToConnections(*Child, OutHolo.CloneConnections);
		Obj->TryGetBoolField(TEXT("constructible"), OutHolo.bConstructible);
		Obj->TryGetBoolField(TEXT("previewOnly"), OutHolo.bPreviewOnly);
		if (Obj->TryGetNumberField(TEXT("thickness"), Val)) OutHolo.Thickness = static_cast<float>(Val);
		const TSharedPtr<FJsonObject>* Pole = nullptr;
		if (Obj->TryGetObjectField(TEXT("selectedPole"), Pole) && Pole && Pole->IsValid())
		{
			double Height = 0, Variation = -1, Angle = 0;
			if ((*Pole)->TryGetNumberField(TEXT("height"), Height)
				&& (*Pole)->TryGetNumberField(TEXT("variation"), Variation)
				&& (*Pole)->TryGetNumberField(TEXT("verticalAngle"), Angle)
				&& FMath::IsFinite(Height) && FMath::IsFinite(Variation) && FMath::IsFinite(Angle)
				&& Height > 0 && Variation >= 0 && Variation < 128 && Variation == FMath::FloorToDouble(Variation))
			{
				OutHolo.SelectedPole.bCaptured = true;
				OutHolo.SelectedPole.Height = static_cast<float>(Height);
				OutHolo.SelectedPole.Variation = static_cast<int32>(Variation);
				OutHolo.SelectedPole.VerticalAngle = static_cast<float>(Angle);
			}
		}
		if (Obj->TryGetNumberField(TEXT("userFlowLimit"), Val)) OutHolo.UserFlowLimit = static_cast<float>(Val);
		Obj->TryGetStringField(TEXT("connectedPowerPoleHologramId"), OutHolo.ConnectedPowerPoleHologramId);
		if (Obj->TryGetNumberField(TEXT("powerPoleMaxConnections"), Val)) OutHolo.PowerPoleMaxConnections = static_cast<int32>(Val);
		Obj->TryGetStringField(TEXT("powerConnectorName"), OutHolo.PowerConnectorName);
		if (Obj->TryGetNumberField(TEXT("powerMaxLength"), Val) && FMath::IsFinite(Val) && Val > 0) OutHolo.PowerMaxLength = FMath::Min(Val, static_cast<double>(MAX_flt));
		if (Obj->TryGetNumberField(TEXT("powerFromCapacity"), Val) && FMath::IsFinite(Val)) OutHolo.PowerFromCapacity = FMath::Clamp(Val, -1.0, static_cast<double>(MAX_int32));
		if (Obj->TryGetNumberField(TEXT("powerToCapacity"), Val) && FMath::IsFinite(Val)) OutHolo.PowerToCapacity = FMath::Clamp(Val, -1.0, static_cast<double>(MAX_int32));
		Obj->TryGetStringField(TEXT("connectedPowerPoleConnectorName"), OutHolo.ConnectedPowerPoleConnectorName);
		Obj->TryGetStringField(TEXT("factoryPowerConnectorName"), OutHolo.FactoryPowerConnectorName);
		Obj->TryGetBoolField(TEXT("hasPassthroughLinks"), OutHolo.bHasPassthroughLinks);
		if (Obj->TryGetObjectField(TEXT("passthroughTop"), Child) && Child) JsonToConnectionRef(*Child, OutHolo.PassthroughTop);
		if (Obj->TryGetObjectField(TEXT("passthroughBottom"), Child) && Child) JsonToConnectionRef(*Child, OutHolo.PassthroughBottom);
		if (Obj->TryGetObjectField(TEXT("powerFrom"), Child) && Child) JsonToConnectionRef(*Child, OutHolo.PowerFrom);
		if (Obj->TryGetObjectField(TEXT("powerTo"), Child) && Child) JsonToConnectionRef(*Child, OutHolo.PowerTo);
		Obj->TryGetBoolField(TEXT("isSourceToCloneWire"), OutHolo.bIsSourceToCloneWire);
		if (Obj->TryGetObjectField(TEXT("powerPortCapacities"), Child) && Child)
		{
			for (const auto& Port : (*Child)->Values)
			{
				double Capacity = 0;
				if (Port.Value.IsValid() && Port.Value->TryGetNumber(Capacity) && FMath::IsFinite(Capacity)
					&& Capacity >= 0 && Capacity <= MAX_int32)
					OutHolo.PowerPortCapacities.Add(Port.Key, static_cast<int32>(Capacity));
			}
		}
		Obj->TryGetBoolField(TEXT("isLaneSegment"), OutHolo.bIsLaneSegment);
		Obj->TryGetStringField(TEXT("laneFromDistributorId"), OutHolo.LaneFromDistributorId);
		Obj->TryGetStringField(TEXT("laneFromConnector"), OutHolo.LaneFromConnector);
		Obj->TryGetStringField(TEXT("laneToDistributorId"), OutHolo.LaneToDistributorId);
		Obj->TryGetStringField(TEXT("laneToConnector"), OutHolo.LaneToConnector);
		Obj->TryGetStringField(TEXT("laneSegmentType"), OutHolo.LaneSegmentType);
		Obj->TryGetBoolField(TEXT("laneStartNormalVerified"), OutHolo.bLaneStartNormalVerified);
		Obj->TryGetBoolField(TEXT("laneEndNormalVerified"), OutHolo.bLaneEndNormalVerified);
		if (Obj->TryGetObjectField(TEXT("laneStartNormal"), Child) && Child) JsonToVec(*Child, OutHolo.LaneStartNormal);
		if (Obj->TryGetObjectField(TEXT("laneEndNormal"), Child) && Child) JsonToVec(*Child, OutHolo.LaneEndNormal);
		// [#477] Captured appearance - absent in pre-#477 presets, leaving bCaptured=false (the
		// spawner then falls back to the legacy live-actor harvest).
		if (Obj->TryGetObjectField(TEXT("customization"), Child) && Child)
		{
			OutHolo.Customization.bCaptured = true;
			(*Child)->TryGetStringField(TEXT("swatchClass"), OutHolo.Customization.SwatchClass);
			(*Child)->TryGetStringField(TEXT("patternClass"), OutHolo.Customization.PatternClass);
			(*Child)->TryGetStringField(TEXT("materialClass"), OutHolo.Customization.MaterialClass);
			(*Child)->TryGetStringField(TEXT("skinClass"), OutHolo.Customization.SkinClass);
			(*Child)->TryGetStringField(TEXT("paintFinishClass"), OutHolo.Customization.PaintFinishClass);
			FString ColorStr;
			if ((*Child)->TryGetStringField(TEXT("overridePrimary"), ColorStr)) { OutHolo.Customization.OverridePrimary.InitFromString(ColorStr); }
			if ((*Child)->TryGetStringField(TEXT("overrideSecondary"), ColorStr)) { OutHolo.Customization.OverrideSecondary.InitFromString(ColorStr); }
			if ((*Child)->TryGetNumberField(TEXT("patternRotation"), Val)) OutHolo.Customization.PatternRotation = static_cast<uint8>(Val);
		}
		if (Obj->TryGetObjectField(TEXT("distributorSettings"), Child) && Child
			&& !FJsonObjectConverter::JsonObjectToUStruct((*Child).ToSharedRef(), FSFCapturedDistributorSettings::StaticStruct(), &OutHolo.DistributorSettings, 0, 0))
		{
			OutHolo.DistributorSettings = FSFCapturedDistributorSettings();
		}
	}

	TSharedPtr<FJsonObject> CloneTopologyToJson(const FSFCloneTopology& Topology)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("schemaVersion"), Topology.SchemaVersion);
		Obj->SetObjectField(TEXT("worldOffset"), VecToJson(Topology.WorldOffset));
		Obj->SetStringField(TEXT("sourceFactoryId"), Topology.SourceFactoryId);
		Obj->SetStringField(TEXT("parentBuildClass"), Topology.ParentBuildClass);
		Obj->SetObjectField(TEXT("parentTransform"), TransformToJson(Topology.ParentTransform));
        TSharedPtr<FJsonObject> Power = MakeShared<FJsonObject>();
        Power->SetStringField(TEXT("connector"), Topology.FactoryPower.Connector);
        Power->SetObjectField(TEXT("localPosition"), VecToJson(Topology.FactoryPower.LocalPosition));
        Power->SetNumberField(TEXT("capacity"), Topology.FactoryPower.Capacity);
        Power->SetNumberField(TEXT("sourceFreeConnections"), Topology.FactoryPower.SourceFreeConnections);
        Power->SetNumberField(TEXT("maxWireLength"), Topology.FactoryPower.MaxWireLength);
        Power->SetBoolField(TEXT("hasWire"), Topology.FactoryPower.bHasWire);
        Power->SetBoolField(TEXT("continuesChain"), Topology.FactoryPower.bContinuesChain);
        Power->SetBoolField(TEXT("requested"), Topology.FactoryPower.bRequested);
        Obj->SetObjectField(TEXT("factoryPower"), Power);
		TArray<TSharedPtr<FJsonValue>> Children;
		for (const FSFCloneHologram& Holo : Topology.ChildHolograms)
		{
			Children.Add(MakeShared<FJsonValueObject>(CloneHologramToJson(Holo)));
		}
		Obj->SetArrayField(TEXT("childHolograms"), Children);
		return Obj;
	}

	bool JsonToCloneTopology(const TSharedPtr<FJsonObject>& Obj, FSFCloneTopology& OutTopology)
	{
		if (!Obj.IsValid()) return false;
		OutTopology = FSFCloneTopology();
		Obj->TryGetStringField(TEXT("schemaVersion"), OutTopology.SchemaVersion);
		Obj->TryGetStringField(TEXT("sourceFactoryId"), OutTopology.SourceFactoryId);
		Obj->TryGetStringField(TEXT("parentBuildClass"), OutTopology.ParentBuildClass);
		const TSharedPtr<FJsonObject>* Child = nullptr;
		if (Obj->TryGetObjectField(TEXT("worldOffset"), Child) && Child) JsonToVec(*Child, OutTopology.WorldOffset);
		if (Obj->TryGetObjectField(TEXT("parentTransform"), Child) && Child) JsonToTransform(*Child, OutTopology.ParentTransform);
        const TSharedPtr<FJsonObject>* Power = nullptr;
        if (Obj->TryGetObjectField(TEXT("factoryPower"), Power) && Power && Power->IsValid())
        {
            (*Power)->TryGetStringField(TEXT("connector"), OutTopology.FactoryPower.Connector);
            const TSharedPtr<FJsonObject>* Position = nullptr;
            if ((*Power)->TryGetObjectField(TEXT("localPosition"), Position) && Position)
                JsonToVec(*Position, OutTopology.FactoryPower.LocalPosition);
            (*Power)->TryGetNumberField(TEXT("capacity"), OutTopology.FactoryPower.Capacity);
            (*Power)->TryGetNumberField(TEXT("sourceFreeConnections"), OutTopology.FactoryPower.SourceFreeConnections);
            (*Power)->TryGetNumberField(TEXT("maxWireLength"), OutTopology.FactoryPower.MaxWireLength);
            (*Power)->TryGetBoolField(TEXT("hasWire"), OutTopology.FactoryPower.bHasWire);
            (*Power)->TryGetBoolField(TEXT("continuesChain"), OutTopology.FactoryPower.bContinuesChain);
            (*Power)->TryGetBoolField(TEXT("requested"), OutTopology.FactoryPower.bRequested);
        }
		const TArray<TSharedPtr<FJsonValue>>* Children = nullptr;
		if (Obj->TryGetArrayField(TEXT("childHolograms"), Children) && Children)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Children)
			{
				FSFCloneHologram Holo;
				JsonToCloneHologram(Value.IsValid() ? Value->AsObject() : nullptr, Holo);
				OutTopology.ChildHolograms.Add(Holo);
			}
		}
		return OutTopology.ChildHolograms.Num() > 0;
	}
}

// ============================================================================
// Initialization
// ============================================================================

void USFRestoreService::Initialize(USFSubsystem* InSubsystem)
{
	Subsystem = InSubsystem;
	UE_LOG(LogSmartFoundations, Verbose, TEXT("[SmartRestore] Service initialized"));
}

// ============================================================================
// Capture
// ============================================================================

FSFRestorePreset USFRestoreService::CaptureCurrentState(
	const FString& Name,
	const FSFRestoreCaptureFlags& CaptureFlags) const
{
	// Committed subsystem state. The Smart Panel Save path uses CapturePanelState instead so
	// typed-but-unapplied inputs are captured (#427 flush-then-capture).
	const FSFCounterState State = Subsystem.IsValid() ? Subsystem->GetCounterState() : FSFCounterState();
	return CapturePanelState(Name, CaptureFlags, State);
}

FSFRestorePreset USFRestoreService::CapturePanelState(
	const FString& Name,
	const FSFRestoreCaptureFlags& CaptureFlags,
	const FSFCounterState& State) const
{
	FSFRestorePreset Preset;
	Preset.Name = Name;
	Preset.CaptureFlags = CaptureFlags;
	Preset.Version = SF_RESTORE_PRESET_VERSION;

	const FDateTime Now = FDateTime::UtcNow();
	Preset.CreatedAt = Now.ToIso8601();
	Preset.UpdatedAt = Preset.CreatedAt;

	if (!Subsystem.IsValid())
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning, TEXT("[SmartRestore] CaptureCurrentState: No subsystem"));
		return Preset;
	}

	// Building class — captured from the build gun's active recipe (not the production recipe).
	// The build gun recipe (e.g. "Recipe_Constructor_C") determines what building to place,
	// while the production recipe (e.g. "Recipe_Screw_C") determines what the building crafts.
	{
		UWorld* World = Subsystem->GetWorld();
		APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
		AFGCharacterPlayer* Character = PC ? Cast<AFGCharacterPlayer>(PC->GetPawn()) : nullptr;
		AFGBuildGun* BuildGun = Character ? Character->GetBuildGun() : nullptr;
		if (BuildGun)
		{
			UFGBuildGunStateBuild* BuildState = Cast<UFGBuildGunStateBuild>(
				BuildGun->GetBuildGunStateFor(EBuildGunState::BGS_BUILD));
			if (BuildState)
			{
				UClass* BuildRecipe = BuildState->GetActiveRecipe();
				if (BuildRecipe)
				{
					Preset.BuildingClassName = BuildRecipe->GetName();
				}
			}
		}
	}

	// Counter state fields (State: committed subsystem state, or the panel's parsed on-screen
	// values when called via the #427 flush-then-capture path)
	if (CaptureFlags.bGrid)
	{
		Preset.GridCounters = State.GridCounters;
	}

	if (CaptureFlags.bSpacing)
	{
		Preset.SpacingX = State.SpacingX;
		Preset.SpacingY = State.SpacingY;
		Preset.SpacingZ = State.SpacingZ;
		Preset.SpacingMode = State.SpacingMode;
		Preset.SpacingAxis = State.SpacingAxis;
	}

	if (CaptureFlags.bSteps)
	{
		Preset.StepsX = State.StepsX;
		Preset.StepsY = State.StepsY;
		Preset.StepsAxis = State.StepsAxis;
	}

	if (CaptureFlags.bStagger)
	{
		Preset.StaggerX = State.StaggerX;
		Preset.StaggerY = State.StaggerY;
		Preset.StaggerZX = State.StaggerZX;
		Preset.StaggerZY = State.StaggerZY;
		Preset.StaggerAxis = State.StaggerAxis;
	}

	if (CaptureFlags.bRotation)
	{
		Preset.RotationZ = State.RotationZ;
		Preset.RotationAxis = State.RotationAxis;
	}

	// Production recipe (separate from the building recipe used to select what to build).
	// #427: "No recipe" is a first-class captured state - bHasProductionRecipe=false means the
	// preset deliberately restores to no production recipe (restore actively clears), not
	// "don't touch".
	if (CaptureFlags.bRecipe)
	{
		Preset.bHasProductionRecipe = false;
		TSubclassOf<UFGRecipe> ActiveRecipe = Subsystem->GetActiveRecipe();
		if (ActiveRecipe)
		{
			// Use read-only accessor to avoid rebuilding the cache (which resets CurrentRecipeIndex)
			if (USFRecipeManagementService* RecipeSvc = Subsystem->GetRecipeManagementService())
			{
				const TArray<TSubclassOf<UFGRecipe>>& FilteredRecipes = RecipeSvc->GetSortedFilteredRecipes();
				for (const TSubclassOf<UFGRecipe>& Recipe : FilteredRecipes)
				{
					if (Recipe == ActiveRecipe)
					{
						Preset.RecipeClassName = ActiveRecipe->GetName();
						Preset.bHasProductionRecipe = true;
						break;
					}
				}
			}
		}
	}

	// Auto-connect runtime settings
	if (CaptureFlags.bAutoConnect)
	{
		const auto& AC = Subsystem->GetAutoConnectRuntimeSettings();
		Preset.AutoConnect.bBeltEnabled = AC.bEnabled;
		Preset.AutoConnect.BeltTierMain = AC.BeltTierMain;
		Preset.AutoConnect.BeltTierToBuilding = AC.BeltTierToBuilding;
		Preset.AutoConnect.bChainDistributors = AC.bChainDistributors;
		Preset.AutoConnect.BeltRoutingMode = AC.BeltRoutingMode;
		Preset.AutoConnect.LiftUsageMode = AC.LiftUsageMode;
		Preset.AutoConnect.bPipeEnabled = AC.bPipeAutoConnectEnabled;
		Preset.AutoConnect.PipeTierMain = AC.PipeTierMain;
		Preset.AutoConnect.PipeTierToBuilding = AC.PipeTierToBuilding;
		Preset.AutoConnect.bPipeIndicator = AC.bPipeIndicator;
		Preset.AutoConnect.PipeRoutingMode = AC.PipeRoutingMode;
		Preset.AutoConnect.bPowerEnabled = AC.bConnectPower;
		Preset.AutoConnect.PowerGridAxis = AC.PowerGridAxis;
		Preset.AutoConnect.PowerReserved = AC.PowerReserved;
	}

	if (USFExtendService* ExtendSvc = Subsystem->GetExtendService())
	{
		if (ExtendSvc->IsRestoredCloneTopologyActive())
		{
			TSharedPtr<FSFCloneTopology> CloneTopology = ExtendSvc->GetLastCloneTopology();
			if (CloneTopology.IsValid() && CloneTopology->ChildHolograms.Num() > 0)
			{
				Preset.ExtendCloneTopology = *CloneTopology;
				SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
					TEXT("[SmartRestore] CaptureCurrentState included staged Extend topology: preset='%s' childHolograms=%d"),
					*Name,
					Preset.ExtendCloneTopology.ChildHolograms.Num());
			}
		}
	}

	// #427 Kind chokepoint: derive GridPreset/Module from topology presence.
	Preset.NormalizeKind();

	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log, TEXT("[SmartRestore] Captured preset '%s' (building: %s, kind: %s)"),
		*Name, *Preset.BuildingClassName, Preset.IsModule() ? TEXT("Module") : TEXT("GridPreset"));

	return Preset;
}

// ============================================================================
// Apply
// ============================================================================

bool USFRestoreService::ApplyPreset(const FSFRestorePreset& Preset, bool bIncludeCounterState)
{
	if (!Subsystem.IsValid())
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning, TEXT("[SmartRestore] ApplyPreset: No subsystem"));
		return false;
	}

	FString UnlockFailureReason;
	if (!ValidatePresetUnlocks(Preset, UnlockFailureReason))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ApplyPreset blocked for preset '%s': %s"),
			*Preset.Name,
			*UnlockFailureReason);
		return false;
	}
    if (Preset.bHasExtendTopology)
    {
        auto* Controller = Subsystem->GetLastController();
        if (!Controller && Subsystem->GetWorld()) Controller = Cast<AFGPlayerController>(Subsystem->GetWorld()->GetFirstPlayerController());
        auto* Character = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
        if (!Controller || !Controller->IsLocalController() || !Character || !Character->IsLocallyControlled()) return false;
    }

	const FString PreviousPresetName = ActiveRestorePresetName;
	const bool bPreviousSessionActive = bRestoreSessionActive;
	const uint64 PreviousArmSerial = ArmSerial;
	++ArmSerial;  // [#473] supersede any pending deferred value-apply from an earlier arm

	// 1. Switch build gun to the preset's building
	if (!Preset.BuildingClassName.IsEmpty())
	{
		if (!Subsystem->SetBuildGunByRecipeName(Preset.BuildingClassName))
		{
			SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
				TEXT("[SmartRestore] ApplyPreset: Failed to switch build gun to '%s'"),
				*Preset.BuildingClassName);
			ActiveRestorePresetName = PreviousPresetName;
			bRestoreSessionActive = bPreviousSessionActive;
			ArmSerial = PreviousArmSerial; // a refused selection does not cancel the previous arm
			return false;
		}
	}

    // Native equip transitions through the menu and can synchronously retire the
    // previous build state. Publish the new arm only after that transition accepts.
    ActiveRestorePresetName = Preset.Name;
    bRestoreSessionActive = Preset.bHasExtendTopology;
    if (auto* PreviousGun = RestoreBuildGun.Get())
        PreviousGun->mOnStateChanged.RemoveDynamic(this, &USFRestoreService::OnRestoreBuildGunStateChanged);
    if (auto* World = Subsystem->GetWorld()) World->GetTimerManager().ClearTimer(RestoreReplayTimer);
    RestoreBuildGun.Reset();
    bAwaitingBuildState = false;
    if (bRestoreSessionActive)
    {
        auto* Controller = Subsystem->GetLastController();
        if (!Controller && Subsystem->GetWorld()) Controller = Cast<AFGPlayerController>(Subsystem->GetWorld()->GetFirstPlayerController());
        auto* Character = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
        auto* Gun = Character ? Character->GetBuildGun() : nullptr;
        if (!IsValid(Gun))
        {
            ClearActiveRestoreSession(TEXT("Restore build gun unavailable after recipe selection"));
            return false;
        }
        RestoreBuildGun = Gun;
        bAwaitingBuildState = !Gun->IsInState(EBuildGunState::BGS_BUILD);
        Gun->mOnStateChanged.AddUniqueDynamic(this, &USFRestoreService::OnRestoreBuildGunStateChanged);
    }

	// 2. Apply counter state fields (only those with capture flag set). #427: the Grid Preset
	// panel flow passes bIncludeCounterState=false - values go to the PANEL as pending and the
	// panel's own apply path commits them, honoring the Apply Immediately toggle. Module apply
	// keeps true: the replay session seeds its scalable size from the preset's counters.
	if (bIncludeCounterState)
	{
		FSFCounterState State = BuildCounterStateFromPreset(Subsystem->GetCounterState(), Preset);
		Subsystem->UpdateCounterState(State);
	}

	// 3a. #427 explicit "No recipe": a v3 preset that captured no production recipe ACTIVELY
	// clears it - the same path as the panel's Clear Recipe button. (Migrated v2 presets with an
	// empty recipe had bRecipe forced off, preserving their legacy "don't touch" semantics.)
	if (Preset.CaptureFlags.bRecipe && !Preset.bHasProductionRecipe)
	{
		Subsystem->ClearAllRecipes();
		Subsystem->ApplyRecipeToParentHologram();
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
			TEXT("[SmartRestore] Applied explicit 'No recipe' from preset '%s'"), *Preset.Name);
	}

	// 3. Apply production recipe
	// Find the recipe class by name and use SetActiveRecipeByClass, which
	// resolves the correct index in SortedFilteredRecipes internally.
	if (Preset.CaptureFlags.bRecipe && Preset.bHasProductionRecipe && !Preset.RecipeClassName.IsEmpty())
	{
		if (USFRecipeManagementService* RecipeSvc = Subsystem->GetRecipeManagementService())
		{
			UWorld* World = Subsystem->GetWorld();
			AFGRecipeManager* RecipeManager = World ? AFGRecipeManager::Get(World) : nullptr;
			if (RecipeManager)
			{
				TArray<TSubclassOf<UFGRecipe>> AllRecipes;
				RecipeManager->GetAllAvailableRecipes(AllRecipes);
				TSubclassOf<UFGRecipe> TargetRecipe = nullptr;
				for (const TSubclassOf<UFGRecipe>& Recipe : AllRecipes)
				{
					if (Recipe && Recipe->GetName() == Preset.RecipeClassName)
					{
						TargetRecipe = Recipe;
						break;
					}
				}

				if (TargetRecipe)
				{
					if (RecipeSvc->SetActiveRecipeByClass(TargetRecipe))
					{
						SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Display,
							TEXT("[SmartRestore] Applied production recipe '%s'"),
							*Preset.RecipeClassName);
					}
					else if (RecipeSvc->StoreProductionRecipeClass(TargetRecipe, ESFRecipeSource::Copied))
					{
						SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Display,
							TEXT("[SmartRestore] Stored production recipe '%s' directly while filtered recipe list settles"),
							*Preset.RecipeClassName);
					}
					else
					{
						SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
							TEXT("[SmartRestore] Recipe '%s' found but not in filtered list for current building"),
							*Preset.RecipeClassName);
					}
				}
			}
		}
	}

	// 4. Apply auto-connect settings
	if (Preset.CaptureFlags.bAutoConnect)
	{
		Subsystem->SetAutoConnectRuntimeSettingsFromPreset(Preset.AutoConnect);
	}

	if (Preset.bHasExtendTopology)
	{
		TSharedRef<const FSFRestorePreset> PresetRef = MakeShared<FSFRestorePreset>(Preset);
        // Native equip/state entry completes after this UI callback. Polling here
        // observes the old state and cancels the very arm ApplyPreset just accepted.
        TWeakObjectPtr<USFRestoreService> WeakThis(this);
        TWeakObjectPtr<UWorld> ExpectedWorld(Subsystem->GetWorld());
        const uint64 ExpectedSerial = ArmSerial;
        FTimerDelegate BeginReplay;
        BeginReplay.BindLambda([WeakThis, PresetRef, ExpectedWorld, ExpectedSerial]()
        {
            if (WeakThis.IsValid())
                WeakThis->ReplayExtendTopologyWhenHologramReady(PresetRef, ExpectedSerial,
                    ExpectedWorld, nullptr, nullptr, 2);
        });
        if (ExpectedWorld.IsValid()) RestoreReplayTimer = ExpectedWorld->GetTimerManager().SetTimerForNextTick(BeginReplay);
	}

	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log, TEXT("[SmartRestore] Applied preset '%s'"), *Preset.Name);
	RecordRecentPreset(Preset.Name);  // [#473] every successful apply feeds the recents list
	return true;
}

// === [#473] Recently-used restores (session-only) ===

void USFRestoreService::RecordRecentPreset(const FString& Name)
{
	// Cycle steps commit their recency on U release instead (OnRecentCycleHoldReleased) - the
	// walk needs the list order frozen while the hold steps through it.
	if (bGestureApplyInProgress || Name.IsEmpty())
	{
		return;
	}
	RecentPresetNames.Remove(Name);
	RecentPresetNames.Insert(Name, 0);
	if (RecentPresetNames.Num() > MaxRecentPresets)
	{
		RecentPresetNames.SetNum(MaxRecentPresets);
	}
	RecentCycleIndex = INDEX_NONE;  // a fresh apply restarts any walk at the newest entry
}

void USFRestoreService::CycleRecentPreset(int32 Direction)
{
	Direction = (Direction >= 0) ? +1 : -1;

	while (RecentPresetNames.Num() > 0)
	{
		const int32 Num = RecentPresetNames.Num();
		if (RecentCycleIndex == INDEX_NONE)
		{
			// First step of the hold: newest when walking older (Num9), oldest when walking newer.
			RecentCycleIndex = (Direction > 0) ? 0 : Num - 1;
		}
		else
		{
			RecentCycleIndex = ((RecentCycleIndex + Direction) % Num + Num) % Num;
		}

		const FString Name = RecentPresetNames[RecentCycleIndex];
		bool bFound = false;
		const FSFRestorePreset Preset = LoadPreset(Name, bFound);
		if (bFound)
		{
			// Modules seed their replay session from the counters (include them here); grid
			// presets get their values DEFERRED below instead - writing them now would race the
			// build-gun switch (the new hologram's registration resets per-build state).
			bGestureApplyInProgress = true;
			const bool bApplied = ApplyPreset(Preset, /*bIncludeCounterState*/ Preset.bHasExtendTopology);
			bGestureApplyInProgress = false;
			if (bApplied)
			{
				if (!Preset.bHasExtendTopology)
				{
					// [#473] Grid preset: commit values + regenerate once the switched build
					// gun's hologram is ready (same deferral the module replay uses). Guarded
					// by the arm serial ApplyPreset just stamped.
					ApplyPresetValuesWhenHologramReady(MakeShared<FSFRestorePreset>(Preset), ArmSerial, 12, 2);
				}
				PendingRecentArmName = Name;
				const FText Kind = (Preset.PresetKind == ESFRestorePresetKind::Module)
					? NSLOCTEXT("SmartFoundations", "Restore_RecentKindModule", "module")
					: NSLOCTEXT("SmartFoundations", "Restore_RecentKindGrid", "grid preset");
				if (Subsystem.IsValid())
				{
					Subsystem->ShowSmartNotice(
						FText::Format(
							NSLOCTEXT("SmartFoundations", "Restore_RecentArmed", "Restore: {0} ({1}/{2}) - {3}"),
							FText::FromString(Preset.Name),
							FText::AsNumber(RecentCycleIndex + 1),
							FText::AsNumber(RecentPresetNames.Num()),
							Kind).ToString(),
						4.0f);
				}
				return;
			}
		}

		// [#473] Silently drop entries that were deleted or can't arm right now (locked recipe,
		// missing building, ...) and keep stepping in the same direction (maintainer decision).
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
			TEXT("[SmartRestore][#473] Dropping recent '%s' (missing or failed to arm)"), *Name);
		RecentPresetNames.RemoveAt(RecentCycleIndex);
		// Walking older: the next-older entry slid into this slot - step back one so the loop's
		// +1 lands on it (index -1 == INDEX_NONE re-enters the first-step branch, which resolves
		// to slot 0: exactly the element that slid down). Walking newer: the loop's -1 from the
		// unchanged index lands on the next-newer entry, with the modulo handling the wrap.
		if (Direction > 0)
		{
			RecentCycleIndex -= 1;
		}
	}

	if (Subsystem.IsValid())
	{
		Subsystem->ShowSmartNotice(
			NSLOCTEXT("SmartFoundations", "Restore_RecentNone",
				"No recent restores this session - apply one from the Smart Panel first").ToString(),
			4.0f);
	}
}

void USFRestoreService::OnRecentCycleHoldReleased()
{
	RecentCycleIndex = INDEX_NONE;
	if (!PendingRecentArmName.IsEmpty())
	{
		const FString Name = PendingRecentArmName;
		PendingRecentArmName.Empty();
		RecordRecentPreset(Name);
	}
}

void USFRestoreService::ApplyPresetValuesWhenHologramReady(TSharedRef<const FSFRestorePreset> Preset, uint64 ExpectedSerial, int32 AttemptsRemaining, int32 SettleTicksRemaining)
{
	// Staleness guard: only a NEWER arm supersedes this deferral. Deliberately NOT keyed on
	// ActiveRestorePresetName - when cycling module -> grid preset, the new hologram's
	// registration tears down the module's restored-Extend session, and that cleanup empties
	// the name (SFSubsystem_HologramLifecycle "changed away from restored Extend source").
	// That teardown is correct AND this deferral must still run after it.
	if (!Subsystem.IsValid() || ArmSerial != ExpectedSerial)
	{
		return;
	}

	Subsystem->PollForActiveHologram();
	AFGHologram* ActiveHologram = Subsystem->GetActiveHologram();
	if (IsActiveHologramReadyForPreset(ActiveHologram, *Preset))
	{
		if (SettleTicksRemaining > 0)
		{
			UWorld* World = Subsystem->GetWorld();
			if (!World)
			{
				return;
			}
			TWeakObjectPtr<USFRestoreService> WeakThis(this);
			FTimerDelegate SettleDelegate;
			SettleDelegate.BindLambda([WeakThis, Preset, ExpectedSerial, AttemptsRemaining, SettleTicksRemaining]()
			{
				if (WeakThis.IsValid())
				{
					WeakThis->ApplyPresetValuesWhenHologramReady(Preset, ExpectedSerial, AttemptsRemaining, SettleTicksRemaining - 1);
				}
			});
			World->GetTimerManager().SetTimerForNextTick(SettleDelegate);
			return;
		}

		// The panel's ApplyCurrentValues in miniature: commit the captured values, then
		// regenerate the child grid - UpdateCounterState alone spawns/repositions nothing.
		// AC settings are re-applied too: hologram registration reset the runtime settings
		// AFTER ApplyPreset had applied them (ResetAutoConnectRuntimeSettings on register).
		Subsystem->UpdateCounterState(BuildCounterStateFromPreset(Subsystem->GetCounterState(), *Preset));
		if (Preset->CaptureFlags.bAutoConnect)
		{
			Subsystem->SetAutoConnectRuntimeSettingsFromPreset(Preset->AutoConnect);
		}
		if (!Subsystem->IsExtendModeActive())
		{
			Subsystem->RegenerateChildHologramGrid();
		}
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
			TEXT("[SmartRestore][#473] Deferred grid-preset values applied for '%s' (hologram %s)"),
			*Preset->Name, *GetNameSafe(ActiveHologram));
		return;
	}

	if (AttemptsRemaining <= 0)
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore][#473] Gave up waiting for hologram for grid preset '%s'"), *Preset->Name);
		return;
	}

	UWorld* World = Subsystem->GetWorld();
	if (!World)
	{
		return;
	}
	TWeakObjectPtr<USFRestoreService> WeakThis(this);
	FTimerDelegate RetryDelegate;
	RetryDelegate.BindLambda([WeakThis, Preset, ExpectedSerial, AttemptsRemaining, SettleTicksRemaining]()
	{
		if (WeakThis.IsValid())
		{
			WeakThis->ApplyPresetValuesWhenHologramReady(Preset, ExpectedSerial, AttemptsRemaining - 1, SettleTicksRemaining);
		}
	});
	World->GetTimerManager().SetTimerForNextTick(RetryDelegate);
}

bool USFRestoreService::ValidatePresetUnlocks(const FSFRestorePreset& Preset, FString& OutFailureReason) const
{
	OutFailureReason.Empty();
	auto BuildableName = [](UClass* Class) -> FText
	{
		const AFGBuildable* Defaults = Class && Class->IsChildOf(AFGBuildable::StaticClass())
			? Cast<AFGBuildable>(Class->GetDefaultObject()) : nullptr;
		return Defaults && !Defaults->mDisplayName.IsEmpty()
			? Defaults->mDisplayName : FText::FromString(GetNameSafe(Class));
	};

	if (!Subsystem.IsValid())
	{
		OutFailureReason = NSLOCTEXT("SmartFoundations", "Restore_SubsystemUnavailable", "Smart subsystem is unavailable").ToString();
		return false;
	}

	UWorld* World = Subsystem->GetWorld();
	AFGRecipeManager* RecipeManager = World ? AFGRecipeManager::Get(World) : nullptr;
	if (!RecipeManager)
	{
		OutFailureReason = NSLOCTEXT("SmartFoundations", "Restore_RecipeManagerUnavailable", "Recipe manager is unavailable").ToString();
		return false;
	}

	TArray<TSubclassOf<UFGRecipe>> AvailableRecipes;
	RecipeManager->GetAllAvailableRecipes(AvailableRecipes);

	TMap<FString, TSubclassOf<UFGRecipe>> AvailableRecipesByName;
	for (const TSubclassOf<UFGRecipe>& Recipe : AvailableRecipes)
	{
		if (Recipe)
		{
			AvailableRecipesByName.Add(Recipe->GetName(), Recipe);
		}
	}

	TArray<FString> Failures;
	auto AddFailure = [&Failures](const FString& Failure)
	{
		if (!Failures.Contains(Failure))
		{
			Failures.Add(Failure);
		}
	};

	auto FindAvailableRecipe = [&](const FString& RecipeClassName, const FString& Context) -> TSubclassOf<UFGRecipe>
	{
		if (RecipeClassName.IsEmpty())
		{
			return nullptr;
		}

		if (TSubclassOf<UFGRecipe>* FoundRecipe = AvailableRecipesByName.Find(RecipeClassName))
		{
			return *FoundRecipe;
		}

		AddFailure(FText::Format(NSLOCTEXT("SmartFoundations", "Restore_RecipeLocked", "{0} recipe '{1}' is not unlocked"), FText::FromString(Context), FText::FromString(RecipeClassName)).ToString());
		return nullptr;
	};

	auto ValidateBuildClass = [&](const FString& BuildClassName, const FString& Context, TSubclassOf<UFGRecipe> RelatedRecipe = nullptr)
	{
		if (BuildClassName.IsEmpty())
		{
			return;
		}

		UClass* BuildClass = FindBuildableClassByName(BuildClassName);
		if (!BuildClass && RelatedRecipe)
		{
			UClass* ProductBuildClass = GetFirstBuildableProductClass(RelatedRecipe);
			if (ProductBuildClass && ProductBuildClass->GetName() == BuildClassName)
			{
				BuildClass = ProductBuildClass;
			}
		}

		if (!BuildClass)
		{
			AddFailure(FText::Format(NSLOCTEXT("SmartFoundations", "Restore_BuildableMissing", "{0} buildable '{1}' could not be resolved"), FText::FromString(Context), FText::FromString(BuildClassName)).ToString());
			return;
		}

		TSubclassOf<AFGBuildable> BuildableClass(BuildClass);
		if (!RecipeManager->IsBuildingAvailable(BuildableClass))
		{
			AddFailure(FText::Format(NSLOCTEXT("SmartFoundations", "Restore_BuildableLocked", "{0} buildable '{1}' is not unlocked"), FText::FromString(Context), BuildableName(BuildClass)).ToString());
		}
	};

	auto ValidateRecipeProductBuildable = [&](TSubclassOf<UFGRecipe> Recipe, const FString& Context)
	{
		UClass* BuildClass = GetFirstBuildableProductClass(Recipe);
		if (!BuildClass)
		{
			return;
		}

		TSubclassOf<AFGBuildable> BuildableClass(BuildClass);
		if (!RecipeManager->IsBuildingAvailable(BuildableClass))
		{
			AddFailure(FText::Format(NSLOCTEXT("SmartFoundations", "Restore_BuildableLocked", "{0} buildable '{1}' is not unlocked"), FText::FromString(Context), BuildableName(BuildClass)).ToString());
		}
	};

	UClass* PresetBuildClass = nullptr;
	if (!Preset.BuildingClassName.IsEmpty())
	{
		const FString Context = NSLOCTEXT("SmartFoundations", "Restore_ContextBuilding", "Preset building").ToString();
		TSubclassOf<UFGRecipe> BuildRecipe = FindAvailableRecipe(Preset.BuildingClassName, Context);
		ValidateRecipeProductBuildable(BuildRecipe, Context);
		PresetBuildClass = GetFirstBuildableProductClass(BuildRecipe);
	}

	if (Preset.CaptureFlags.bRecipe && !Preset.RecipeClassName.IsEmpty())
	{
		TSubclassOf<UFGRecipe> ProductionRecipe = FindAvailableRecipe(Preset.RecipeClassName, NSLOCTEXT("SmartFoundations", "Restore_ContextProduction", "Production").ToString());
		if (ProductionRecipe && PresetBuildClass)
		{
			UFGRecipe* RecipeCDO = ProductionRecipe->GetDefaultObject<UFGRecipe>();
			TArray<TSubclassOf<UObject>> ProducedIn;
			if (RecipeCDO)
			{
				RecipeCDO->GetProducedIn(ProducedIn);
			}

			bool bCompatible = false;
			for (const TSubclassOf<UObject>& ProducerClass : ProducedIn)
			{
				if (ProducerClass && PresetBuildClass->IsChildOf(ProducerClass))
				{
					bCompatible = true;
					break;
				}
			}

			if (!bCompatible)
			{
				AddFailure(FText::Format(NSLOCTEXT("SmartFoundations", "Restore_RecipeIncompatible", "Production recipe '{0}' is not valid for buildable '{1}'"),
					FText::FromString(Preset.RecipeClassName), BuildableName(PresetBuildClass)).ToString());
			}
		}
	}

	if (Preset.CaptureFlags.bAutoConnect)
	{
		AFGPlayerController* PlayerController = World ? World->GetFirstPlayerController<AFGPlayerController>() : nullptr;
		auto ValidateBeltTier = [&](int32 Tier, const TCHAR* Context)
		{
			if (Tier <= 0)
			{
				return;
			}

			if (!PlayerController || !Subsystem->GetBeltClassForTier(Tier, PlayerController))
			{
				AddFailure(FText::Format(NSLOCTEXT("SmartFoundations", "Restore_BeltTierLocked", "Auto-connect {0} belt tier Mk{1} is not unlocked"), FText::FromString(Context), FText::AsNumber(Tier)).ToString());
			}
		};
		auto ValidatePipeTier = [&](int32 Tier, const TCHAR* Context)
		{
			if (Tier <= 0)
			{
				return;
			}

			if (!PlayerController || !Subsystem->GetPipeClassForTier(Tier, Preset.AutoConnect.bPipeIndicator, PlayerController))
			{
				AddFailure(FText::Format(NSLOCTEXT("SmartFoundations", "Restore_PipeTierLocked", "Auto-connect {0} pipe tier Mk{1} is not unlocked"), FText::FromString(Context), FText::AsNumber(Tier)).ToString());
			}
		};

		if (Preset.AutoConnect.bBeltEnabled)
		{
			ValidateBeltTier(Preset.AutoConnect.BeltTierMain, *NSLOCTEXT("SmartFoundations", "Restore_ContextMain", "main").ToString());
			ValidateBeltTier(Preset.AutoConnect.BeltTierToBuilding, *NSLOCTEXT("SmartFoundations", "Restore_ContextToBuilding", "to-building").ToString());
		}
		if (Preset.AutoConnect.bPipeEnabled)
		{
			ValidatePipeTier(Preset.AutoConnect.PipeTierMain, *NSLOCTEXT("SmartFoundations", "Restore_ContextMain", "main").ToString());
			ValidatePipeTier(Preset.AutoConnect.PipeTierToBuilding, *NSLOCTEXT("SmartFoundations", "Restore_ContextToBuilding", "to-building").ToString());
		}
	}

	if (Preset.bHasExtendTopology)
	{
		for (const FSFCloneHologram& Child : Preset.ExtendCloneTopology.ChildHolograms)
		{
			const FString Context = FText::Format(NSLOCTEXT("SmartFoundations", "Restore_ContextExtendPart", "Extend {0} '{1}'"),
				Child.Role.IsEmpty() ? NSLOCTEXT("SmartFoundations", "Restore_ContextComponent", "component") : FText::FromString(Child.Role),
				FText::FromString(Child.HologramId)).ToString();
			TSubclassOf<UFGRecipe> ChildRecipe = FindAvailableRecipe(Child.RecipeClass, Context);
			ValidateRecipeProductBuildable(ChildRecipe, Context);
			ValidateBuildClass(Child.BuildClass, Context, ChildRecipe);
		}
	}

	if (Failures.Num() == 0)
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
			TEXT("[SmartRestore] Preset unlock validation passed: preset='%s' children=%d"),
			*Preset.Name,
			Preset.bHasExtendTopology ? Preset.ExtendCloneTopology.ChildHolograms.Num() : 0);
		return true;
	}

	TArray<FString> ReportedFailures;
	const int32 MaxReportedFailures = 8;
	for (int32 Index = 0; Index < FMath::Min(Failures.Num(), MaxReportedFailures); ++Index)
	{
		ReportedFailures.Add(Failures[Index]);
	}
	if (Failures.Num() > MaxReportedFailures)
	{
		ReportedFailures.Add(FText::Format(NSLOCTEXT("SmartFoundations", "Restore_MoreFailures", "and {0} more"), FText::AsNumber(Failures.Num() - MaxReportedFailures)).ToString());
	}

	OutFailureReason = FString::Join(ReportedFailures, TEXT("; "));
	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
		TEXT("[SmartRestore] Preset unlock validation failed: preset='%s' failures=%s"),
		*Preset.Name,
		*OutFailureReason);
	return false;
}

void USFRestoreService::ClearActiveRestoreSession(const TCHAR* Reason)
{
	if (auto* Gun = RestoreBuildGun.Get())
		Gun->mOnStateChanged.RemoveDynamic(this, &USFRestoreService::OnRestoreBuildGunStateChanged);
	RestoreBuildGun.Reset();
	bAwaitingBuildState = false;
	if (Subsystem.IsValid())
		if (auto* World = Subsystem->GetWorld()) World->GetTimerManager().ClearTimer(RestoreReplayTimer);
	if (!bRestoreSessionActive && ActiveRestorePresetName.IsEmpty())
	{
		return;
	}

	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
		TEXT("[SmartRestore] Cleared active restore session: preset='%s' reason=%s"),
		*ActiveRestorePresetName,
		Reason ? Reason : TEXT("Unknown"));

	bRestoreSessionActive = false;
	ActiveRestorePresetName.Empty();
}

bool USFRestoreService::IsAwaitingBuildState(const AFGBuildGun* BuildGun) const
{
    return bRestoreSessionActive && bAwaitingBuildState && IsValid(BuildGun)
        && RestoreBuildGun.Get() == BuildGun && Subsystem.IsValid()
        && BuildGun->GetWorld() == Subsystem->GetWorld();
}

void USFRestoreService::OnRestoreBuildGunStateChanged(EBuildGunState NewState)
{
    if (!bRestoreSessionActive) return;
    if (NewState == EBuildGunState::BGS_BUILD) bAwaitingBuildState = false;
    else if (Subsystem.IsValid()) Subsystem->AbortRestoreSession(TEXT("Native build gun changed state"));
}

void USFRestoreService::BeginDestroy()
{
    if (auto* Gun = RestoreBuildGun.Get())
        Gun->mOnStateChanged.RemoveDynamic(this, &USFRestoreService::OnRestoreBuildGunStateChanged);
    if (Subsystem.IsValid())
        if (auto* World = Subsystem->GetWorld(); World && !World->bIsTearingDown)
            World->GetTimerManager().ClearTimer(RestoreReplayTimer);
    RestoreBuildGun.Reset();
    Super::BeginDestroy();
}

void USFRestoreService::ReplayExtendTopologyWhenHologramReady(
    TSharedRef<const FSFRestorePreset> Preset, uint64 ExpectedSerial,
    TWeakObjectPtr<UWorld> ExpectedWorld, TWeakObjectPtr<AFGHologram> LastAttemptedRoot,
    TWeakObjectPtr<AFGHologram> SettlingRoot, int32 SettleTicksRemaining)
{
    // One watcher belongs to the immutable module arm, not to a transient vanilla
    // preview actor. A new arm (including the same preset name) supersedes it.
    const auto IsCurrentArm = [&]()
    {
        return Subsystem.IsValid() && ExpectedWorld.IsValid()
            && Subsystem->GetWorld() == ExpectedWorld.Get() && ArmSerial == ExpectedSerial
            && bRestoreSessionActive && ActiveRestorePresetName == Preset->Name;
    };
    if (!IsCurrentArm()) return;
    auto* Gun = RestoreBuildGun.Get();
    if (!IsValid(Gun) || Gun->GetWorld() != ExpectedWorld.Get())
    {
        ClearActiveRestoreSession(TEXT("Restore build gun generation changed"));
        return;
    }
    if (Gun->IsInState(EBuildGunState::BGS_BUILD)) bAwaitingBuildState = false;
    // A delayed native equip is still entering Build, rather than leaving it.
    // Explicit native state changes and Unequipped cancel through their own callbacks.
    if (!bAwaitingBuildState) Subsystem->PollForActiveHologram();
    if (!IsCurrentArm()) return; // registration can end an incompatible module session

    AFGHologram* Root = Subsystem->GetActiveHologram();
    USFExtendService* Extend = Subsystem->GetExtendService();
    TArray<TSubclassOf<UFGConstructDisqualifier>> Disqualifiers;
    if (IsValid(Root)) Root->GetConstructDisqualifiers(Disqualifiers);
    const bool NativeFrameReady = !Disqualifiers.Contains(UFGCDInitializing::StaticClass())
        && !Disqualifiers.Contains(UFGCDInvalidAimLocation::StaticClass());
    // A canceled Extend preview can leave a plan without any constructed actors.
    // The new module can replace that plan once actual build wiring has finished.
    const bool Ready = !bAwaitingBuildState && Extend && !Extend->IsPostBuildWiringInProgress()
        && IsActiveHologramReadyForPreset(Root, *Preset)
        && Root->HasActorBegunPlay() && !Root->IsActorBeingDestroyed()
        && Root->GetWorld() == ExpectedWorld.Get() && !Root->IsHidden() && NativeFrameReady;
    bool Settling = false;
    if (Ready && Root != LastAttemptedRoot.Get())
    {
        if (Root != SettlingRoot.Get())
        {
            SettlingRoot = Root;
            SettleTicksRemaining = 2;
        }
        if (SettleTicksRemaining > 0)
        {
            --SettleTicksRemaining;
            Settling = true;
        }
        else
        {
            Subsystem->UpdateCounterState(BuildCounterStateFromPreset(Subsystem->GetCounterState(), *Preset));
            if (!IsCurrentArm()) return;
            // RegisterActiveHologram resets these per-build values during cold entry.
            if (Preset->CaptureFlags.bAutoConnect)
                Subsystem->SetAutoConnectRuntimeSettingsFromPreset(Preset->AutoConnect);
            const bool Applied = Extend->ReplayRestoreCloneTopology(Root, Preset->ExtendCloneTopology);
            if (!IsCurrentArm()) return; // Native spawn callbacks can supersede this arm.
            if (!Applied)
            {
                Extend->ClearRestoredCloneTopologySession(TEXT("Restore preview could not materialize the complete topology"));
                ClearActiveRestoreSession(TEXT("Restore preview materialization failed"));
                UE_LOG(LogSmartFoundations, Warning, TEXT("Restore preset '%s' could not create its preview; no construction was submitted"), *Preset->Name);
                return;
            }
            LastAttemptedRoot = Root;
            SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
                TEXT("[SmartRestore] Module preview arm=%llu parent=%s applied=%d"),
                ExpectedSerial, *GetNameSafe(Root), Applied ? 1 : 0);
        }
    }
    else if (!Ready)
    {
        SettlingRoot.Reset();
        SettleTicksRemaining = 2;
    }

    if (!IsCurrentArm()) return;
    TWeakObjectPtr<USFRestoreService> WeakThis(this);
    FTimerDelegate Next;
    Next.BindLambda([WeakThis, Preset, ExpectedSerial, ExpectedWorld, LastAttemptedRoot, SettlingRoot, SettleTicksRemaining]()
    {
        if (WeakThis.IsValid())
            WeakThis->ReplayExtendTopologyWhenHologramReady(Preset, ExpectedSerial, ExpectedWorld,
                LastAttemptedRoot, SettlingRoot, SettleTicksRemaining);
    });
    // Native aim may remain invalid for an arbitrary time. Keep the arm alive
    // without a per-frame retry loop; only a newly observed parent settles at tick rate.
    if (Settling) RestoreReplayTimer = ExpectedWorld->GetTimerManager().SetTimerForNextTick(Next);
    else
    {
        ExpectedWorld->GetTimerManager().SetTimer(RestoreReplayTimer, Next, 0.1f, false);
    }
}

// ============================================================================
// JSON Serialization
// ============================================================================

TSharedPtr<FJsonObject> USFRestoreService::PresetToJson(const FSFRestorePreset& Preset) const
{
	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();

	Root->SetStringField(TEXT("name"), Preset.Name);
	Root->SetStringField(TEXT("buildingClassName"), Preset.BuildingClassName);
	Root->SetNumberField(TEXT("version"), Preset.Version);
	// #427 v3: kind token (informational on read - Kind is always re-derived from topology
	// presence via NormalizeKind, so a hand-edited kind can never desync from the data).
	Root->SetStringField(TEXT("kind"), Preset.IsModule() ? TEXT("module") : TEXT("gridPreset"));
	Root->SetStringField(TEXT("description"), Preset.Description);
	Root->SetStringField(TEXT("createdAt"), Preset.CreatedAt);
	Root->SetStringField(TEXT("updatedAt"), Preset.UpdatedAt);

	TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();
	Metadata->SetStringField(TEXT("description"), Preset.Description);
	Metadata->SetStringField(TEXT("createdAt"), Preset.CreatedAt);
	Metadata->SetStringField(TEXT("updatedAt"), Preset.UpdatedAt);
	Root->SetObjectField(TEXT("metadata"), Metadata);

	// Capture flags
	TSharedPtr<FJsonObject> Flags = MakeShared<FJsonObject>();
	Flags->SetBoolField(TEXT("grid"), Preset.CaptureFlags.bGrid);
	Flags->SetBoolField(TEXT("spacing"), Preset.CaptureFlags.bSpacing);
	Flags->SetBoolField(TEXT("steps"), Preset.CaptureFlags.bSteps);
	Flags->SetBoolField(TEXT("stagger"), Preset.CaptureFlags.bStagger);
	Flags->SetBoolField(TEXT("rotation"), Preset.CaptureFlags.bRotation);
	Flags->SetBoolField(TEXT("recipe"), Preset.CaptureFlags.bRecipe);
	Flags->SetBoolField(TEXT("autoConnect"), Preset.CaptureFlags.bAutoConnect);
	Root->SetObjectField(TEXT("captureFlags"), Flags);

	// Conditional field groups — only serialize fields whose flag is true
	if (Preset.CaptureFlags.bGrid)
	{
		TSharedPtr<FJsonObject> Grid = MakeShared<FJsonObject>();
		Grid->SetNumberField(TEXT("x"), Preset.GridCounters.X);
		Grid->SetNumberField(TEXT("y"), Preset.GridCounters.Y);
		Grid->SetNumberField(TEXT("z"), Preset.GridCounters.Z);
		Root->SetObjectField(TEXT("grid"), Grid);
	}

	if (Preset.CaptureFlags.bSpacing)
	{
		TSharedPtr<FJsonObject> Spacing = MakeShared<FJsonObject>();
		Spacing->SetNumberField(TEXT("x"), Preset.SpacingX);
		Spacing->SetNumberField(TEXT("y"), Preset.SpacingY);
		Spacing->SetNumberField(TEXT("z"), Preset.SpacingZ);
		Spacing->SetStringField(TEXT("mode"), SpacingModeToToken(Preset.SpacingMode));
		Spacing->SetStringField(TEXT("axis"), AxisToToken(Preset.SpacingAxis));
		Root->SetObjectField(TEXT("spacing"), Spacing);
	}

	if (Preset.CaptureFlags.bSteps)
	{
		TSharedPtr<FJsonObject> Steps = MakeShared<FJsonObject>();
		Steps->SetNumberField(TEXT("x"), Preset.StepsX);
		Steps->SetNumberField(TEXT("y"), Preset.StepsY);
		Steps->SetStringField(TEXT("axis"), AxisToToken(Preset.StepsAxis));
		Root->SetObjectField(TEXT("steps"), Steps);
	}

	if (Preset.CaptureFlags.bStagger)
	{
		TSharedPtr<FJsonObject> Stagger = MakeShared<FJsonObject>();
		Stagger->SetNumberField(TEXT("x"), Preset.StaggerX);
		Stagger->SetNumberField(TEXT("y"), Preset.StaggerY);
		Stagger->SetNumberField(TEXT("zx"), Preset.StaggerZX);
		Stagger->SetNumberField(TEXT("zy"), Preset.StaggerZY);
		Stagger->SetStringField(TEXT("axis"), AxisToToken(Preset.StaggerAxis));
		Root->SetObjectField(TEXT("stagger"), Stagger);
	}

	if (Preset.CaptureFlags.bRotation)
	{
		Root->SetNumberField(TEXT("rotationZ"), Preset.RotationZ);
		// [#372/#419] progression axis - the geometry-affecting selector the v2 format dropped.
		Root->SetStringField(TEXT("rotationAxis"), AxisToToken(Preset.RotationAxis));
	}

	if (Preset.CaptureFlags.bRecipe)
	{
		// #427: explicit production-recipe state ("No recipe" is a restorable value).
		Root->SetBoolField(TEXT("hasProductionRecipe"), Preset.bHasProductionRecipe);
		if (Preset.bHasProductionRecipe && !Preset.RecipeClassName.IsEmpty())
		{
			Root->SetStringField(TEXT("recipeClassName"), Preset.RecipeClassName);
		}
	}

	if (Preset.CaptureFlags.bAutoConnect)
	{
		TSharedPtr<FJsonObject> AC = MakeShared<FJsonObject>();
		AC->SetBoolField(TEXT("beltEnabled"), Preset.AutoConnect.bBeltEnabled);
		AC->SetNumberField(TEXT("beltTierMain"), Preset.AutoConnect.BeltTierMain);
		AC->SetNumberField(TEXT("beltTierToBuilding"), Preset.AutoConnect.BeltTierToBuilding);
		AC->SetBoolField(TEXT("chainDistributors"), Preset.AutoConnect.bChainDistributors);
		AC->SetNumberField(TEXT("beltRoutingMode"), Preset.AutoConnect.BeltRoutingMode);
		AC->SetNumberField(TEXT("liftUsageMode"), Preset.AutoConnect.LiftUsageMode);
		AC->SetBoolField(TEXT("pipeEnabled"), Preset.AutoConnect.bPipeEnabled);
		AC->SetNumberField(TEXT("pipeTierMain"), Preset.AutoConnect.PipeTierMain);
		AC->SetNumberField(TEXT("pipeTierToBuilding"), Preset.AutoConnect.PipeTierToBuilding);
		AC->SetBoolField(TEXT("pipeIndicator"), Preset.AutoConnect.bPipeIndicator);
		AC->SetNumberField(TEXT("pipeRoutingMode"), Preset.AutoConnect.PipeRoutingMode);
		AC->SetBoolField(TEXT("powerEnabled"), Preset.AutoConnect.bPowerEnabled);
		AC->SetNumberField(TEXT("powerGridAxis"), Preset.AutoConnect.PowerGridAxis);
		AC->SetNumberField(TEXT("powerReserved"), Preset.AutoConnect.PowerReserved);
		Root->SetObjectField(TEXT("autoConnect"), AC);
	}

	if (Preset.bHasExtendTopology)
	{
		Root->SetObjectField(TEXT("extendCloneTopology"), CloneTopologyToJson(Preset.ExtendCloneTopology));
	}

	return Root;
}

bool USFRestoreService::JsonToPreset(const TSharedPtr<FJsonObject>& JsonObj, FSFRestorePreset& OutPreset) const
{
	if (!JsonObj.IsValid())
	{
		return false;
	}

	OutPreset = FSFRestorePreset();

	OutPreset.Name = JsonObj->GetStringField(TEXT("name"));
	OutPreset.BuildingClassName = JsonObj->GetStringField(TEXT("buildingClassName"));
	double VersionValue = 0.0;
	if (!JsonObj->TryGetNumberField(TEXT("version"), VersionValue))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] JsonToPreset rejected preset '%s': missing version"),
			*OutPreset.Name);
		return false;
	}

	OutPreset.Version = static_cast<int32>(VersionValue);
	if (OutPreset.Version < SF_RESTORE_MIN_SUPPORTED_PRESET_VERSION || OutPreset.Version > SF_RESTORE_PRESET_VERSION)
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] JsonToPreset rejected preset '%s': unsupported version %d (supported %d-%d)"),
			*OutPreset.Name,
			OutPreset.Version,
			SF_RESTORE_MIN_SUPPORTED_PRESET_VERSION,
			SF_RESTORE_PRESET_VERSION);
		return false;
	}
	JsonObj->TryGetStringField(TEXT("description"), OutPreset.Description);
	JsonObj->TryGetStringField(TEXT("createdAt"), OutPreset.CreatedAt);
	JsonObj->TryGetStringField(TEXT("updatedAt"), OutPreset.UpdatedAt);
	const TSharedPtr<FJsonObject>* MetadataObj = nullptr;
	if (JsonObj->TryGetObjectField(TEXT("metadata"), MetadataObj) && MetadataObj && (*MetadataObj).IsValid())
	{
		(*MetadataObj)->TryGetStringField(TEXT("description"), OutPreset.Description);
		(*MetadataObj)->TryGetStringField(TEXT("createdAt"), OutPreset.CreatedAt);
		(*MetadataObj)->TryGetStringField(TEXT("updatedAt"), OutPreset.UpdatedAt);
	}

	// Capture flags. #427: TryGetBoolField with the struct defaults - these flags gate whether
	// every other group is read, so they were the ONE place the graceful-degradation contract
	// leaked (GetBoolField hard-fails on a missing key; a future/partial code would lose whole
	// groups instead of defaulting).
	const TSharedPtr<FJsonObject>* FlagsObj = nullptr;
	if (JsonObj->TryGetObjectField(TEXT("captureFlags"), FlagsObj) && FlagsObj && (*FlagsObj).IsValid())
	{
		(*FlagsObj)->TryGetBoolField(TEXT("grid"), OutPreset.CaptureFlags.bGrid);
		(*FlagsObj)->TryGetBoolField(TEXT("spacing"), OutPreset.CaptureFlags.bSpacing);
		(*FlagsObj)->TryGetBoolField(TEXT("steps"), OutPreset.CaptureFlags.bSteps);
		(*FlagsObj)->TryGetBoolField(TEXT("stagger"), OutPreset.CaptureFlags.bStagger);
		(*FlagsObj)->TryGetBoolField(TEXT("rotation"), OutPreset.CaptureFlags.bRotation);
		(*FlagsObj)->TryGetBoolField(TEXT("recipe"), OutPreset.CaptureFlags.bRecipe);
		(*FlagsObj)->TryGetBoolField(TEXT("autoConnect"), OutPreset.CaptureFlags.bAutoConnect);
	}

	// Conditional fields
	const TSharedPtr<FJsonObject>* GridObj = nullptr;
	if (OutPreset.CaptureFlags.bGrid && JsonObj->TryGetObjectField(TEXT("grid"), GridObj) && GridObj)
	{
		double Val;
		if ((*GridObj)->TryGetNumberField(TEXT("x"), Val)) OutPreset.GridCounters.X = static_cast<int32>(Val);
		if ((*GridObj)->TryGetNumberField(TEXT("y"), Val)) OutPreset.GridCounters.Y = static_cast<int32>(Val);
		if ((*GridObj)->TryGetNumberField(TEXT("z"), Val)) OutPreset.GridCounters.Z = static_cast<int32>(Val);
	}

	const TSharedPtr<FJsonObject>* SpacingObj = nullptr;
	if (OutPreset.CaptureFlags.bSpacing && JsonObj->TryGetObjectField(TEXT("spacing"), SpacingObj) && SpacingObj)
	{
		double Val;
		if ((*SpacingObj)->TryGetNumberField(TEXT("x"), Val)) OutPreset.SpacingX = static_cast<int32>(Val);
		if ((*SpacingObj)->TryGetNumberField(TEXT("y"), Val)) OutPreset.SpacingY = static_cast<int32>(Val);
		if ((*SpacingObj)->TryGetNumberField(TEXT("z"), Val)) OutPreset.SpacingZ = static_cast<int32>(Val);
		FString Token;
		if ((*SpacingObj)->TryGetStringField(TEXT("mode"), Token)) OutPreset.SpacingMode = TokenToSpacingMode(Token, OutPreset.SpacingMode);
		if ((*SpacingObj)->TryGetStringField(TEXT("axis"), Token)) OutPreset.SpacingAxis = TokenToAxis(Token, OutPreset.SpacingAxis);
	}

	const TSharedPtr<FJsonObject>* StepsObj = nullptr;
	if (OutPreset.CaptureFlags.bSteps && JsonObj->TryGetObjectField(TEXT("steps"), StepsObj) && StepsObj)
	{
		double Val;
		if ((*StepsObj)->TryGetNumberField(TEXT("x"), Val)) OutPreset.StepsX = static_cast<int32>(Val);
		if ((*StepsObj)->TryGetNumberField(TEXT("y"), Val)) OutPreset.StepsY = static_cast<int32>(Val);
		FString Token;
		if ((*StepsObj)->TryGetStringField(TEXT("axis"), Token)) OutPreset.StepsAxis = TokenToAxis(Token, OutPreset.StepsAxis);
	}

	const TSharedPtr<FJsonObject>* StaggerObj = nullptr;
	if (OutPreset.CaptureFlags.bStagger && JsonObj->TryGetObjectField(TEXT("stagger"), StaggerObj) && StaggerObj)
	{
		double Val;
		if ((*StaggerObj)->TryGetNumberField(TEXT("x"), Val)) OutPreset.StaggerX = static_cast<int32>(Val);
		if ((*StaggerObj)->TryGetNumberField(TEXT("y"), Val)) OutPreset.StaggerY = static_cast<int32>(Val);
		if ((*StaggerObj)->TryGetNumberField(TEXT("zx"), Val)) OutPreset.StaggerZX = static_cast<int32>(Val);
		if ((*StaggerObj)->TryGetNumberField(TEXT("zy"), Val)) OutPreset.StaggerZY = static_cast<int32>(Val);
		FString Token;
		if ((*StaggerObj)->TryGetStringField(TEXT("axis"), Token)) OutPreset.StaggerAxis = TokenToAxis(Token, OutPreset.StaggerAxis);
	}

	if (OutPreset.CaptureFlags.bRotation)
	{
		double Val = 0.0;
		if (JsonObj->TryGetNumberField(TEXT("rotationZ"), Val)) OutPreset.RotationZ = static_cast<float>(Val);
		FString Token;
		if (JsonObj->TryGetStringField(TEXT("rotationAxis"), Token)) OutPreset.RotationAxis = TokenToAxis(Token, OutPreset.RotationAxis);
	}

	if (OutPreset.CaptureFlags.bRecipe)
	{
		JsonObj->TryGetStringField(TEXT("recipeClassName"), OutPreset.RecipeClassName);
		// Defensive default: derive from presence, then let an explicit field override. A v3 code
		// missing the field (hand-edited) must not silently clear the user's recipe.
		OutPreset.bHasProductionRecipe = !OutPreset.RecipeClassName.IsEmpty();
		JsonObj->TryGetBoolField(TEXT("hasProductionRecipe"), OutPreset.bHasProductionRecipe);
	}

	const TSharedPtr<FJsonObject>* ACObj = nullptr;
	if (OutPreset.CaptureFlags.bAutoConnect && JsonObj->TryGetObjectField(TEXT("autoConnect"), ACObj) && ACObj)
	{
		double Val;
		(*ACObj)->TryGetBoolField(TEXT("beltEnabled"), OutPreset.AutoConnect.bBeltEnabled);
		if ((*ACObj)->TryGetNumberField(TEXT("beltTierMain"), Val)) OutPreset.AutoConnect.BeltTierMain = static_cast<int32>(Val);
		if ((*ACObj)->TryGetNumberField(TEXT("beltTierToBuilding"), Val)) OutPreset.AutoConnect.BeltTierToBuilding = static_cast<int32>(Val);
		(*ACObj)->TryGetBoolField(TEXT("chainDistributors"), OutPreset.AutoConnect.bChainDistributors);
		if ((*ACObj)->TryGetNumberField(TEXT("beltRoutingMode"), Val)) OutPreset.AutoConnect.BeltRoutingMode = static_cast<int32>(Val);
		if ((*ACObj)->TryGetNumberField(TEXT("liftUsageMode"), Val)) OutPreset.AutoConnect.LiftUsageMode = FMath::Clamp(static_cast<int32>(Val), 0, 2);
		(*ACObj)->TryGetBoolField(TEXT("pipeEnabled"), OutPreset.AutoConnect.bPipeEnabled);
		if ((*ACObj)->TryGetNumberField(TEXT("pipeTierMain"), Val)) OutPreset.AutoConnect.PipeTierMain = static_cast<int32>(Val);
		if ((*ACObj)->TryGetNumberField(TEXT("pipeTierToBuilding"), Val)) OutPreset.AutoConnect.PipeTierToBuilding = static_cast<int32>(Val);
		(*ACObj)->TryGetBoolField(TEXT("pipeIndicator"), OutPreset.AutoConnect.bPipeIndicator);
		if ((*ACObj)->TryGetNumberField(TEXT("pipeRoutingMode"), Val)) OutPreset.AutoConnect.PipeRoutingMode = static_cast<int32>(Val);
		(*ACObj)->TryGetBoolField(TEXT("powerEnabled"), OutPreset.AutoConnect.bPowerEnabled);
		if ((*ACObj)->TryGetNumberField(TEXT("powerGridAxis"), Val)) OutPreset.AutoConnect.PowerGridAxis = static_cast<int32>(Val);
		if ((*ACObj)->TryGetNumberField(TEXT("powerReserved"), Val)) OutPreset.AutoConnect.PowerReserved = static_cast<int32>(Val);
	}

	const TSharedPtr<FJsonObject>* ExtendTopologyObj = nullptr;
	if (JsonObj->TryGetObjectField(TEXT("extendCloneTopology"), ExtendTopologyObj) && ExtendTopologyObj)
	{
		OutPreset.bHasExtendTopology = JsonToCloneTopology(*ExtendTopologyObj, OutPreset.ExtendCloneTopology);
	}

	// #427: migrate older versions in-place (legacy-implicit defaults, recipe-skip semantics)
	// and run the Kind chokepoint. Every load/import path funnels through here.
	MigratePresetToCurrentVersion(OutPreset);

	return true;
}

// ============================================================================
// File I/O
// ============================================================================

FString USFRestoreService::GetPresetsDir() const
{
	return FPaths::Combine(FPaths::ProjectUserDir(), TEXT("SmartFoundations"), TEXT("Presets"));
}

FString USFRestoreService::SanitizeFileName(const FString& Name) const
{
	FString Sanitized;
	for (const TCHAR Ch : Name)
	{
		if (FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-') || Ch == TEXT(' '))
		{
			Sanitized += Ch;
		}
	}
	// Replace spaces with underscores for the filename
	Sanitized.ReplaceInline(TEXT(" "), TEXT("_"));
	if (Sanitized.IsEmpty())
	{
		Sanitized = TEXT("unnamed");
	}
	return Sanitized;
}

FString USFRestoreService::GetPresetFilePath(const FString& Name) const
{
	return FPaths::Combine(GetPresetsDir(), SanitizeFileName(Name) + TEXT(".json"));
}

bool USFRestoreService::SavePreset(const FSFRestorePreset& Preset)
{
	// Update timestamp
	FSFRestorePreset MutablePreset = Preset;
	MutablePreset.Version = SF_RESTORE_PRESET_VERSION;
	const FString NowIso = FDateTime::UtcNow().ToIso8601();
	if (MutablePreset.CreatedAt.IsEmpty())
	{
		MutablePreset.CreatedAt = NowIso;
	}
	MutablePreset.UpdatedAt = NowIso;

	const FString FilePath = GetPresetFilePath(MutablePreset.Name);
	const FString Dir = FPaths::GetPath(FilePath);

	// Check for filename collisions — different preset names can map to the same file
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (PlatformFile.FileExists(*FilePath))
	{
		FString ExistingJson;
		if (FFileHelper::LoadFileToString(ExistingJson, *FilePath))
		{
			TSharedPtr<FJsonObject> ExistingObj;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ExistingJson);
			if (FJsonSerializer::Deserialize(Reader, ExistingObj) && ExistingObj.IsValid())
			{
				FString ExistingName = ExistingObj->GetStringField(TEXT("name"));
				if (ExistingName != MutablePreset.Name)
				{
					SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
						TEXT("[SmartRestore] SavePreset: Name collision — '%s' would overwrite '%s' at %s"),
						*MutablePreset.Name, *ExistingName, *FilePath);
					return false;
				}

				FSFRestorePreset ExistingPreset;
				if (JsonToPreset(ExistingObj, ExistingPreset))
				{
					if (!ExistingPreset.CreatedAt.IsEmpty())
					{
						MutablePreset.CreatedAt = ExistingPreset.CreatedAt;
					}
					if (MutablePreset.Description.IsEmpty() && !ExistingPreset.Description.IsEmpty())
					{
						MutablePreset.Description = ExistingPreset.Description;
					}
				}
			}
		}
	}

	// Ensure directory exists
	if (!PlatformFile.DirectoryExists(*Dir))
	{
		PlatformFile.CreateDirectoryTree(*Dir);
	}

	// Serialize to JSON
	TSharedPtr<FJsonObject> JsonObj = PresetToJson(MutablePreset);
	FString JsonString;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonString);
	FJsonSerializer::Serialize(JsonObj.ToSharedRef(), Writer);

	// Write to file
	if (!FFileHelper::SaveStringToFile(JsonString, *FilePath))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] Failed to save preset '%s' to %s"),
			*MutablePreset.Name, *FilePath);
		return false;
	}

	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
		TEXT("[SmartRestore] Saved preset '%s' to %s"),
		*MutablePreset.Name, *FilePath);
	return true;
}

bool USFRestoreService::DeletePreset(const FString& Name)
{
	const FString FilePath = GetPresetFilePath(Name);

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.FileExists(*FilePath))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] Preset '%s' not found at %s"), *Name, *FilePath);
		return false;
	}

	if (!PlatformFile.DeleteFile(*FilePath))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] Failed to delete preset '%s' at %s"), *Name, *FilePath);
		return false;
	}

	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log, TEXT("[SmartRestore] Deleted preset '%s'"), *Name);
	return true;
}

TArray<FSFRestorePreset> USFRestoreService::LoadAllPresets() const
{
	TArray<FSFRestorePreset> Presets;
	const FString Dir = GetPresetsDir();

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.DirectoryExists(*Dir))
	{
		return Presets;
	}

	TArray<FString> FoundFiles;
	IFileManager::Get().FindFiles(FoundFiles, *FPaths::Combine(Dir, TEXT("*.json")), true, false);

	for (const FString& FileName : FoundFiles)
	{
		const FString FilePath = FPaths::Combine(Dir, FileName);
		FString JsonString;
		if (!FFileHelper::LoadFileToString(JsonString, *FilePath))
		{
			SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
				TEXT("[SmartRestore] Failed to read preset file %s"), *FilePath);
			continue;
		}

		TSharedPtr<FJsonObject> JsonObj;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
		if (!FJsonSerializer::Deserialize(Reader, JsonObj) || !JsonObj.IsValid())
		{
			SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
				TEXT("[SmartRestore] Failed to parse preset file %s"), *FilePath);
			continue;
		}

		FSFRestorePreset Preset;
		if (JsonToPreset(JsonObj, Preset))
		{
			Presets.Add(MoveTemp(Preset));
		}
	}

	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
		TEXT("[SmartRestore] Loaded %d presets from %s"), Presets.Num(), *Dir);
	return Presets;
}

FSFRestorePreset USFRestoreService::LoadPreset(const FString& Name, bool& bOutFound) const
{
	bOutFound = false;
	const FString FilePath = GetPresetFilePath(Name);

	FString JsonString;
	if (!FFileHelper::LoadFileToString(JsonString, *FilePath))
	{
		return FSFRestorePreset();
	}

	TSharedPtr<FJsonObject> JsonObj;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
	if (!FJsonSerializer::Deserialize(Reader, JsonObj) || !JsonObj.IsValid())
	{
		return FSFRestorePreset();
	}

	FSFRestorePreset Preset;
	bOutFound = JsonToPreset(JsonObj, Preset);
	return Preset;
}

TArray<FString> USFRestoreService::GetPresetNames() const
{
	TArray<FString> Names;
	const FString Dir = GetPresetsDir();

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.DirectoryExists(*Dir))
	{
		return Names;
	}

	TArray<FString> FoundFiles;
	IFileManager::Get().FindFiles(FoundFiles, *FPaths::Combine(Dir, TEXT("*.json")), true, false);

	for (const FString& FileName : FoundFiles)
	{
		const FString FilePath = FPaths::Combine(Dir, FileName);
		FString JsonString;
		if (FFileHelper::LoadFileToString(JsonString, *FilePath))
		{
			TSharedPtr<FJsonObject> JsonObj;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
			if (FJsonSerializer::Deserialize(Reader, JsonObj) && JsonObj.IsValid())
			{
				FString PresetName;
				if (JsonObj->TryGetStringField(TEXT("name"), PresetName) && !PresetName.IsEmpty())
				{
					Names.Add(PresetName);
					continue;
				}
			}
		}
		Names.Add(FPaths::GetBaseFilename(FileName));
	}

	return Names;
}

bool USFRestoreService::PresetExists(const FString& Name) const
{
	const FString FilePath = GetPresetFilePath(Name);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	return PlatformFile.FileExists(*FilePath);
}

// ============================================================================
// Export / Import (compact string)
// ============================================================================

FString USFRestoreService::ExportToString(const FSFRestorePreset& Preset) const
{
	TSharedPtr<FJsonObject> JsonObj = PresetToJson(Preset);

	// Strip volatile timestamp metadata for compact sharing; keep description.
	JsonObj->RemoveField(TEXT("createdAt"));
	JsonObj->RemoveField(TEXT("updatedAt"));
	JsonObj->RemoveField(TEXT("metadata"));

	FString JsonString;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&JsonString);
	FJsonSerializer::Serialize(JsonObj.ToSharedRef(), Writer);

	// Base64 encode
	FString Encoded = FBase64::Encode(JsonString);

	return SF_RESTORE_EXPORT_PREFIX + Encoded;
}

FSFRestorePreset USFRestoreService::ImportFromString(const FString& Encoded, bool& bOutSuccess) const
{
	bOutSuccess = false;

	// #427: a stray leading space or trailing newline from the clipboard used to fail the prefix
	// check silently - trim before anything else.
	const FString Trimmed = Encoded.TrimStartAndEnd();

	if (!Trimmed.StartsWith(SF_RESTORE_EXPORT_PREFIX))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromString: Unknown format prefix"));
		return FSFRestorePreset();
	}

	// Strip prefix, decode Base64
	const FString Base64Part = Trimmed.Mid(SF_RESTORE_EXPORT_PREFIX.Len());
	FString JsonString;
	if (!FBase64::Decode(Base64Part, JsonString))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromString: Base64 decode failed"));
		return FSFRestorePreset();
	}

	// Parse JSON
	TSharedPtr<FJsonObject> JsonObj;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
	if (!FJsonSerializer::Deserialize(Reader, JsonObj) || !JsonObj.IsValid())
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromString: JSON parse failed"));
		return FSFRestorePreset();
	}

	FSFRestorePreset Preset;
	bOutSuccess = JsonToPreset(JsonObj, Preset);

	if (bOutSuccess)
	{
		FString UnlockFailureReason;
		if (!ValidatePresetUnlocks(Preset, UnlockFailureReason))
		{
			SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
				TEXT("[SmartRestore] ImportFromString rejected preset '%s': %s"),
				*Preset.Name,
				*UnlockFailureReason);
			bOutSuccess = false;
			return FSFRestorePreset();
		}

		// Set fresh timestamps for imported presets
		const FDateTime Now = FDateTime::UtcNow();
		Preset.CreatedAt = Now.ToIso8601();
		Preset.UpdatedAt = Preset.CreatedAt;
	}

	return Preset;
}

// ============================================================================
// Extend Integration
// ============================================================================

bool USFRestoreService::IsLastExtendAvailable() const
{
	if (!Subsystem.IsValid())
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
			TEXT("[SmartRestore] IsLastExtendAvailable: Subsystem invalid"));
		return false;
	}

	USFExtendService* ExtendSvc = Subsystem->GetExtendService();
	if (!ExtendSvc)
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
			TEXT("[SmartRestore] IsLastExtendAvailable: Extend service null"));
		return false;
	}
	if (ExtendSvc->IsRestoredCloneTopologyActive())
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
			TEXT("[SmartRestore] IsLastExtendAvailable: false because a restored Extend topology is already active"));
		return false;
	}

	const FSFExtendTopology& Topology = ExtendSvc->GetLastExtendTopology();
	TSharedPtr<FSFCloneTopology> CloneTopology = ExtendSvc->GetLastCloneTopology();
	const bool bAvailable = Topology.bIsValid
		&& Topology.SourceBuilding.IsValid()
		&& CloneTopology.IsValid()
		&& CloneTopology->ChildHolograms.Num() > 0;
	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
		TEXT("[SmartRestore] IsLastExtendAvailable: available=%d sourceTopologyValid=%d sourceBuilding=%s cloneTopologyValid=%d cloneChildren=%d"),
		bAvailable ? 1 : 0,
		Topology.bIsValid ? 1 : 0,
		*GetNameSafe(Topology.SourceBuilding.Get()),
		CloneTopology.IsValid() ? 1 : 0,
		CloneTopology.IsValid() ? CloneTopology->ChildHolograms.Num() : 0);
	return bAvailable;
}

FSFRestorePreset USFRestoreService::ImportFromLastExtend(
	const FString& Name,
	const FSFRestoreCaptureFlags& CaptureFlags,
	bool& bOutSuccess) const
{
	bOutSuccess = false;

	if (!Subsystem.IsValid())
	{
		return FSFRestorePreset();
	}

	USFExtendService* ExtendSvc = Subsystem->GetExtendService();
	if (!ExtendSvc)
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromLastExtend: No Extend service"));
		return FSFRestorePreset();
	}
	if (ExtendSvc->IsRestoredCloneTopologyActive())
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromLastExtend skipped: restored Extend topology is active; not self-capturing Restore replay as a new Extend preset"));
		return FSFRestorePreset();
	}

	const FSFExtendTopology& Topology = ExtendSvc->GetLastExtendTopology();
	TSharedPtr<FSFCloneTopology> InitialCloneTopology = ExtendSvc->GetLastCloneTopology();
	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
		TEXT("[SmartRestore] ImportFromLastExtend start: name='%s' sourceTopologyValid=%d sourceBuilding=%s cloneTopologyValid=%d cloneChildren=%d flags(grid=%d spacing=%d steps=%d stagger=%d rotation=%d recipe=%d autoConnect=%d)"),
		*Name,
		Topology.bIsValid ? 1 : 0,
		*GetNameSafe(Topology.SourceBuilding.Get()),
		InitialCloneTopology.IsValid() ? 1 : 0,
		InitialCloneTopology.IsValid() ? InitialCloneTopology->ChildHolograms.Num() : 0,
		CaptureFlags.bGrid ? 1 : 0,
		CaptureFlags.bSpacing ? 1 : 0,
		CaptureFlags.bSteps ? 1 : 0,
		CaptureFlags.bStagger ? 1 : 0,
		CaptureFlags.bRotation ? 1 : 0,
		CaptureFlags.bRecipe ? 1 : 0,
		CaptureFlags.bAutoConnect ? 1 : 0);
	if (!Topology.bIsValid || !Topology.SourceBuilding.IsValid())
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromLastExtend: No valid Extend topology cached"));
		return FSFRestorePreset();
	}

	// Start with a normal capture of current state
	FSFRestorePreset Preset = CaptureCurrentState(Name, CaptureFlags);

	// Override building class — find the build-gun recipe that produces this building type.
	// BuildingClassName must be a recipe class name (e.g. "Recipe_Constructor_C"), not a
	// building UClass name (e.g. "Build_ConstructorMk1_C"), because ApplyPreset passes it
	// to SetBuildGunByRecipeName which searches available recipes by name.
	AFGBuildable* SourceBuilding = Topology.SourceBuilding.Get();
	if (SourceBuilding)
	{
		// Clear the BuildingClassName captured from the current build gun — we want
		// the Extend source building's recipe instead
		Preset.BuildingClassName.Empty();

		UClass* BuildingClass = SourceBuilding->GetClass();
		UWorld* World = Subsystem->GetWorld();
		AFGRecipeManager* RecipeManager = World ? AFGRecipeManager::Get(World) : nullptr;
		if (RecipeManager)
		{
			TArray<TSubclassOf<UFGRecipe>> AllRecipes;
			RecipeManager->GetAllAvailableRecipes(AllRecipes);
			for (const TSubclassOf<UFGRecipe>& Recipe : AllRecipes)
			{
				if (!Recipe) continue;
				for (const FItemAmount& Product : UFGRecipe::GetProducts(Recipe))
				{
					TSubclassOf<UFGBuildDescriptor> BuildDescriptorClass = Product.ItemClass
						? TSubclassOf<UFGBuildDescriptor>(Product.ItemClass)
						: nullptr;
					TSubclassOf<AActor> ProductBuildClass = BuildDescriptorClass
						? UFGBuildDescriptor::GetBuildClass(BuildDescriptorClass)
						: nullptr;
					if (ProductBuildClass && BuildingClass->IsChildOf(ProductBuildClass))
					{
						Preset.BuildingClassName = Recipe->GetName();
						SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
							TEXT("[SmartRestore] ImportFromLastExtend: Matched source building '%s' to build recipe '%s' via descriptor '%s'"),
							*GetNameSafe(SourceBuilding),
							*Preset.BuildingClassName,
							*GetNameSafe(Product.ItemClass));
						break;
					}
				}
				if (!Preset.BuildingClassName.IsEmpty())
				{
					break;
				}
			}
		}

		if (Preset.BuildingClassName.IsEmpty())
		{
			SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
				TEXT("[SmartRestore] ImportFromLastExtend: Could not find recipe for building '%s'"),
				*GetNameSafe(SourceBuilding));
		}
	}

	// Override recipe from the source factory's production recipe (if applicable)
	if (CaptureFlags.bRecipe)
	{
		if (AFGBuildableManufacturer* Manufacturer = Cast<AFGBuildableManufacturer>(SourceBuilding))
		{
			TSubclassOf<UFGRecipe> FactoryRecipe = Manufacturer->GetCurrentRecipe();
			if (FactoryRecipe)
			{
				Preset.RecipeClassName = FactoryRecipe->GetName();
				Preset.bHasProductionRecipe = true;
			}
		}
	}

	if (Preset.BuildingClassName.IsEmpty())
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromLastExtend: Failed — no building recipe found for '%s'"),
			*GetNameSafe(SourceBuilding));
		return FSFRestorePreset();
	}

	TSharedPtr<FSFCloneTopology> CloneTopology = ExtendSvc->GetLastCloneTopology();
	if (CloneTopology.IsValid() && CloneTopology->ChildHolograms.Num() > 0)
	{
		Preset.ExtendCloneTopology = *CloneTopology;
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
			TEXT("[SmartRestore] Captured Extend clone topology with %d child holograms"),
			Preset.ExtendCloneTopology.ChildHolograms.Num());
	}
	else
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromLastExtend: No clone topology available to capture"));
		return FSFRestorePreset();
	}

	// #427 Kind chokepoint: this preset now carries a topology, so it IS a Module.
	Preset.NormalizeKind();

	FString UnlockFailureReason;
	if (!ValidatePresetUnlocks(Preset, UnlockFailureReason))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning,
			TEXT("[SmartRestore] ImportFromLastExtend rejected preset '%s': %s"),
			*Name,
			*UnlockFailureReason);
		return FSFRestorePreset();
	}

	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log,
		TEXT("[SmartRestore] ImportFromLastExtend success: preset='%s' buildingRecipe='%s' productionRecipe='%s' childHolograms=%d"),
		*Name,
		*Preset.BuildingClassName,
		*Preset.RecipeClassName,
		Preset.ExtendCloneTopology.ChildHolograms.Num());
	bOutSuccess = true;
	return Preset;
}
